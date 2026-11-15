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
#include <functional>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <windowsx.h>
#include "mask.h"
#include "profile.h"
#include "dashboard.h"
#include "media_mask.h"
#include "capture_access.h"
#include "../tools/probe_protocol.h"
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

struct Graphics;
void DumpFrame(Graphics& graphics, const std::filesystem::path& directory, UINT_PTR identity);

struct Graphics {
    std::ostream* closeReport{};
    bool borderAttempted{}, borderSuppressed{};
    HRESULT borderError{};
    void ConfigureBorder() {
        if (borderAttempted || BorderlessAccess.load() != static_cast<int>(winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus::Allowed)) return;
        borderAttempted = true;
        try { session.IsBorderRequired(false); borderSuppressed = !session.IsBorderRequired(); }
        catch (const winrt::hresult_error& error) { borderError = error.code(); }
    }
    std::filesystem::path diagnosticDirectory;
    UINT_PTR diagnosticIdentity{};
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
    int displayWidth{}, displayHeight{}, requestedWidth{}, requestedHeight{};
    HMONITOR monitor{};
    bool hasInput{};
    bool sizeChanged{};
    bool directFrames{};
    bool capturePaused{};
    bool backgroundMeasured{};
    std::array<float, 4> background{};
    MediaMask media;
    UINT sourceDpi{96};

    void DetectBackground(ID3D11Texture2D* texture) {
        // 전체 영상 복사 없이 가장자리 12개 색상만 비교하여 단색 대화 배경 추정
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        desc.Width = 12; desc.Height = 1; desc.MipLevels = desc.ArraySize = 1;
        desc.BindFlags = desc.MiscFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        com_ptr<ID3D11Texture2D> samples; check_hresult(device->CreateTexture2D(&desc, nullptr, samples.put()));
        for (UINT i = 0; i < 12; ++i) {
            const auto x = static_cast<UINT>(i % 2 ? width - 1 - std::max(2, width / 100) : std::max(2, width / 100));
            const auto y = static_cast<UINT>((i / 2 + 1) * height / 7);
            const D3D11_BOX box{x, y, 0, x + 1, y + 1, 1};
            context->CopySubresourceRegion(samples.get(), 0, i, 0, 0, texture, 0, &box);
        }
        D3D11_MAPPED_SUBRESOURCE mapped{}; check_hresult(context->Map(samples.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto pixels = static_cast<const UINT32*>(mapped.pData);
        UINT32 dominant{}; int most{};
        for (int i = 0; i < 12; ++i) {
            int count{}; for (int j = 0; j < 12; ++j) count += (pixels[i] & 0xffffff) == (pixels[j] & 0xffffff);
            if (count > most) { most = count; dominant = pixels[i]; }
        }
        context->Unmap(samples.get(), 0);
        const float red = ((dominant >> 16) & 255) / 255.f, green = ((dominant >> 8) & 255) / 255.f, blue = (dominant & 255) / 255.f;
        const float light = .2126f * red + .7152f * green + .0722f * blue;
        if (most >= 7 && light > .45f) background = {red, green, blue, 1};
        else if (most >= 9 && light < .35f) background = {red, green, blue, -1};
        backgroundMeasured = true;
    }

    ~Graphics() {
        // 프레임 소유권 반환 후 캡처를 닫고 COM 자원을 역순 해제
        CloseCapture(session, closeReport, "session");
        CloseCapture(pool, closeReport, "pool");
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
        if (!directFrames) {
            check_hresult(device->CreateTexture2D(&desc, nullptr, input.put()));
            check_hresult(device->CreateShaderResourceView(input.get(), nullptr, inputView.put()));
        }
        com_ptr<ID3D11Texture2D> back;
        check_hresult(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), back.put_void()));
        check_hresult(device->CreateRenderTargetView(back.get(), nullptr, outputView.put()));
    }

    void StretchOutput(int newWidth, int newHeight) {
        if (displayWidth == newWidth && displayHeight == newHeight) return;
        const D2D_MATRIX_3X2_F matrix{float(newWidth)/width,0,0,float(newHeight)/height,0,0};
        check_hresult(visual->SetTransform(matrix));
        check_hresult(composition->Commit());
        displayWidth = newWidth; displayHeight = newHeight;
    }

    void RequestSize(int newWidth, int newHeight, UINT dpi) {
        if (requestedWidth == newWidth && requestedHeight == newHeight) return;
        if (!requestedWidth && width == newWidth && height == newHeight) return;
        // 마지막 다크 출력은 유지하고 입력 프레임 풀만 최종 크기로 갱신
        pool.Recreate(runtimeDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, CaptureBuffers, {newWidth,newHeight});
        requestedWidth = newWidth; requestedHeight = newHeight; sourceDpi = dpi;
    }

    void PauseCapture() {
        if (capturePaused) return;
        CloseCapture(session,closeReport,"moving_session");session=nullptr;
        CloseCapture(pool,closeReport,"moving_pool");pool=nullptr;
        capturePaused=true;
    }
    void ResumeCapture(UINT dpi) {
        if (!capturePaused) return;
        const auto size=item.Size();
        pool=Direct3D11CaptureFramePool::CreateFreeThreaded(runtimeDevice,DirectXPixelFormat::B8G8R8A8UIntNormalized,CaptureBuffers,size);
        session=pool.CreateCaptureSession(item);
        borderAttempted=borderSuppressed=false;borderError=S_OK;ConfigureBorder();
        session.IsCursorCaptureEnabled(false);session.StartCapture();
        requestedWidth=size.Width;requestedHeight=size.Height;sourceDpi=dpi;
        capturePaused=false;
    }

