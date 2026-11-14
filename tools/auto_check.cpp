#include <windows.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <functional>
#include <string>
#include "probe_protocol.h"
#include "../src/profile.h"
#include "../src/palette.h"

namespace {
struct Process {
    PROCESS_INFORMATION info{};
    ~Process() { Close(); }
    void Close() {
        if (!info.hProcess) return;
        if (WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(info.hProcess, 0);
        CloseHandle(info.hProcess); CloseHandle(info.hThread); info = {};
    }
    void Start(const std::filesystem::path& executable, const std::wstring& arguments) {
        auto command = L"\"" + executable.wstring() + L"\" " + arguments;
        STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info)) throw std::runtime_error("Cannot start child");
        if (WaitForInputIdle(info.hProcess, 10000) != 0) throw std::runtime_error("Child not ready");
    }
};
HWND FindWindowFor(DWORD pid, const wchar_t* className) {
    struct Search { DWORD pid; const wchar_t* name; HWND result; } search{pid, className, nullptr};
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(value); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        wchar_t name[128]{}; GetClassNameW(window, name, 128);
        if (pid == search.pid && std::wstring(name) == search.name) { search.result = window; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.result;
}
LRESULT Query(HWND control, WPARAM command, LPARAM value = 0) {
    DWORD_PTR result{};
    if (!SendMessageTimeoutW(control, EngineProbeMessage, command, value, SMTO_ABORTIFHUNG, 2000, &result)) return -1;
    return static_cast<LRESULT>(result);
}
bool Wait(const std::function<bool()>& predicate) {
    const auto until = GetTickCount64() + 5000;
    do { if (predicate()) return true; Sleep(20); } while (GetTickCount64() < until);
    return false;
}
void Check(bool condition, const char* test) {
    std::cout << "{\"test\":\"" << test << "\",\"result\":\"" << (condition ? "PASS" : "FAIL") << "\"}\n" << std::flush;
    if (!condition) throw std::runtime_error(test);
}
void CloseApplication(Process& process, HWND window) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(process.info.hProcess, 3000) != WAIT_OBJECT_0) throw std::runtime_error("Child close timed out");
    process.Close();
}
bool DashboardLayout(HWND window) {
    RECT client{}; GetClientRect(window, &client);
    bool valid = true;
    struct Layout { RECT client; HWND window; bool* valid; } layout{client, window, &valid};
    EnumChildWindows(window, [](HWND child, LPARAM value) -> BOOL {
        auto& layout = *reinterpret_cast<Layout*>(value);
        RECT rect{}; GetWindowRect(child, &rect);
        MapWindowPoints(nullptr, layout.window, reinterpret_cast<POINT*>(&rect), 2);
        if (rect.left < 0 || rect.top < 0 || rect.right > layout.client.right || rect.bottom > layout.client.bottom) *layout.valid = false;
        const auto id = GetDlgCtrlID(child);
        if (id >= 100 && id <= 115 && id != 110) {
            wchar_t text[128]{}; GetWindowTextW(child, text, 128);
            const auto dc = GetDC(child); const auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(child, WM_GETFONT, 0, 0)));
            SIZE size{}; GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &size);
            if (size.cx + (id == 112 || id == 115 ? 22 : 8) > rect.right - rect.left || size.cy > rect.bottom - rect.top) *layout.valid = false;
            SelectObject(dc, old); ReleaseDC(child, dc);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&layout));
    return valid;
}
void DashboardSnapshot(HWND window) {
    // 시험 프로그램 자체의 설정 창만 렌더링하며 데스크톱 픽셀 캡처 제외
    Gdiplus::GdiplusStartupInput input; ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) throw std::runtime_error("GDI+ startup failed");
    RECT rect{}; GetClientRect(window, &rect);
    const auto dc = GetDC(window), memory = CreateCompatibleDC(dc);
    const auto bitmap = CreateCompatibleBitmap(dc, rect.right, rect.bottom);
    const auto old = SelectObject(memory, bitmap);
    ShowWindow(window, SW_SHOWNOACTIVATE); UpdateWindow(window);
    PrintWindow(window, memory, PW_CLIENTONLY | 2);
    const bool printed = GetPixel(memory, 1, 1) == RGB(KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND);
    ShowWindow(window, SW_HIDE);
    SelectObject(memory, old);
    bool saved{};
    {
        Gdiplus::Bitmap image(bitmap, nullptr);
        const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
        saved = image.Save(L"measurements/dashboard.png", &png, nullptr) == Gdiplus::Ok;
    }
    DeleteObject(bitmap); DeleteDC(memory); ReleaseDC(window, dc); Gdiplus::GdiplusShutdown(token);
    Check(printed && saved, "dashboard_native_render_snapshot");
}
void Configure(HWND control, HWND source, DWORD pid, const std::filesystem::path& settings, size_t count) {
    Query(control, 10, reinterpret_cast<LPARAM>(source));
    PostMessageW(control, WM_COMMAND, 111, 0);
    Check(Wait([&] { return Query(control, 14) == 0; }), "configuration_pauses_automatic_capture");
    const auto list = GetDlgItem(control, 110);
    const auto suffix = L"/ PID " + std::to_wstring(pid);
    int selected = -1;
    const auto entries = SendMessageW(list, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < entries; ++i) {
        wchar_t label[256]{}; SendMessageW(list, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(label));
        if (std::wstring(label).ends_with(suffix)) { selected = i; break; }
    }
    Check(selected >= 0, "synthetic_target_discovery");
    SendMessageW(list, CB_SETCURSEL, selected, 0);
    SendMessageW(control, WM_COMMAND, MAKEWPARAM(110, CBN_SELCHANGE), 0);
    SendMessageW(GetDlgItem(control, 112), BM_SETCHECK, BST_CHECKED, 0);
    PostMessageW(control, WM_COMMAND, 100, 0);
    Check(Wait([&] { return Query(control, 0) == EngineHasFrame && Query(control, 14) == reinterpret_cast<LRESULT>(source); }), "initial_preview_frame");
    const auto surface = reinterpret_cast<HWND>(Query(control, 4));
    RECT client{}; GetClientRect(surface, &client);
    SendMessageW(surface, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(0, 0));
    SendMessageW(surface, WM_LBUTTONUP, 0, MAKELPARAM(client.right, client.bottom));
    PostMessageW(control, WM_COMMAND, 101, 0);
    Check(Wait([&] {
        if (!std::filesystem::exists(settings)) return false;
        const auto saved = LoadSettings(settings);
        return saved.automatic && saved.profiles.size() == count;
    }), "apply_saves_automatic_profile");
}
}

