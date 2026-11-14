#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <string>
#include "vs.h"
#include "ps.h"

using winrt::check_hresult;
using winrt::com_ptr;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

namespace {
constexpr UINT TickTimer = 1, SampleTimer = 2, WindowEvent = WM_APP + 1;
constexpr int CaptureBuffers = 1, OutputBuffers = 2;
constexpr auto OverlayStyles = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;

struct UniqueHandle {
    HANDLE value{};
    ~UniqueHandle() { if (value) CloseHandle(value); }
};

struct Graphics {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<IDXGIAdapter3> adapter;
    com_ptr<IDXGISwapChain1> swap;
    com_ptr<IDCompositionDevice> composition;
    com_ptr<IDCompositionTarget> target;
    com_ptr<IDCompositionVisual> visual;
    com_ptr<ID3D11VertexShader> vertex;
    com_ptr<ID3D11PixelShader> pixel;
    com_ptr<ID3D11SamplerState> sampler;
    com_ptr<ID3D11Buffer> settings;
    com_ptr<ID3D11Texture2D> input;
    com_ptr<ID3D11ShaderResourceView> inputView;
    com_ptr<ID3D11RenderTargetView> outputView;
    IDirect3DDevice runtimeDevice{nullptr};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    int width{}, height{};
    HMONITOR monitor{};
    bool hasInput{};
    bool sizeChanged{};

    ~Graphics() {
        // 프레임 소유권 반환 후 캡처를 닫고 COM 자원을 역순 해제
        if (session) session.Close();
        if (pool) pool.Close();
        if (context) { context->ClearState(); context->Flush(); }
    }