    void Initialize(HWND source, HWND surface, std::ofstream& report, const Graphics* shared = nullptr) {
        closeReport = &report;
        if (!GraphicsCaptureSession::IsSupported()) throw std::runtime_error("WGC unsupported");
        D3D_FEATURE_LEVEL feature{};
        if (shared) { device = shared->device; context = shared->context; feature = device->GetFeatureLevel(); }
        else check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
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
        if (shared) composition = shared->composition;
        else check_hresult(DCompositionCreateDevice(dxgi.get(), __uuidof(IDCompositionDevice), composition.put_void()));
        check_hresult(composition->CreateTargetForHwnd(surface, TRUE, target.put()));
        check_hresult(composition->CreateVisual(visual.put()));
        check_hresult(visual->SetContent(swap.get()));
        check_hresult(target->SetRoot(visual.get()));
        check_hresult(composition->Commit());
        if (shared) { vertex = shared->vertex; pixel = shared->pixel; sampler = shared->sampler; settings = shared->settings; }
        else {
        check_hresult(device->CreateVertexShader(vs_bytes, sizeof(vs_bytes), nullptr, vertex.put()));
        check_hresult(device->CreatePixelShader(ps_bytes, sizeof(ps_bytes), nullptr, pixel.put()));
        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        check_hresult(device->CreateSamplerState(&samplerDesc, sampler.put()));
        D3D11_BUFFER_DESC bufferDesc{};
        bufferDesc.ByteWidth = sizeof(ShaderSettings); bufferDesc.Usage = D3D11_USAGE_DEFAULT; bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        check_hresult(device->CreateBuffer(&bufferDesc, nullptr, settings.put()));
        }
        Resize(size.Width, size.Height);
        displayWidth = width; displayHeight = height;
        sourceDpi = GetDpiForWindow(source);
        if (directFrames) media.Initialize(device.get(), static_cast<UINT>(width), static_cast<UINT>(height), shared ? &shared->media : nullptr);
        if (shared) runtimeDevice = shared->runtimeDevice;
        else {
            com_ptr<IInspectable> inspectable;
            check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
            runtimeDevice = inspectable.as<IDirect3DDevice>();
        }
        pool = Direct3D11CaptureFramePool::CreateFreeThreaded(runtimeDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, CaptureBuffers, size);
        session = pool.CreateCaptureSession(item);
        ConfigureBorder();
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();
    }

    bool Render(ShaderSettings params, bool force) {
        if(capturePaused) return false;
        ConfigureBorder();
        auto frame = pool.TryGetNextFrame();
        if (!frame && (!force || !hasInput)) return false;
        bool resetTransform = false;
        if (frame) {
            const auto size = frame.ContentSize();
            if (size.Width <= 0 || size.Height <= 0) { frame.Close(); return false; }
            if (directFrames && requestedWidth && (size.Width != requestedWidth || size.Height != requestedHeight)) {
                frame.Close(); return false;
            }
            if (directFrames && !requestedWidth && (width != size.Width || height != size.Height)) {
                frame.Close(); RequestSize(size.Width,size.Height,sourceDpi); return false;
            }
            if (!directFrames && (width != size.Width || height != size.Height)) {
                frame.Close(); sizeChanged = true; return false;
            }
            auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> texture;
            check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
            D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
            if (desc.Width < static_cast<UINT>(size.Width) || desc.Height < static_cast<UINT>(size.Height)) {
                frame.Close(); return false;
            }
            if (directFrames && requestedWidth) {
                if (width != size.Width || height != size.Height) {
                    context->ClearState(); inputView = nullptr; outputView = nullptr;
                    check_hresult(swap->ResizeBuffers(0,size.Width,size.Height,DXGI_FORMAT_UNKNOWN,0));
                    Resize(size.Width,size.Height);
                    if (media.width != std::min(192u,UINT(width)) || media.height != std::min(192u,UINT(height))) {
                        MediaMask shared; shared.compute = media.compute; shared.constants = media.constants;
                        media = {}; media.Initialize(device.get(),width,height,&shared);
                    }
                    backgroundMeasured = false;
                }
                media.cardSpans.clear(); requestedWidth = requestedHeight = 0;
                resetTransform = true;
            }
            // 프레임을 쌓지 않고 반환 전에 자체 GPU 텍스처에 유효 영역만 복사
            D3D11_BOX box{0, 0, 0, static_cast<UINT>(width), static_cast<UINT>(height), 1};
            if (directFrames) {
                if (!backgroundMeasured && width >= 8 && height >= 8) DetectBackground(texture.get());
                inputView = nullptr;
                check_hresult(device->CreateShaderResourceView(texture.get(), nullptr, inputView.put()));
                if (background[3] >= 0) media.Update(context.get(), inputView.get(), width, height, sourceDpi, background.data(), params.exclude,params.apply);
            } else context->CopySubresourceRegion(input.get(), 0, 0, 0, 0, texture.get(), 0, &box);
            texture = nullptr; access = nullptr;
            if (!directFrames) frame.Close();
            hasInput = true;
        }
        params.pixelX = 1.f / width; params.pixelY = 1.f / height;
        if (directFrames) {
            params.backgroundR = background[0]; params.backgroundG = background[1]; params.backgroundB = background[2]; params.backgroundKnown = background[3];
            params.mediaWidth = background[3] >= 0 ? media.width : 0; params.mediaHeight = background[3] >= 0 ? media.height : 0; params.frameBorder = std::max(1.f, sourceDpi / 96.f);
        }
        context->UpdateSubresource(settings.get(), 0, nullptr, &params, 0, 0);
        D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
        context->RSSetViewports(1, &viewport);
        auto rtv = outputView.get(); context->OMSetRenderTargets(1, &rtv, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.get(), nullptr, 0); context->PSSetShader(pixel.get(), nullptr, 0);
        ID3D11ShaderResourceView* views[]{inputView.get(), directFrames && params.mediaWidth ? media.maskView.get() : nullptr};
        context->PSSetShaderResources(0, 2, views);
        auto samplerPtr = sampler.get(); context->PSSetSamplers(0, 1, &samplerPtr);
        auto buffer = settings.get(); context->PSSetConstantBuffers(0, 1, &buffer);
        context->Draw(3, 0);
        views[0] = views[1] = nullptr; context->PSSetShaderResources(0, 2, views);
        if (!diagnosticDirectory.empty()) {
            DumpFrame(*this, diagnosticDirectory, diagnosticIdentity);
            diagnosticDirectory.clear();
        }
        check_hresult(swap->Present(directFrames ? 0 : 1, 0));
        if (resetTransform) {
            const D2D_MATRIX_3X2_F identity{1,0,0,1,0,0};
            check_hresult(visual->SetTransform(identity)); check_hresult(composition->Commit());
            displayWidth = width; displayHeight = height;
        }
        if (directFrames) { inputView = nullptr; frame.Close(); }
        return true;
    }
};