int wmain() {
    try {
        std::filesystem::create_directories(L"measurements");
        const auto settings = std::filesystem::absolute(L"measurements/auto-check.settings");
        WindowProfile profile{L"C:\\시험 폴더\\KakaoTalk.exe", "main-test", 640, 720, 168, {0, 0, 1, 1}, {0, 0, .3f, 1}};
        SaveSettings(settings, {true, {profile}});
        const auto restored = LoadSettings(settings);
        Check(restored.automatic && restored.profiles.size() == 1 && restored.profiles[0].executable == profile.executable, "unicode_settings_roundtrip");
        ShaderSettings resolved;
        Check(ResolveProfile(profile, 1000, 900, 168, resolved) && resolved.apply.right == 1 && std::abs(resolved.exclude.right - .192f) < .0001f, "resize_anchors_keep_photo_column_width");
        Check(ResolveProfile(profile, 1280, 1440, 336, resolved) && resolved.exclude.right == .3f, "dpi_scaled_profile");
        Check(!ResolveProfile(profile, 100, 720, 168, resolved), "incompatible_geometry_rejected");
        { std::ofstream corrupt(settings); corrupt << "WindowShade 99\nautomatic 1\nprofiles 1\n"; }
        bool rejected{};
        try { (void)LoadSettings(settings); } catch (const std::runtime_error&) { rejected = true; }
        Check(rejected, "corrupt_settings_rejected");
        { std::ofstream corrupt(settings, std::ios::binary); corrupt << "WindowShade 1\nautomatic 1\nprofiles 1\nprofile \"\xff\" \"main-test\" 640 720 168\napply 0 0 1 1\nexclude 0 0 .3 1\n"; }
        rejected = false;
        try { (void)LoadSettings(settings); } catch (const std::runtime_error&) { rejected = true; }
        Check(rejected, "invalid_utf8_settings_rejected");

        wchar_t own[MAX_PATH]{}; GetModuleFileNameW(nullptr, own, MAX_PATH);
        const auto directory = std::filesystem::path(own).parent_path();
        Process application;
        int run{};
        const auto startApplication = [&] {
            const auto arguments = L"--auto-probe --settings \"" + settings.wstring() + L"\" --seconds 120 --report measurements/auto-engine-" + std::to_wstring(++run) + L".jsonl";
            application.Start(directory / L"WindowShade.exe", arguments);
        };
        startApplication();
        auto control = FindWindowFor(application.info.dwProcessId, L"WindowShadeControl");
        Check(control && Query(control, 12) == 0 && Query(control, 0) == 0, "corrupt_settings_boots_without_capture");
        wchar_t title[64]{}; GetWindowTextW(control, title, 64);
        Check(std::wstring(title) == L"KAKAO DARK" && DashboardLayout(control), "korean_dashboard_title_and_layout");
        DashboardSnapshot(control);
        const auto actualDpi = GetDpiForWindow(control);
        for (UINT dpi : {96u, 144u, 168u, 192u, actualDpi}) {
            RECT suggested{}; GetWindowRect(control, &suggested);
            SendMessageW(control, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
            Check(DashboardLayout(control), "dashboard_synthetic_dpi_layout");
        }
        CloseApplication(application, control);
        SaveSettings(settings, {});

        Process first; first.Start(directory / L"WindowShade.Fixture.exe", L"--automated");
        const auto firstWindow = FindWindowFor(first.info.dwProcessId, L"WindowShadeFixture");
        startApplication();
        control = FindWindowFor(application.info.dwProcessId, L"WindowShadeControl");
        DashboardSnapshot(control);
        Configure(control, firstWindow, first.info.dwProcessId, settings, 1);
        Query(control, 15);
        CloseApplication(application, control);

        startApplication();
        control = FindWindowFor(application.info.dwProcessId, L"WindowShadeControl");
        Query(control, 10, reinterpret_cast<LPARAM>(firstWindow));
        Check(Wait([&] { return Query(control, 0) == EngineHasFrame; }), "app_restart_reuses_profile_without_selection");
        Query(control, 15);
        const auto firstKey = WindowKey(firstWindow);
        CloseApplication(first, firstWindow);
        Check(Wait([&] { return Query(control, 0) == 0; }), "target_exit_releases_capture");
        first.Start(directory / L"WindowShade.Fixture.exe", L"--automated");
        const auto replacement = FindWindowFor(first.info.dwProcessId, L"WindowShadeFixture");
        Query(control, 10, reinterpret_cast<LPARAM>(replacement));
        Check(firstKey == WindowKey(replacement) && Wait([&] { return Query(control, 0) == EngineHasFrame && Query(control, 14) == reinterpret_cast<LRESULT>(replacement); }), "new_pid_and_hwnd_reconnect_automatically");

        Process other; other.Start(directory / L"WindowShade.Fixture.exe", L"--automated --alternate");
        const auto otherWindow = FindWindowFor(other.info.dwProcessId, L"WindowShadeFixtureOther");
        Query(control, 10, reinterpret_cast<LPARAM>(otherWindow));
        Check(Wait([&] { return Query(control, 0) == 0; }), "unknown_window_kind_not_captured");
        Configure(control, otherWindow, other.info.dwProcessId, settings, 2);
        Query(control, 10, reinterpret_cast<LPARAM>(replacement));
        Check(Wait([&] { return Query(control, 0) == EngineHasFrame && Query(control, 14) == reinterpret_cast<LRESULT>(replacement); }), "known_window_kind_switches_automatically");
        Query(control, 10, reinterpret_cast<LPARAM>(otherWindow));
        Check(Wait([&] { return Query(control, 0) == EngineHasFrame && Query(control, 14) == reinterpret_cast<LRESULT>(otherWindow); }), "second_window_kind_reuses_saved_mask");
        Query(control, 15);
        PostMessageW(control, WM_COMMAND, 102, 0);
        Check(Wait([&] { return Query(control, 12) == 0 && Query(control, 0) == 0 && !LoadSettings(settings).automatic; }), "emergency_stop_disables_and_persists_automatic_mode");
        Query(control, 10, reinterpret_cast<LPARAM>(replacement)); Sleep(700);
        Check(Query(control, 0) == 0, "stopped_overlay_does_not_reappear");
        CloseApplication(application, control);
        startApplication();
        control = FindWindowFor(application.info.dwProcessId, L"WindowShadeControl");
        Query(control, 10, reinterpret_cast<LPARAM>(replacement)); Sleep(700);
        Check(Query(control, 12) == 0 && Query(control, 0) == 0, "restart_respects_saved_disable");
        CloseApplication(application, control);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Auto check failed: " << error.what() << '\n'; return 1;
    }
}