    void Resize(int newWidth, int newHeight) {
        width = newWidth; height = newHeight;
        hasInput = false;
        context->ClearState();
        inputView = nullptr; input = nullptr; outputView = nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width; desc.Height = height; desc.MipLevels = 1; desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        check_hresult(device->CreateTexture2D(&desc, nullptr, input.put()));
        check_hresult(device->CreateShaderResourceView(input.get(), nullptr, inputView.put()));
        com_ptr<ID3D11Texture2D> back;
        check_hresult(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), back.put_void()));
        check_hresult(device->CreateRenderTargetView(back.get(), nullptr, outputView.put()));
    }

    void Initialize(HWND source, HWND surface, std::ofstream& report) {
        if (!GraphicsCaptureSession::IsSupported()) throw std::runtime_error("WGC unsupported");
        D3D_FEATURE_LEVEL feature{};
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.put(), &feature, context.put()));
        auto dxgi = device.as<IDXGIDevice>();
        com_ptr<IDXGIAdapter> baseAdapter;
        check_hresult(dxgi->GetAdapter(baseAdapter.put()));
        adapter = baseAdapter.try_as<IDXGIAdapter3>();
        DXGI_ADAPTER_DESC adapterDesc{};
        check_hresult(baseAdapter->GetDesc(&adapterDesc));
        monitor = MonitorFromWindow(source, MONITOR_DEFAULTTONEAREST);
        bool outputVerified = false;
        for (UINT i = 0; ; ++i) {
            com_ptr<IDXGIOutput> output;
            const auto result = baseAdapter->EnumOutputs(i, output.put());
            if (result == DXGI_ERROR_NOT_FOUND) break;
            check_hresult(result);
            DXGI_OUTPUT_DESC desc{}; check_hresult(output->GetDesc(&desc));
            if (desc.Monitor != monitor) continue;
            const auto output6 = output.as<IDXGIOutput6>();
            DXGI_OUTPUT_DESC1 color{}; check_hresult(output6->GetDesc1(&color));
            report << "{\"event\":\"display\",\"width\":" << desc.DesktopCoordinates.right - desc.DesktopCoordinates.left
                << ",\"height\":" << desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top
                << ",\"dpi\":" << GetDpiForWindow(source) << ",\"colorspace\":" << color.ColorSpace << "}\n";
            if (color.ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
                throw winrt::hresult_error(DXGI_ERROR_UNSUPPORTED, L"SDR output required");
            outputVerified = true; break;
        }
        if (!outputVerified) throw winrt::hresult_error(DXGI_ERROR_UNSUPPORTED, L"Capture display not verified on this adapter");
        report << "{\"event\":\"adapter\",\"name\":" << std::quoted(winrt::to_string(adapterDesc.Description))
            << ",\"feature_level\":" << feature << "}\n";
        com_ptr<IDXGIFactory2> factory;
        check_hresult(baseAdapter->GetParent(__uuidof(IDXGIFactory2), factory.put_void()));

        const auto interop = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        check_hresult(interop->CreateForWindow(source, winrt::guid_of<GraphicsCaptureItem>(), winrt::put_abi(item)));
        const auto size = item.Size();
        DXGI_SWAP_CHAIN_DESC1 swapDesc{};
        swapDesc.Width = size.Width; swapDesc.Height = size.Height;
        swapDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; swapDesc.SampleDesc.Count = 1;
        swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; swapDesc.BufferCount = OutputBuffers;
        swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; swapDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device.get(), &swapDesc, nullptr, swap.put()));
        check_hresult(DCompositionCreateDevice(dxgi.get(), __uuidof(IDCompositionDevice), composition.put_void()));
        check_hresult(composition->CreateTargetForHwnd(surface, TRUE, target.put()));
        check_hresult(composition->CreateVisual(visual.put()));
        check_hresult(visual->SetContent(swap.get()));
        check_hresult(target->SetRoot(visual.get()));
        check_hresult(composition->Commit());
        check_hresult(device->CreateVertexShader(vs_bytes, sizeof(vs_bytes), nullptr, vertex.put()));
        check_hresult(device->CreatePixelShader(ps_bytes, sizeof(ps_bytes), nullptr, pixel.put()));
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        check_hresult(device->CreateSamplerState(&samplerDesc, sampler.put()));
        D3D11_BUFFER_DESC bufferDesc{};
        bufferDesc.ByteWidth = 16; bufferDesc.Usage = D3D11_USAGE_DEFAULT; bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        check_hresult(device->CreateBuffer(&bufferDesc, nullptr, settings.put()));
        Resize(size.Width, size.Height);
        com_ptr<IInspectable> inspectable;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        runtimeDevice = inspectable.as<IDirect3DDevice>();
        pool = Direct3D11CaptureFramePool::CreateFreeThreaded(runtimeDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, CaptureBuffers, size);
        session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();
    }

    bool Render(UINT mode, bool force) {
        auto frame = pool.TryGetNextFrame();
        if (!frame && (!force || !hasInput)) return false;
        if (frame) {
            const auto size = frame.ContentSize();
            if (size.Width <= 0 || size.Height <= 0) { frame.Close(); return false; }
            if (width != size.Width || height != size.Height) {
                frame.Close(); sizeChanged = true; return false;
            }
            auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> texture;
            check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
            D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
            if (desc.Width < static_cast<UINT>(width) || desc.Height < static_cast<UINT>(height)) {
                frame.Close(); return false;
            }
            // 프레임을 쌓지 않고 반환 전에 자체 GPU 텍스처에 유효 영역만 복사
            D3D11_BOX box{0, 0, 0, static_cast<UINT>(width), static_cast<UINT>(height), 1};
            context->CopySubresourceRegion(input.get(), 0, 0, 0, 0, texture.get(), 0, &box);
            texture = nullptr; access = nullptr; frame.Close();
            hasInput = true;
        }
        std::array<UINT, 4> params{mode, 0, 0, 0};
        context->UpdateSubresource(settings.get(), 0, nullptr, params.data(), 0, 0);
        D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
        context->RSSetViewports(1, &viewport);
        auto rtv = outputView.get(); context->OMSetRenderTargets(1, &rtv, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.get(), nullptr, 0); context->PSSetShader(pixel.get(), nullptr, 0);
        auto srv = inputView.get(); context->PSSetShaderResources(0, 1, &srv);
        auto samplerPtr = sampler.get(); context->PSSetSamplers(0, 1, &samplerPtr);
        auto buffer = settings.get(); context->PSSetConstantBuffers(0, 1, &buffer);
        context->Draw(3, 0);
        srv = nullptr; context->PSSetShaderResources(0, 1, &srv);
        check_hresult(swap->Present(1, 0));
        return true;
    }
};