#include "../tools/frame_dump.h"

struct Options {
    DWORD pid{};
    int seconds{600};
    bool benchmark{};
    bool overlayProbe{};
    bool fixtureMode{};
    bool autoProbe{};
    bool multiProbe{}, liveCheck{}, background{};
    int cycles{};
    std::filesystem::path report{L"measurements/poc.jsonl"};
    std::filesystem::path settingsPath;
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
        if (key == L"--probe-overlay") { options.overlayProbe = true; continue; }
        if (key == L"--auto-probe") { options.autoProbe = true; continue; }
        if (key == L"--test-multi") { options.multiProbe = true; continue; }
        if (key == L"--live-check") { options.liveCheck = true; continue; }
        if (key == L"--background") { options.background = true; continue; }
        if (i + 1 >= argc) throw std::invalid_argument("Missing option value");
        const std::wstring value = argv[++i];
        if (key == L"--fixture-pid") options.pid = std::stoul(value);
        else if (key == L"--seconds") options.seconds = std::stoi(value);
        else if (key == L"--report") options.report = value;
        else if (key == L"--cycles") options.cycles = std::stoi(value);
        else if (key == L"--settings") options.settingsPath = std::filesystem::absolute(value);
        else throw std::invalid_argument("Unknown option");
    }
    if (options.seconds < 5 || options.seconds > 3600 || ((!options.pid) && (options.benchmark || options.overlayProbe)))
        throw std::invalid_argument("--fixture-pid PID is required for automated tests");
    if (options.benchmark && options.overlayProbe) throw std::invalid_argument("Select one test mode");
    options.fixtureMode = options.pid != 0;
    if ((options.multiProbe || options.liveCheck) && (options.pid || options.autoProbe || options.benchmark || options.overlayProbe || options.settingsPath.empty()))
        throw std::invalid_argument("Automatic tests require isolated --settings and no legacy test mode");
    if (options.multiProbe && options.liveCheck) throw std::invalid_argument("Select one automatic test mode");
    if (options.autoProbe && (options.pid || options.settingsPath.empty() || options.benchmark || options.overlayProbe))
        throw std::invalid_argument("--auto-probe requires isolated --settings and no capture PID");
    if (options.settingsPath.empty() && !options.fixtureMode) options.settingsPath = DefaultSettingsPath();
    if (options.cycles < 0 || options.cycles > 1000 || (options.cycles && !options.benchmark))
        throw std::invalid_argument("--cycles 1..1000 requires --benchmark");
    return options;
}

struct Engine;
Engine* activeEngine{};
LRESULT CALLBACK ControlProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK SurfaceProc(HWND, UINT, WPARAM, LPARAM);

#include "automatic.h"

struct Engine {
    Options options;
    Dashboard dashboard;
    HWND control{}, surface{}, source{}, status{}, targetList{}, targetPath{}, mainConfirmed{}, automaticControl{};
    UniqueHandle fixture;
    std::ofstream report;
    std::unique_ptr<Graphics> graphics;
    HWINEVENTHOOK hook{};
    bool overlay{}, locked{}, validFrame{}, overlayShown{}, redraw{};
    UINT mode{2};
    ShaderSettings shader;
    struct Candidate { HWND window; DWORD pid; FILETIME created; std::wstring path; };
    std::vector<Candidate> candidates;
    bool kakao{}, choosingMask{}, exclusionMask{}, dragging{}, probeArmed{}, probeResetPending{};
    POINT dragStart{};
    DWORD targetDpi{};
    ULONGLONG start{GetTickCount64()}, frames{}, shownTicks{}, suspendedTicks{};
    ULONGLONG cycleStartFrames{}, finishAt{};
    int completedCycles{};
    RECT previousRect{};
    const char* state{"disabled"};
    SavedSettings saved;
    bool automatic{}, editing{}, autoSession{}, loadingError{};
    HWND testActiveWindow{};
    ULONGLONG lastAutomaticScan{};

    explicit Engine(Options opts) : options(std::move(opts)) {
        if (!options.report.parent_path().empty()) std::filesystem::create_directories(options.report.parent_path());
        report.open(options.report, std::ios::out | std::ios::trunc);
        if (!report) throw std::runtime_error("Cannot open diagnostics file");
        if (!options.pid) {
            shader.apply = {}; shader.exclude = {0, 0, .3f, 1};
            try { saved = LoadSettings(options.settingsPath); automatic = saved.automatic; }
            catch (const std::runtime_error&) { loadingError = true; }
            return;
        }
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

    static std::wstring ProcessPath(HANDLE process) {
        std::wstring path(32768, L'\0'); DWORD length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process, 0, path.data(), &length)) winrt::throw_last_error();
        path.resize(length); return path;
    }

    static bool KakaoMain(HWND window) {
        if (!IsWindowVisible(window) || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || HasPasswordField(window)) return false;
        wchar_t title[80]{}; GetWindowTextW(window, title, 80);
        return std::wstring(title) == L"카카오톡" || std::wstring(title) == L"KakaoTalk";
    }

    bool EligibleWindow(HWND window) const {
        if (!IsWindowVisible(window) || IsIconic(window) || (!options.autoProbe && (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) || HasPasswordField(window)) return false;
        wchar_t name[256]{}; GetClassNameW(window, name, 256);
        return std::wstring(name) != L"#32768";
    }

    bool AllowedPath(const std::wstring& path) const {
        if (!options.autoProbe) return _wcsicmp(std::filesystem::path(path).filename().c_str(), L"KakaoTalk.exe") == 0;
        wchar_t own[MAX_PATH]{}; GetModuleFileNameW(nullptr, own, MAX_PATH);
        return std::filesystem::equivalent(path, std::filesystem::path(own).parent_path() / L"WindowShade.Fixture.exe");
    }

    void RefreshTargets() {
        editing = true;
        Stop(); source = nullptr; options.pid = 0; kakao = false;
        if (fixture.value) { CloseHandle(fixture.value); fixture.value = nullptr; }
        candidates.clear(); SendMessageW(targetList, CB_RESETCONTENT, 0, 0);
        SendMessageW(mainConfirmed, BM_SETCHECK, BST_UNCHECKED, 0);
        SetWindowTextW(targetPath, L"선택한 실행 경로: 없음");
        EnumWindows([](HWND window, LPARAM param) -> BOOL {
            auto& self = *reinterpret_cast<Engine*>(param);
            if (!self.EligibleWindow(window)) return TRUE;
            DWORD pid{}; GetWindowThreadProcessId(window, &pid);
            UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
            if (!process.value) return TRUE;
            wchar_t path[32768]{}; DWORD length = 32768;
            if (!QueryFullProcessImageNameW(process.value, 0, path, &length)) return TRUE;
            if (!self.AllowedPath(path)) return TRUE;
            FILETIME created{}, exit{}, kernel{}, user{};
            if (!GetProcessTimes(process.value, &created, &exit, &kernel, &user)) return TRUE;
            self.candidates.push_back({window, pid, created, path});
            const auto label = (KakaoMain(window) ? L"카카오톡 메인 / PID " : L"카카오톡 추가 창 / PID ") + std::to_wstring(pid);
            SendMessageW(self.targetList, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
        shader.apply = {}; shader.exclude = {0, 0, .3f, 1};
        SetWindowTextW(status, candidates.empty() ? L"표시 중인 카카오톡 창이 없습니다. 창을 연 뒤 새로고침하세요." : L"처음 사용할 창 종류를 선택해 영역을 설정하세요. 저장 후에는 자동 연결됩니다.");
    }

    bool SelectKakao() {
        if (SendMessageW(mainConfirmed, BM_GETCHECK, 0, 0) != BST_CHECKED) {
            SetWindowTextW(status, L"로그인된 카카오톡의 적용할 창인지 먼저 확인하세요."); return false;
        }
        const auto index = SendMessageW(targetList, CB_GETCURSEL, 0, 0);
        if (index == CB_ERR) { SetWindowTextW(status, L"카카오톡 창 후보를 선택하세요."); return false; }
        const auto& selected = candidates.at(static_cast<size_t>(index));
        UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, selected.pid)};
        DWORD pid{}; GetWindowThreadProcessId(selected.window, &pid);
        FILETIME created{}, exit{}, kernel{}, user{};
        if (!process.value || !GetProcessTimes(process.value, &created, &exit, &kernel, &user) ||
            CompareFileTime(&created, &selected.created) || pid != selected.pid || !EligibleWindow(selected.window) ||
            _wcsicmp(ProcessPath(process.value).c_str(), selected.path.c_str())) {
            RefreshTargets(); SetWindowTextW(status, L"선택한 창이 변경됐습니다. 다시 선택하세요."); return false;
        }
        if (fixture.value) CloseHandle(fixture.value);
        fixture.value = process.value; process.value = nullptr;
        source = selected.window; options.pid = selected.pid; kakao = true; targetDpi = GetDpiForWindow(source);
        shader.apply = {}; shader.exclude = {0, 0, .3f, 1}; mode = 2;
        return true;
    }

    void SaveCurrentProfile() {
        WindowProfile profile{ProcessPath(fixture.value), WindowKey(source), graphics->width, graphics->height,
            GetDpiForWindow(source), shader.apply, shader.exclude};
        auto next = saved;
        auto position = std::find_if(next.profiles.begin(), next.profiles.end(), [&](const auto& existing) {
            return !_wcsicmp(existing.executable.c_str(), profile.executable.c_str()) && existing.windowKey == profile.windowKey;
        });
        if (position == next.profiles.end()) next.profiles.push_back(profile); else *position = profile;
        next.automatic = true;
        SaveSettings(options.settingsPath, next);
        saved = std::move(next); automatic = true; editing = false;
        EnableWindow(automaticControl, TRUE);
        SendMessageW(automaticControl, BM_SETCHECK, BST_CHECKED, 0);
        autoSession = true; Event("profile_saved");
    }

    void DisableAutomatic() {
        automatic = false; saved.automatic = false; editing = false;
        SendMessageW(automaticControl, BM_SETCHECK, BST_UNCHECKED, 0);
        Hide();
        Stop(); Event("automatic_disabled");
        if (!options.fixtureMode) SaveSettings(options.settingsPath, saved);
    }

    void AutoTick() {
        if (!automatic || editing || locked || options.fixtureMode) return;
        const auto now = GetTickCount64();
        if (now - lastAutomaticScan < 500) return;
        lastAutomaticScan = now;
        const auto window = options.autoProbe ? testActiveWindow : GetAncestor(GetForegroundWindow(), GA_ROOT);
        const auto detach = [&] {
            if (autoSession && graphics) Stop();
            state = "waiting";
            SetWindowTextW(status, L"자동 적용 대기: 설정된 종류의 카카오톡 창을 사용하면 자동 연결됩니다.");
        };
        if (!window || !EligibleWindow(window)) { detach(); return; }
        if (window == source && graphics && autoSession) return;
        DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)};
        if (!process.value) { detach(); return; }
        std::wstring path(32768, L'\0'); DWORD length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.value, 0, path.data(), &length)) { detach(); return; }
        path.resize(length);
        if (!AllowedPath(path)) { detach(); return; }
        const auto key = WindowKey(window);
        const auto profile = std::find_if(saved.profiles.begin(), saved.profiles.end(), [&](const auto& existing) {
            return !_wcsicmp(existing.executable.c_str(), path.c_str()) && existing.windowKey == key;
        });
        if (profile == saved.profiles.end()) { detach(); return; }
        RECT rect{};
        if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)))) { detach(); return; }
        ShaderSettings resolved;
        if (!ResolveProfile(*profile, rect.right - rect.left, rect.bottom - rect.top, GetDpiForWindow(window), resolved)) { detach(); return; }
        Stop();
        if (fixture.value) CloseHandle(fixture.value);
        fixture.value = process.value; process.value = nullptr;
        source = window; options.pid = pid; kakao = true; shader = resolved; mode = 2;
        targetDpi = GetDpiForWindow(window); previousRect = rect;
        autoSession = true;
        SetWindowLongPtrW(surface, GWL_EXSTYLE, OverlayStyles);
        if (!SetLayeredWindowAttributes(surface, 0, 255, LWA_ALPHA)) winrt::throw_last_error();
        graphics = std::make_unique<Graphics>();
        try { graphics->Initialize(source, surface, report); }
        catch (const winrt::hresult_error&) {
            if (WaitForSingleObject(fixture.value, 0) == WAIT_OBJECT_0 || !IsWindow(source)) {
                Stop(); source = nullptr; state = "waiting"; lastAutomaticScan = 0; return;
            }
            throw;
        }
        overlay = true; validFrame = false; redraw = true; state = "automatic";
        SetWindowTextW(status, L"저장한 설정으로 자동 연결됨. 해제 또는 Ctrl+Alt+Shift+D로 자동 적용 중지");
        Event("automatic_attached");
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
        dashboard.connection = overlayShown ? L"자동 적용 중" : editing ? L"영역 설정 중" : automatic ? L"자동 연결 대기" : L"자동 적용 꺼짐";
        if (control && IsWindowVisible(control) && !IsIconic(control)) InvalidateRect(control, nullptr, FALSE);
    }

    void Hide() {
        ShowWindow(surface, SW_HIDE); overlayShown = false;
    }

    void Stop() {
        Hide(); overlay = false; validFrame = false;
        if (GetCapture() == surface) ReleaseCapture();
        Event("stop_begin");
        graphics.reset(); state = "disabled";
        choosingMask = dragging = false;
        SetWindowTextW(status, L"해제됨: 캡처·GPU 자원 반환. 미리보기로 다시 시작할 수 있습니다.");
        Event("stop"); Sample();
    }

    void StartPreview() {
        Stop();
        autoSession = false;
        SetWindowLongPtrW(surface, GWL_EXSTYLE, WS_EX_APPWINDOW);
        RECT bounds{};
        if (!GetWindowRect(control, &bounds) || !SetWindowPos(surface, HWND_NOTOPMOST, bounds.left, bounds.bottom + 12, 640, 720, SWP_FRAMECHANGED | SWP_NOACTIVATE)) winrt::throw_last_error();
        graphics = std::make_unique<Graphics>();
        graphics->Initialize(source, surface, report);
        state = options.benchmark ? "benchmark" : "preview";
        cycleStartFrames = frames; Event("start_preview");
        SetWindowTextW(status, kakao ? L"미리보기에서 변환 영역을 드래그로 지정하세요. 보호 영역은 원래 색상을 유지합니다." : L"합성 창 미리보기: raw / inverse / masked 진단 모드 사용 가능");
    }

    void StartOverlay(bool saveProfile = true) {
        if (!graphics || !validFrame) { SetWindowTextW(status, L"미리보기의 첫 프레임을 먼저 확인하세요."); return; }
        if (kakao && !shader.apply.Valid()) { SetWindowTextW(status, L"미리보기에서 변환 영역을 먼저 선택하세요."); return; }
        if (saveProfile && kakao && !options.fixtureMode) SaveCurrentProfile();
        Hide(); overlay = true;
        choosingMask = dragging = false;
        SetWindowLongPtrW(surface, GWL_EXSTYLE, OverlayStyles);
        if (!SetLayeredWindowAttributes(surface, 0, 255, LWA_ALPHA)) winrt::throw_last_error();
        SetWindowPos(surface, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        state = "suspended"; Event("start_overlay");
        SetWindowTextW(status, L"적용 중: 다른 창·팝업을 가리면 숨김. Ctrl+Alt+Shift+D로 즉시 해제");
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
            if (!GetWindowRect(window, &other) || IntersectRect(&intersection, &rect, &other)) return false;
        }
        return true;
    }

    void Tick() {
        if (probeResetPending) return;
        const auto elapsed = GetTickCount64() - start;
        if (finishAt && elapsed >= finishAt) { Event("cycles_complete"); PostQuitMessage(0); return; }
        if ((options.fixtureMode || options.autoProbe) && elapsed >= static_cast<ULONGLONG>(options.seconds) * 1000) {
            Stop();
            if (options.cycles && completedCycles < options.cycles) { Event("cycles_timeout"); PostQuitMessage(2); }
            else PostQuitMessage(0);
            return;
        }
        AutoTick();
        if (!source) return;
        DWORD pid{}; GetWindowThreadProcessId(source, &pid);
        if (WaitForSingleObject(fixture.value, 0) != WAIT_TIMEOUT || !IsWindow(source) || pid != options.pid) {
            Stop(); Event("target_closed");
            source = nullptr;
            if (options.fixtureMode) PostQuitMessage(0);
            else if (automatic) { lastAutomaticScan = 0; state = "waiting"; }
            else RefreshTargets();
            return;
        }
        if (!graphics) {
            if (options.benchmark && options.cycles && !finishAt) StartPreview();
            return;
        }
        if (MonitorFromWindow(source, MONITOR_DEFAULTTONEAREST) != graphics->monitor) {
            if (autoSession && automatic) { Stop(); lastAutomaticScan = 0; return; }
            Stop(); if (kakao) shader.apply = {};
            SetWindowTextW(status, L"모니터 변경으로 해제됨. 미리보기에서 변환 영역을 다시 선택하세요.");
            Event("monitor_changed_requires_preview"); return;
        }
        RECT rect{};
        check_hresult(DwmGetWindowAttribute(source, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)));
        const bool changed = !EqualRect(&rect, &previousRect);
        const bool resized = rect.right - rect.left != previousRect.right - previousRect.left || rect.bottom - rect.top != previousRect.bottom - previousRect.top;
        previousRect = rect;
        if (changed) { Hide(); if (resized) validFrame = false; }
        if (kakao && ((resized && shader.apply.Valid()) || GetDpiForWindow(source) != targetDpi)) {
            if (autoSession && automatic) { Stop(); lastAutomaticScan = 0; return; }
            Stop(); shader.apply = {};
            SetWindowTextW(status, L"크기·배율 변경으로 해제됨. 미리보기에서 영역을 다시 선택하세요.");
            Event("mask_invalidated_by_geometry"); return;
        }
        bool canShow = options.autoProbe || !overlay || (!changed && CanShow(rect));
        if (!canShow) { Hide(); state = "suspended"; ++suspendedTicks; return; }
        shader.mode = mode; shader.showBounds = !overlay && kakao;
        const auto rendered = graphics->Render(shader, redraw);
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
        if (options.autoProbe) { state = "auto_probe"; return; }
        if (options.overlayProbe && !probeArmed && validFrame) { probeArmed = true; StartOverlay(); return; }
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
            RECT bounds{};
            if (!GetWindowRect(control, &bounds) || !SetWindowPos(surface, nullptr, bounds.left, bounds.bottom + 12, graphics->width, graphics->height, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW)) winrt::throw_last_error();
            state = "preview";
        }
    }

    void Fault(HRESULT error) {
        Hide(); graphics.reset(); state = "faulted";
        report << "{\"event\":\"error\",\"hresult\":" << static_cast<unsigned long>(error) << "}\n";
        report.flush();
        if (options.fixtureMode || options.autoProbe) PostQuitMessage(2);
        else {
            automatic = false;
            SendMessageW(automaticControl, BM_SETCHECK, BST_UNCHECKED, 0);
            SetWindowTextW(status, L"오류로 자동 적용을 중지했습니다. 해제 후 미리보기에서 다시 확인하세요.");
        }
    }

    void ScaleDashboard(UINT dpi, UINT previous) {
        dashboard.Fonts(dpi);
        struct Layout { HWND root; UINT dpi, previous; HFONT font; } layout{control, dpi, previous, dashboard.body};
        EnumChildWindows(control, [](HWND child, LPARAM param) -> BOOL {
            const auto& item = *reinterpret_cast<Layout*>(param);
            RECT rect{};
            if (GetDlgCtrlID(child) == 110) SendMessageW(child, CB_GETDROPPEDCONTROLRECT, 0, reinterpret_cast<LPARAM>(&rect));
            else GetWindowRect(child, &rect);
            MapWindowPoints(nullptr, item.root, reinterpret_cast<POINT*>(&rect), 2);
            SetWindowPos(child, nullptr, MulDiv(rect.left, item.dpi, item.previous), MulDiv(rect.top, item.dpi, item.previous),
                MulDiv(rect.right - rect.left, item.dpi, item.previous), MulDiv(rect.bottom - rect.top, item.dpi, item.previous), SWP_NOZORDER | SWP_NOACTIVATE);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(item.font), TRUE);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&layout));
        RECT client{0, 0, dashboard.Px(632), dashboard.Px(636)};
        AdjustWindowRectExForDpi(&client, static_cast<DWORD>(GetWindowLongPtrW(control, GWL_STYLE)), FALSE, 0, dpi);
        SetWindowPos(control, nullptr, 0, 0, client.right - client.left, client.bottom - client.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(control, nullptr, TRUE);
    }

    void Create(HINSTANCE instance) {
        WNDCLASSW wc{}; wc.hInstance = instance; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_KAKAO_APP));
        wc.hbrBackground = dashboard.background;
        wc.lpfnWndProc = ControlProc; wc.lpszClassName = L"WindowShadeControl";
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        wc.lpfnWndProc = SurfaceProc; wc.lpszClassName = L"WindowShadeSurface"; wc.hbrBackground = nullptr;
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        control = CreateWindowW(L"WindowShadeControl", L"KAKAO DARK",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
            760, 20, 780, 390, nullptr, nullptr, instance, nullptr);
        surface = CreateWindowExW(WS_EX_TOOLWINDOW, L"WindowShadeSurface", L"WindowShade GPU surface", WS_POPUP,
            760, 200, 640, 720, nullptr, nullptr, instance, nullptr);
        if (!control || !surface) winrt::throw_last_error();
        report << "{\"event\":\"surface_window\",\"id\":\"w-" << reinterpret_cast<UINT_PTR>(surface) << "\"}\n";
        const auto button = [&](int id, const wchar_t* label, int x, int y, int width) {
            return CreateWindowW(L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                x, y, width, 34, control, reinterpret_cast<HMENU>(INT_PTR(id)), instance, nullptr);
        };
        button(100, L"1  미리보기", 28, 365, 150);
        button(101, L"저장 후 적용", 28, 408, 260);
        button(102, L"자동 적용 해제", 300, 408, 160);
        button(103, L"Mode: masked", 472, 408, 132);
        status = CreateWindowW(L"STATIC", L"해제 상태로 시작됨. 대상을 선택해 주세요.", WS_CHILD | WS_VISIBLE,
            28, 448, 576, 34, control, nullptr, instance, nullptr);
        targetList = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
            28, 252, 436, 200, control, reinterpret_cast<HMENU>(110), instance, nullptr);
        button(111, L"창 다시 찾기", 478, 251, 126);
        mainConfirmed = CreateWindowW(L"BUTTON", L"로그인된 카카오톡의 적용할 창임을 확인", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            28, 294, 576, 26, control, reinterpret_cast<HMENU>(112), instance, nullptr);
        targetPath = CreateWindowW(L"EDIT", L"선택한 실행 경로: 없음", WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
            28, 328, 576, 25, control, nullptr, instance, nullptr);
        button(113, L"2  변환 영역 선택", 190, 365, 196);
        button(114, L"3  사진 보호 영역", 398, 365, 206);
        automaticControl = CreateWindowW(L"BUTTON", L"저장된 창에 자동 적용 · 현재 사용하는 창 1개", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            28, 137, 576, 28, control, reinterpret_cast<HMENU>(115), instance, nullptr);
        ScaleDashboard(GetDpiForWindow(control), 96);
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(control, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        const COLORREF caption = Dashboard::Header, text = Dashboard::Text;
        DwmSetWindowAttribute(control, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(control, DWMWA_TEXT_COLOR, &text, sizeof(text));
        const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(control, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        if (options.fixtureMode) {
            EnableWindow(automaticControl, FALSE);
            EnableWindow(targetList, FALSE); EnableWindow(mainConfirmed, FALSE);
            EnableWindow(GetDlgItem(control, 111), FALSE); EnableWindow(GetDlgItem(control, 113), FALSE); EnableWindow(GetDlgItem(control, 114), FALSE);
        } else {
            ShowWindow(GetDlgItem(control, 103), SW_HIDE); RefreshTargets();
            editing = false;
            SendMessageW(automaticControl, BM_SETCHECK, automatic ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(automaticControl, !saved.profiles.empty());
            if (loadingError) SetWindowTextW(status, L"설정 파일을 읽지 못해 자동 적용을 중지했습니다. 창과 영역을 다시 설정하세요.");
            else if (automatic) SetWindowTextW(status, L"저장한 설정을 불러왔습니다. 카카오톡 창을 사용하면 자동 연결됩니다.");
        }
        if (!RegisterHotKey(control, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'D')) winrt::throw_last_error();
        if (!WTSRegisterSessionNotification(control, NOTIFY_FOR_THIS_SESSION)) winrt::throw_last_error();
        hook = SetWinEventHook(EVENT_MIN, EVENT_MAX, nullptr,
            [](HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) {
                // 원격 프로세스 코드를 실행하지 않는 out-of-context 관찰
                if (activeEngine && (event == EVENT_SYSTEM_FOREGROUND || event == EVENT_SYSTEM_MOVESIZESTART || event == EVENT_OBJECT_SHOW))
                    PostMessageW(activeEngine->control, WindowEvent, 0, 0);
            }, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!hook) winrt::throw_last_error();
        if (!SetTimer(control, TickTimer, 34, nullptr) || !SetTimer(control, SampleTimer, 1000, nullptr)) winrt::throw_last_error();
        if (!options.benchmark && !options.overlayProbe && !options.autoProbe) ShowWindow(control, SW_SHOWNORMAL);
        Event("ready"); Sample();
        if (options.benchmark || options.overlayProbe) StartPreview();
    }
};

LRESULT CALLBACK SurfaceProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (!activeEngine) return DefWindowProcW(window, message, wparam, lparam);
    auto& engine = *activeEngine;
    if (message == WM_MOUSEACTIVATE && engine.overlay) return MA_NOACTIVATE;
    if (message == WM_CLOSE) { engine.Stop(); return 0; }
    if (engine.kakao && !engine.overlay && engine.graphics && engine.choosingMask) {
        if (message == WM_LBUTTONDOWN) {
            engine.dragStart = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            engine.dragging = true; SetCapture(window); return 0;
        }
        if ((message == WM_MOUSEMOVE || message == WM_LBUTTONUP) && engine.dragging) {
            const auto selected = SelectionRect(engine.dragStart.x, engine.dragStart.y, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), engine.graphics->width, engine.graphics->height);
            if (engine.exclusionMask) engine.shader.exclude = selected; else engine.shader.apply = selected;
            engine.redraw = true;
            if (message == WM_LBUTTONUP) {
                engine.dragging = false; engine.choosingMask = false; ReleaseCapture();
                SetWindowTextW(engine.status, L"선택 완료. 사진·아이콘의 원본 보존을 확인한 뒤 적용하세요.");
            }
            return 0;
        }
        if (message == WM_CAPTURECHANGED) { engine.dragging = false; return 0; }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK ControlProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (!activeEngine) return DefWindowProcW(window, message, wparam, lparam);
    auto& engine = *activeEngine;
    try {
        switch (message) {
        case WM_PAINT: engine.dashboard.Paint(window); return 0;
        case WM_PRINTCLIENT: engine.dashboard.Paint(window, reinterpret_cast<HDC>(wparam)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DRAWITEM:
            if (wparam >= 100 && wparam <= 114) { engine.dashboard.Button(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam)); return TRUE; }
            break;
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: {
            const auto dc = reinterpret_cast<HDC>(wparam);
            const bool field = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX || reinterpret_cast<HWND>(lparam) == engine.targetPath;
            SetTextColor(dc, Dashboard::Text); SetBkColor(dc, field ? Dashboard::Header : Dashboard::Background);
            return reinterpret_cast<LRESULT>(field ? engine.dashboard.field : engine.dashboard.background);
        }
        case WM_DPICHANGED: {
            const auto suggested = reinterpret_cast<RECT*>(lparam);
            SetWindowPos(window, nullptr, suggested->left, suggested->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            engine.ScaleDashboard(HIWORD(wparam), engine.dashboard.dpi); return 0;
        }
        case EngineProbeMessage:
            if (engine.options.autoProbe) {
                if (wparam == 10) {
                    engine.testActiveWindow = reinterpret_cast<HWND>(lparam); engine.lastAutomaticScan = 0;
                    return 1;
                }
                if (wparam == 11) {
                    engine.saved = LoadSettings(engine.options.settingsPath); engine.automatic = engine.saved.automatic;
                    engine.lastAutomaticScan = 0; return 1;
                }
                if (wparam == 12) return engine.automatic;
                if (wparam == 13) return static_cast<LRESULT>(engine.saved.profiles.size());
                if (wparam == 14) return reinterpret_cast<LRESULT>(engine.source);
                if (wparam == 4) { engine.choosingMask = true; engine.exclusionMask = false; return reinterpret_cast<LRESULT>(engine.surface); }
                if (wparam == 15) { engine.Sample(); return 1; }
                return (engine.graphics && engine.validFrame ? EngineHasFrame : 0);
            }
            if (!engine.options.overlayProbe) return 0;
            if (wparam == 1) {
                // 외부 동기 호출을 반환한 뒤 자체 메시지 루프에서 자원 해제
                engine.Hide(); PostMessageW(window, WM_COMMAND, 102, 0); return 1;
            }
            if (wparam == 2) {
                if (!lparam) { engine.Hide(); engine.probeResetPending = true; PostMessageW(window, EngineProbeMessage, 2, 1); return 1; }
                engine.Stop(); engine.kakao = true; engine.targetDpi = GetDpiForWindow(engine.source);
                engine.shader.apply = {}; engine.shader.exclude = {0, 0, .3f, 1};
                engine.probeArmed = true; engine.StartPreview(); engine.probeResetPending = false; return 1;
            }
            if (wparam == 3) { engine.StartOverlay(); return engine.overlay; }
            if (wparam == 4) { engine.choosingMask = true; engine.exclusionMask = false; return reinterpret_cast<LRESULT>(engine.surface); }
            if (wparam == 5) return engine.shader.apply.Valid();
            return (engine.validFrame && !engine.probeResetPending ? EngineHasFrame : 0) |
                (engine.overlayShown && IsWindowVisible(engine.surface) ? EngineOverlayVisible : 0) |
                (std::string(engine.state) == "suspended" ? EngineIsSuspended : 0);
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
            case 100:
                if (engine.options.fixtureMode || engine.SelectKakao()) engine.StartPreview();
                break;
            case 101: engine.StartOverlay(); break;
            case 102:
                if (engine.options.fixtureMode) engine.Stop(); else engine.DisableAutomatic();
                break;
            case 103:
                if (!engine.options.fixtureMode) break;
                engine.mode = (engine.mode + 1) % 3;
                engine.redraw = true;
                SetWindowTextW(reinterpret_cast<HWND>(lparam), engine.mode == 0 ? L"Mode: raw" : engine.mode == 1 ? L"Mode: inverse" : L"Mode: masked");
                engine.Event("change_mode"); break;
            case 110:
                if (HIWORD(wparam) == CBN_SELCHANGE) {
                    engine.editing = true;
                    engine.Stop(); engine.source = nullptr; engine.options.pid = 0; engine.kakao = false;
                    if (engine.fixture.value) { CloseHandle(engine.fixture.value); engine.fixture.value = nullptr; }
                    SendMessageW(engine.mainConfirmed, BM_SETCHECK, BST_UNCHECKED, 0);
                    const auto index = SendMessageW(engine.targetList, CB_GETCURSEL, 0, 0);
                    if (index != CB_ERR) SetWindowTextW(engine.targetPath, engine.candidates.at(static_cast<size_t>(index)).path.c_str());
                }
                break;
            case 111:
                if (!engine.options.fixtureMode) engine.RefreshTargets();
                break;
            case 112:
                if (!engine.options.fixtureMode && SendMessageW(engine.mainConfirmed, BM_GETCHECK, 0, 0) != BST_CHECKED) engine.Stop();
                break;
            case 113: case 114:
                if (!engine.kakao || !engine.graphics || engine.overlay) {
                    SetWindowTextW(engine.status, L"카카오톡 미리보기를 먼저 시작하세요."); break;
                }
                engine.exclusionMask = LOWORD(wparam) == 114; engine.choosingMask = true;
                SetWindowTextW(engine.status, engine.exclusionMask ? L"미리보기 이미지에서 보호할 사진 영역을 드래그하세요." : L"미리보기 이미지에서 어둡게 표시할 영역을 드래그하세요.");
                break;
            case 115:
                if (engine.options.fixtureMode) break;
                if (SendMessageW(engine.automaticControl, BM_GETCHECK, 0, 0) != BST_CHECKED) engine.DisableAutomatic();
                else if (!engine.saved.profiles.empty()) {
                    auto next = engine.saved; next.automatic = true;
                    SaveSettings(engine.options.settingsPath, next); engine.saved = std::move(next);
                    engine.Stop(); engine.automatic = true; engine.editing = false; engine.autoSession = true;
                    engine.lastAutomaticScan = 0;
                    SetWindowTextW(engine.status, L"자동 적용이 켜졌습니다. 설정된 카카오톡 창으로 돌아가세요.");
                }
                break;
            }
            return 0;
        case WM_TIMER:
            if (wparam == TickTimer) engine.Tick(); else engine.Sample();
            return 0;
        case WindowEvent:
            if (engine.overlay) { engine.Hide(); engine.state = "suspended"; }
            return 0;
        case WM_HOTKEY:
            if (engine.options.fixtureMode) engine.Stop(); else engine.DisableAutomatic();
            engine.Event("emergency_hotkey"); return 0;
        case WM_WTSSESSION_CHANGE:
            if (wparam == WTS_SESSION_LOCK || wparam == WTS_CONSOLE_DISCONNECT || wparam == WTS_REMOTE_DISCONNECT) {
                engine.locked = true; engine.Stop(); engine.Event("session_stopped");
            } else if (wparam == WTS_SESSION_UNLOCK || wparam == WTS_CONSOLE_CONNECT || wparam == WTS_REMOTE_CONNECT) engine.locked = false;
            return 0;
        case WM_POWERBROADCAST:
            if (wparam == PBT_APMSUSPEND) { engine.Stop(); engine.Event("power_stopped"); }
            return TRUE;
        case WM_DISPLAYCHANGE:
            engine.Stop(); if (engine.kakao) engine.shader.apply = {};
            SetWindowTextW(engine.status, L"디스플레이 변경으로 해제됨. 미리보기에서 다시 확인하세요."); return 0;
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
        auto options = ParseOptions();
        if (!options.fixtureMode && !options.autoProbe) return RunAutomatic(std::move(options), instance);
        Engine engine(std::move(options)); activeEngine = &engine;
        engine.Create(instance);
        RequestBorderlessAccess();
        MSG message{}; BOOL result{};
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            if (!IsDialogMessageW(engine.control, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
        }
        activeEngine = nullptr;
        return result == -1 ? 2 : static_cast<int>(message.wParam);
    } catch (const winrt::hresult_error&) { activeEngine = nullptr; return 2; }
      catch (const std::exception&) { activeEngine = nullptr; return 2; }
}