struct Options {
    DWORD pid{};
    int seconds{600};
    bool benchmark{};
    int cycles{};
    std::filesystem::path report{L"measurements/poc.jsonl"};
};

Options ParseOptions() {
    int argc{};
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) winrt::throw_last_error();
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(argv, LocalFree);
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::wstring key = argv[i];
        if (key == L"--benchmark") { options.benchmark = true; continue; }
        if (i + 1 >= argc) throw std::invalid_argument("Missing option value");
        const std::wstring value = argv[++i];
        if (key == L"--fixture-pid") options.pid = std::stoul(value);
        else if (key == L"--seconds") options.seconds = std::stoi(value);
        else if (key == L"--report") options.report = value;
        else if (key == L"--cycles") options.cycles = std::stoi(value);
        else throw std::invalid_argument("Unknown option");
    }
    if (!options.pid || options.seconds < 5 || options.seconds > 3600)
        throw std::invalid_argument("Required: --fixture-pid PID [--seconds 5..3600] [--report path]");
    if (options.cycles < 0 || options.cycles > 1000 || (options.cycles && !options.benchmark))
        throw std::invalid_argument("--cycles 1..1000 requires --benchmark");
    return options;
}

struct Engine;
Engine* activeEngine{};
LRESULT CALLBACK ControlProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK SurfaceProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_CLOSE) { ShowWindow(window, SW_HIDE); return 0; }
    return DefWindowProcW(window, message, wparam, lparam);
}

struct Engine {
    Options options;
    HWND control{}, surface{}, source{}, status{};
    UniqueHandle fixture;
    std::ofstream report;
    std::unique_ptr<Graphics> graphics;
    HWINEVENTHOOK hook{};
    bool overlay{}, locked{}, validFrame{}, overlayShown{}, redraw{};
    UINT mode{2};
    ULONGLONG start{GetTickCount64()}, frames{}, shownTicks{}, suspendedTicks{};
    ULONGLONG cycleStartFrames{}, finishAt{};
    int completedCycles{};
    RECT previousRect{};
    const char* state{"disabled"};

    explicit Engine(Options opts) : options(std::move(opts)) {
        if (!options.report.parent_path().empty()) std::filesystem::create_directories(options.report.parent_path());
        report.open(options.report, std::ios::out | std::ios::trunc);
        if (!report) throw std::runtime_error("Cannot open diagnostics file");
        fixture.value = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, options.pid);
        if (!fixture.value) winrt::throw_last_error();
        std::wstring path(32768, L'\0'); DWORD length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(fixture.value, 0, path.data(), &length)) winrt::throw_last_error();
        path.resize(length);
        wchar_t ownPath[MAX_PATH]{}; GetModuleFileNameW(nullptr, ownPath, MAX_PATH);
        const auto allowed = std::filesystem::path(ownPath).parent_path() / L"WindowShade.Fixture.exe";
        if (!std::filesystem::equivalent(path, allowed)) throw std::invalid_argument("Only sibling WindowShade.Fixture.exe is allowed");
        EnumWindows([](HWND window, LPARAM param) -> BOOL {
            auto self = reinterpret_cast<Engine*>(param); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
            wchar_t name[64]{}; GetClassNameW(window, name, 64);
            if (pid == self->options.pid && std::wstring(name) == L"WindowShadeFixture") { self->source = window; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
        if (!source) throw std::invalid_argument("Fixture main window not found");
    }

    ~Engine() {
        if (hook) UnhookWinEvent(hook);
        if (control) { UnregisterHotKey(control, 1); WTSUnRegisterSessionNotification(control); }
        if (surface) { ShowWindow(surface, SW_HIDE); graphics.reset(); DestroyWindow(surface); }
    }

    void Event(const char* name) {
        report << "{\"event\":" << std::quoted(name) << ",\"elapsed_ms\":" << GetTickCount64() - start << "}\n";
        report.flush();
    }

    void Sample() {
        PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb = sizeof(memory);
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) winrt::throw_last_error();
        DWORD handles{};
        if (!GetProcessHandleCount(GetCurrentProcess(), &handles)) winrt::throw_last_error();
        report << "{\"event\":\"sample\",\"elapsed_ms\":" << GetTickCount64() - start
            << ",\"state\":" << std::quoted(state) << ",\"working_set_bytes\":" << memory.WorkingSetSize
            << ",\"private_commit_bytes\":" << memory.PrivateUsage << ",\"peak_working_set_bytes\":" << memory.PeakWorkingSetSize
            << ",\"handles\":" << handles << ",\"frames_submitted\":" << frames
            << ",\"overlay_visible\":" << (overlayShown ? "true" : "false")
            << ",\"shown_ticks\":" << shownTicks << ",\"suspended_ticks\":" << suspendedTicks
            << ",\"mode\":" << mode << ",\"width\":" << (graphics ? graphics->width : 0)
            << ",\"height\":" << (graphics ? graphics->height : 0)
            << ",\"surface_payload_bytes_estimate\":" << (graphics ? UINT64(graphics->width) * graphics->height * 4 * (CaptureBuffers + OutputBuffers + 1) : 0);
        for (auto segment : {DXGI_MEMORY_SEGMENT_GROUP_LOCAL, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL}) {
            report << (segment == DXGI_MEMORY_SEGMENT_GROUP_LOCAL ? ",\"gpu_local_bytes\":" : ",\"gpu_nonlocal_bytes\":");
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (graphics && graphics->adapter && SUCCEEDED(graphics->adapter->QueryVideoMemoryInfo(0, segment, &info))) report << info.CurrentUsage;
            else report << "null";
        }
        report << "}\n"; report.flush();
    }

    void Hide() {
        ShowWindow(surface, SW_HIDE); overlayShown = false;
    }

    void Stop() {
        Hide(); overlay = false; validFrame = false;
        graphics.reset(); state = "disabled";
        SetWindowTextW(status, L"Disabled - capture/GPU released. Start with Preview.");
        Event("stop"); Sample();
    }

    void StartPreview() {
        Stop();
        SetWindowLongPtrW(surface, GWL_EXSTYLE, WS_EX_APPWINDOW);
        SetWindowPos(surface, HWND_NOTOPMOST, 760, 200, 640, 720, SWP_FRAMECHANGED | SWP_NOACTIVATE);
        graphics = std::make_unique<Graphics>();
        graphics->Initialize(source, surface, report);
        state = options.benchmark ? "benchmark" : "preview";
        cycleStartFrames = frames; Event("start_preview");
        SetWindowTextW(status, L"Preview: mode 0 raw / 1 inverse / 2 masked. Select Overlay to test.");
    }

    void StartOverlay() {
        if (!graphics) throw std::runtime_error("Start Preview before Overlay");
        Hide(); overlay = true;
        SetWindowLongPtrW(surface, GWL_EXSTYLE, OverlayStyles);
        if (!SetLayeredWindowAttributes(surface, 0, 255, LWA_ALPHA)) winrt::throw_last_error();
        SetWindowPos(surface, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        state = "suspended"; Event("start_overlay");
        SetWindowTextW(status, L"Overlay armed. Activate Fixture. Ctrl+Alt+Shift+D releases capture.");
        // 명시적 적용 동작에서만 선택한 시험 창 활성화 요청
        if (!SetForegroundWindow(source)) Event("activation_required");
    }

    bool CanShow(const RECT& rect) {
        if (locked || GetForegroundWindow() != source || IsIconic(source) || !IsWindowVisible(source)) return false;
        GUITHREADINFO gui{sizeof(gui)};
        if (!GetGUIThreadInfo(GetWindowThreadProcessId(source, nullptr), &gui)) return false;
        if (gui.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE)) return false;
        for (auto window = GetTopWindow(nullptr); window && window != source; window = GetWindow(window, GW_HWNDNEXT)) {
            if (window == surface || !IsWindowVisible(window) || IsIconic(window)) continue;
            DWORD cloaked{};
            if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
            RECT other{}, intersection{};
            if (GetWindowRect(window, &other) && IntersectRect(&intersection, &rect, &other)) return false;
        }
        return true;
    }

    void Tick() {
        const auto elapsed = GetTickCount64() - start;
        if (finishAt && elapsed >= finishAt) { Event("cycles_complete"); PostQuitMessage(0); return; }
        if (elapsed >= static_cast<ULONGLONG>(options.seconds) * 1000) {
            Stop();
            if (options.cycles && completedCycles < options.cycles) { Event("cycles_timeout"); PostQuitMessage(2); }
            else PostQuitMessage(0);
            return;
        }
        DWORD pid{}; GetWindowThreadProcessId(source, &pid);
        if (WaitForSingleObject(fixture.value, 0) != WAIT_TIMEOUT || !IsWindow(source) || pid != options.pid) {
            Stop(); Event("target_closed"); PostQuitMessage(0); return;
        }
        if (!graphics) {
            if (options.benchmark && options.cycles && !finishAt) StartPreview();
            return;
        }
        if (MonitorFromWindow(source, MONITOR_DEFAULTTONEAREST) != graphics->monitor) {
            Stop(); Event("monitor_changed_requires_preview"); return;
        }
        RECT rect{};
        check_hresult(DwmGetWindowAttribute(source, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)));
        const bool changed = !EqualRect(&rect, &previousRect);
        previousRect = rect;
        if (changed) { Hide(); validFrame = false; }
        bool canShow = !overlay || (!changed && CanShow(rect));
        if (!canShow) { Hide(); state = "suspended"; ++suspendedTicks; return; }
        const auto rendered = graphics->Render(mode, redraw);
        if (graphics->sizeChanged) {
            // 축소 후 드라이버에 남는 대형 버퍼를 줄이기 위한 장치 단위 재생성
            Hide(); validFrame = false;
            graphics.reset();
            graphics = std::make_unique<Graphics>();
            graphics->Initialize(source, surface, report);
            Event("graphics_recreated_for_size");
            return;
        }
        if (rendered) redraw = false;
        if (rendered) { ++frames; validFrame = true; }
        if (options.benchmark) {
            state = "benchmark";
            if (options.cycles && frames > cycleStartFrames) {
                Sample(); Stop(); ++completedCycles;
                report << "{\"event\":\"cycle_complete\",\"count\":" << completedCycles << "}\n";
                report.flush();
                if (completedCycles == options.cycles) finishAt = elapsed + 5000;
            }
            return;
        }
        const bool aligned = rect.right - rect.left == graphics->width && rect.bottom - rect.top == graphics->height;
        if (overlay) {
            if (!aligned) { canShow = false; state = "alignment_mismatch"; Hide(); }
            if (canShow && validFrame) {
                if (!overlayShown)
                    SetWindowPos(surface, HWND_TOP, rect.left, rect.top, graphics->width, graphics->height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
                state = "overlay"; overlayShown = true; ++shownTicks;
            }
        } else if (validFrame && !locked) {
            SetWindowPos(surface, nullptr, 760, 200, graphics->width, graphics->height, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
            state = "preview";
        }
    }

    void Fault(HRESULT error) {
        Hide(); graphics.reset(); state = "faulted";
        report << "{\"event\":\"error\",\"hresult\":" << static_cast<unsigned long>(error) << "}\n";
        report.flush(); PostQuitMessage(2);
    }

    void Create(HINSTANCE instance) {
        WNDCLASSW wc{}; wc.hInstance = instance; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpfnWndProc = ControlProc; wc.lpszClassName = L"WindowShadeControl";
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        wc.lpfnWndProc = SurfaceProc; wc.lpszClassName = L"WindowShadeSurface"; wc.hbrBackground = nullptr;
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        control = CreateWindowW(L"WindowShadeControl", L"WindowShade PoC - fixture only", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            760, 20, 710, 165, nullptr, nullptr, instance, nullptr);
        surface = CreateWindowExW(WS_EX_TOOLWINDOW, L"WindowShadeSurface", L"WindowShade GPU surface", WS_POPUP,
            760, 200, 640, 720, nullptr, nullptr, instance, nullptr);
        if (!control || !surface) winrt::throw_last_error();
        report << "{\"event\":\"surface_window\",\"id\":\"w-" << reinterpret_cast<UINT_PTR>(surface) << "\"}\n";
        const wchar_t* labels[]{L"1 Preview", L"2 Overlay", L"3 Stop", L"Mode: masked"};
        for (int i = 0; i < 4; ++i) CreateWindowW(L"BUTTON", labels[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            12 + i * 160, 12, 150, 35, control, reinterpret_cast<HMENU>(INT_PTR(100 + i)), instance, nullptr);
        status = CreateWindowW(L"STATIC", L"Disabled. Click Preview to begin synthetic capture.", WS_CHILD | WS_VISIBLE,
            12, 62, 670, 50, control, nullptr, instance, nullptr);
        if (!RegisterHotKey(control, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'D')) winrt::throw_last_error();
        if (!WTSRegisterSessionNotification(control, NOTIFY_FOR_THIS_SESSION)) winrt::throw_last_error();
        hook = SetWinEventHook(EVENT_MIN, EVENT_MAX, nullptr,
            [](HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) {
                // 원격 프로세스 코드를 실행하지 않는 out-of-context 관찰
                if (activeEngine && (event == EVENT_SYSTEM_FOREGROUND || event == EVENT_SYSTEM_MOVESIZESTART || event == EVENT_OBJECT_SHOW))
                    PostMessageW(activeEngine->control, WindowEvent, 0, 0);
            }, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!hook) winrt::throw_last_error();
        SetTimer(control, TickTimer, 34, nullptr); SetTimer(control, SampleTimer, 1000, nullptr);
        if (!options.benchmark) ShowWindow(control, SW_SHOWNORMAL);
        Event("ready"); Sample();
        if (options.benchmark) StartPreview();
    }
};

LRESULT CALLBACK ControlProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (!activeEngine) return DefWindowProcW(window, message, wparam, lparam);
    auto& engine = *activeEngine;
    try {
        switch (message) {
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
            case 100: engine.StartPreview(); break;
            case 101: engine.StartOverlay(); break;
            case 102: engine.Stop(); break;
            case 103:
                engine.mode = (engine.mode + 1) % 3;
                engine.redraw = true;
                SetWindowTextW(reinterpret_cast<HWND>(lparam), engine.mode == 0 ? L"Mode: raw" : engine.mode == 1 ? L"Mode: inverse" : L"Mode: masked");
                engine.Event("change_mode"); break;
            }
            return 0;
        case WM_TIMER:
            if (wparam == TickTimer) engine.Tick(); else engine.Sample();
            return 0;
        case WindowEvent:
            if (engine.overlay) { engine.Hide(); engine.state = "suspended"; }
            return 0;
        case WM_HOTKEY: engine.Stop(); engine.Event("emergency_hotkey"); return 0;
        case WM_WTSSESSION_CHANGE:
            if (wparam == WTS_SESSION_LOCK || wparam == WTS_CONSOLE_DISCONNECT || wparam == WTS_REMOTE_DISCONNECT) {
                engine.locked = true; engine.Stop(); engine.Event("session_stopped");
            } else if (wparam == WTS_SESSION_UNLOCK || wparam == WTS_CONSOLE_CONNECT || wparam == WTS_REMOTE_CONNECT) engine.locked = false;
            return 0;
        case WM_POWERBROADCAST:
            if (wparam == PBT_APMSUSPEND) { engine.Stop(); engine.Event("power_stopped"); }
            return TRUE;
        case WM_CLOSE: engine.Stop(); PostQuitMessage(0); return 0;
        }
    } catch (const winrt::hresult_error& error) { engine.Fault(error.code()); return 0; }
      catch (const std::exception&) { engine.Fault(E_FAIL); return 0; }
    return DefWindowProcW(window, message, wparam, lparam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        Engine engine(ParseOptions()); activeEngine = &engine;
        engine.Create(instance);
        MSG message{}; BOOL result{};
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) { TranslateMessage(&message); DispatchMessageW(&message); }
        activeEngine = nullptr;
        return result == -1 ? 2 : static_cast<int>(message.wParam);
    } catch (const winrt::hresult_error&) { activeEngine = nullptr; return 2; }
      catch (const std::exception&) { activeEngine = nullptr; return 2; }
}
