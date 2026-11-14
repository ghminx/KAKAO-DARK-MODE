#include <windows.h>
#include <algorithm>
#include <objidl.h>
#include <gdiplus.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <memory>
#include "probe_protocol.h"
#include "../src/palette.h"

namespace {
constexpr UINT AutomaticProbe = WM_APP + 40;
struct Process {
    PROCESS_INFORMATION info{};
    ~Process() { Close(); }
    void Close() {
        if (!info.hProcess) return;
        if (WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(info.hProcess, 0);
        CloseHandle(info.hThread); CloseHandle(info.hProcess); info = {};
    }
    void Start(const std::filesystem::path& executable, const std::wstring& arguments) {
        auto command = L"\"" + executable.wstring() + L"\" " + arguments;
        STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info) || WaitForInputIdle(info.hProcess, 10000))
            throw std::runtime_error("Cannot initialize child");
    }
};
HWND Find(DWORD pid, const wchar_t* name) {
    struct Search { DWORD pid; const wchar_t* name; HWND found; } search{pid, name, nullptr};
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(value); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        wchar_t name[128]{}; GetClassNameW(window, name, 128);
        if (pid == search.pid && std::wstring(name) == search.name) { search.found = window; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search)); return search.found;
}
LRESULT Query(HWND window, WPARAM command, LPARAM value = 0, UINT message = AutomaticProbe) {
    DWORD_PTR result{};
    if (!SendMessageTimeoutW(window, message, command, value, SMTO_ABORTIFHUNG, 3000, &result)) return -1;
    return static_cast<LRESULT>(result);
}
bool Wait(const std::function<bool()>& predicate, DWORD milliseconds = 6000) {
    const auto until = GetTickCount64() + milliseconds;
    do {
        // 자체 합성 팝업의 동기 페인트 요청 처리로 교차 스레드 대기 방지
        MSG message{}; while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        if (predicate()) return true;
        Sleep(30);
    } while (GetTickCount64() < until);
    return false;
}
void Check(bool condition, const char* name) {
    std::cout << "{\"test\":\"" << name << "\",\"result\":\"" << (condition ? "PASS" : "FAIL") << "\"}\n" << std::flush;
    if (!condition) throw std::runtime_error(name);
}
void Place(HWND window, int x, int y, int width = 640, int height = 720) {
    SetWindowPos(window, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
bool RegionContains(HWND window, int screenX, int screenY) {
    RECT rect{}; GetWindowRect(window, &rect);
    const auto region = CreateRectRgn(0, 0, 0, 0); const auto type = GetWindowRgn(window, region);
    const bool inside = type != ERROR && PtInRegion(region, screenX - rect.left, screenY - rect.top);
    DeleteObject(region); return inside;
}
void Snapshot(HWND window) {
    Gdiplus::GdiplusStartupInput input; ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) throw std::runtime_error("Cannot start image writer");
    RECT rect{}; GetClientRect(window, &rect);
    const auto dc = GetDC(window), memory = CreateCompatibleDC(dc);
    const auto bitmap = CreateCompatibleBitmap(dc, rect.right, rect.bottom); const auto old = SelectObject(memory, bitmap);
    ShowWindow(window, SW_SHOWNOACTIVATE); UpdateWindow(window);
    const bool painted = Wait([&] { return PrintWindow(window, memory, PW_CLIENTONLY | 2) &&
        GetPixel(memory, 1, 1) == RGB(KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND); }, 3000);
    ShowWindow(window, SW_HIDE);
    SelectObject(memory, old); bool saved{};
    { Gdiplus::Bitmap image(bitmap, nullptr);
      const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
      saved = image.Save(L"measurements/simple-dashboard.png", &png, nullptr) == Gdiplus::Ok; }
    DeleteObject(bitmap); DeleteDC(memory); ReleaseDC(window, dc); Gdiplus::GdiplusShutdown(token);
    Check(painted && saved, "minimal_korean_ui_render");
}
void CloseApp(Process& app, HWND control) {
    PostMessageW(control, WM_COMMAND, 205, 0);
    Check(WaitForSingleObject(app.info.hProcess, 5000) == WAIT_OBJECT_0, "clean_exit"); app.Close();
}
void LivePopup(HWND control, bool observeExisting) {
    struct Input { HWND root{}, editor{}; DWORD pid{}; } input;
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        auto& input = *reinterpret_cast<Input*>(value);
        if (!IsWindowVisible(window) || IsIconic(window)) return TRUE;
        DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return TRUE;
        wchar_t path[32768]{}; DWORD size = 32768;
        const bool kakao = QueryFullProcessImageNameW(process, 0, path, &size) && _wcsicmp(std::filesystem::path(path).filename().c_str(), L"KakaoTalk.exe") == 0;
        CloseHandle(process); if (!kakao) return TRUE;
        EnumChildWindows(window, [](HWND child, LPARAM value) -> BOOL {
            auto& input = *reinterpret_cast<Input*>(value);
            wchar_t name[128]{}; GetClassNameW(child, name, 128);
            if (GetDlgCtrlID(child) == 1006 && _wcsnicmp(name, L"RICHEDIT", 8) == 0) { input.editor = child; return FALSE; }
            return TRUE;
        }, value);
        if (input.editor) { input.root = window; input.pid = pid; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&input));
    if (!input.editor) {
        std::cout << "{\"test\":\"actual_kakao_context_popup\",\"result\":\"NOT_RUN\",\"reason\":\"no_editor_or_existing_menu\"}\n" << std::flush; return;
    }
    RECT editor{}; GetWindowRect(input.editor, &editor);
    const auto overlay = reinterpret_cast<HWND>(Query(control, 4, reinterpret_cast<LPARAM>(input.root)));
    if (!overlay || !IsWindowVisible(overlay)) {
        std::cout << "{\"test\":\"actual_kakao_context_popup\",\"result\":\"NOT_RUN\",\"reason\":\"input_window_not_visible_or_closed\"}\n" << std::flush;
        return;
    }
    Check(true, "actual_input_window_overlay_visible_before_popup");
    struct Popups { DWORD pid; RECT root; std::vector<HWND> before; HWND found{}; } popups{input.pid};
    GetWindowRect(input.root, &popups.root);
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        auto& popups = *reinterpret_cast<Popups*>(value); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        if (pid == popups.pid && IsWindowVisible(window)) popups.before.push_back(window);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&popups));
    if (observeExisting) { popups.before.clear(); popups.before.push_back(input.root); }
    else PostMessageW(input.editor, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(input.editor), MAKELPARAM(editor.left + 20, editor.top + 20));
    HWND menu{};
    const auto findPopup = [&] {
        EnumWindows([](HWND window, LPARAM value) -> BOOL {
            auto& popups = *reinterpret_cast<Popups*>(value); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
            if (pid != popups.pid || !IsWindowVisible(window) || std::find(popups.before.begin(), popups.before.end(), window) != popups.before.end()) return TRUE;
            RECT bounds{}, intersection{}; GetWindowRect(window, &bounds);
            if (bounds.right - bounds.left >= popups.root.right - popups.root.left || bounds.bottom - bounds.top >= popups.root.bottom - popups.root.top || !IntersectRect(&intersection, &bounds, &popups.root)) return TRUE;
            popups.found = window; return FALSE;
        }, reinterpret_cast<LPARAM>(&popups));
        menu = popups.found; return menu != nullptr;
    };
    bool opened = Wait(findPopup, observeExisting ? 15000 : 1500);
    if (!opened && !observeExisting) {
        // 카카오톡 편집기의 자체 우클릭 처리에 대한 창 메시지 요청, 전역 포인터 이동 제외
        PostMessageW(input.editor, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(20, 20));
        PostMessageW(input.editor, WM_RBUTTONUP, 0, MAKELPARAM(20, 20));
        opened = Wait(findPopup, 3000);
    }
    bool uncovered{}, darkPopup{};
    if (opened) {
        RECT popup{}, root{}, intersection{}; GetWindowRect(menu, &popup); GetWindowRect(input.root, &root);
        if (IntersectRect(&intersection, &popup, &root)) {
            const int x = (intersection.left + intersection.right) / 2, y = (intersection.top + intersection.bottom) / 2;
            uncovered = Wait([&] { return !IsWindowVisible(overlay) || !RegionContains(overlay, x, y); });
        }
        darkPopup = Wait([&] { const auto popupOverlay = reinterpret_cast<HWND>(Query(control, 4, reinterpret_cast<LPARAM>(menu))); return popupOverlay && IsWindowVisible(popupOverlay); });
    }
    // 직접 요청한 메뉴만 취소하며 키 입력·항목 선택·메시지 전송 제외
    GUITHREADINFO gui{sizeof(gui)};
    if (GetGUIThreadInfo(GetWindowThreadProcessId(input.editor, nullptr), &gui) && gui.hwndMenuOwner) PostMessageW(gui.hwndMenuOwner, WM_CANCELMODE, 0, 0);
    PostMessageW(input.editor, WM_CANCELMODE, 0, 0); PostMessageW(input.root, WM_CANCELMODE, 0, 0);
    if (opened) PostMessageW(menu, WM_CLOSE, 0, 0);
    const bool closed = Wait([&] { return !menu || !IsWindow(menu) || !IsWindowVisible(menu); }, 3000);
    if (!opened) std::cout << "{\"test\":\"actual_kakao_context_popup\",\"result\":\"NOT_SUPPORTED\",\"reason\":\"context_menu_not_created\"}\n";
    else { Check(darkPopup, "actual_kakao_popup_automatically_dark"); Check(uncovered, "actual_kakao_popup_not_covered"); Check(closed, "actual_kakao_popup_closed_without_selection"); }
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        const bool baseline = argc == 2 && std::wstring(argv[1]) == L"--motion-baseline";
        const bool motion = baseline || (argc == 2 && std::wstring(argv[1]) == L"--motion");
        const bool observe = argc == 2 && std::wstring(argv[1]) == L"--observe-popup";
        const bool live = observe || (argc == 2 && std::wstring(argv[1]) == L"--live");
        if (argc > 1 && !live && !motion) return 2;
        std::filesystem::create_directories(L"measurements");
        wchar_t own[32768]{}; GetModuleFileNameW(nullptr, own, 32768); const auto directory = std::filesystem::path(own).parent_path();
        const auto settings = std::filesystem::absolute(live ? L"measurements/live-auto.settings" : motion ? baseline ? L"measurements/motion-before.settings" : L"measurements/motion-after.settings" : L"measurements/multi.settings");
        if (live) { std::ofstream output(settings); output << "KakaoDark 1\ndark 1\nstartup 0\n"; }
        else std::filesystem::remove(settings);
        const auto arguments = std::wstring(live ? L"--live-check" : L"--test-multi") + L" --settings \"" + settings.wstring() + L"\" --seconds 120 --report measurements/" + (live ? L"live-automatic.jsonl" : L"multi-engine.jsonl");
        Process app; app.Start(directory / (baseline ? L"WindowShade.MotionBaseline.exe" : L"WindowShade.exe"), arguments + (motion ? baseline ? L" --report measurements/motion-before-engine.jsonl" : L" --report measurements/motion-after-engine.jsonl" : L""));
        auto control = Find(app.info.dwProcessId, L"KakaoDarkControl"); Check(control != nullptr, "automatic_app_ready");
        if (live) {
            Check(Wait([&] { return Query(control, 0) > 0; }), "actual_kakao_discovered_without_selection");
            std::cout << "{\"event\":\"live_test_ready\",\"control\":" << reinterpret_cast<UINT_PTR>(control) << ",\"pid\":" << app.info.dwProcessId << "}\n" << std::flush;
            Check(Wait([&] { return Query(control, 2) > 0; }, 15000), "actual_kakao_overlay_visible");
            Check(Query(control, 7) == 1 && Query(control, 8) == 1, "actual_kakao_shared_device_without_copy_texture");
            LivePopup(control, observe);
            Sleep(10000);
            Query(control, 5);
            PostMessageW(control, WM_COMMAND, 201, 0);
            Check(Wait([&] { return Query(control, 1) == 0 && Query(control, 6) == 0; }), "actual_kakao_basic_mode_restores_and_releases");
            PostMessageW(control, WM_COMMAND, 201, 0);
            Check(Wait([&] { return Query(control, 2) > 0; }), "actual_kakao_dark_mode_resumes");
            Query(control, 5); CloseApp(app, control); return 0;
        }
        Check(Query(control, 0) == 0 && Query(control, 6) == 1, "first_launch_waits_without_manual_configuration");
        int children{};
        EnumChildWindows(control, [](HWND, LPARAM value) -> BOOL { ++*reinterpret_cast<int*>(value); return TRUE; }, reinterpret_cast<LPARAM>(&children));
        Check(children == 4 && !GetDlgItem(control, 110) && !GetDlgItem(control, 113), "only_status_toggle_hide_and_startup_controls");
        Snapshot(control);
        Process first, second; first.Start(directory / L"WindowShade.Fixture.exe", L"--automated --probe"); second.Start(directory / L"WindowShade.Fixture.exe", L"--automated --alternate --probe");
        auto one = Find(first.info.dwProcessId, L"WindowShadeFixture"), two = Find(second.info.dwProcessId, L"WindowShadeFixtureOther");
        Place(one, 40, 40); Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "two_window_kinds_automatically_dark_without_profiles");
        Check(Query(control, 7) == 1 && Query(control, 8) == 1, "shared_device_and_zero_copy_textures");
        if (!baseline) Check(Wait([&] { return Query(control, 11) == 2; }), "allowed_capture_sessions_disable_border");
        const auto overlay = reinterpret_cast<HWND>(Query(control, 4, reinterpret_cast<LPARAM>(one)));
        if (motion) {
            std::vector<double> times;
            std::unique_ptr<void, decltype(&CloseHandle)> timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS), CloseHandle);
            if (!timer) throw std::runtime_error("High resolution timer unavailable");
            int hidden{};
            for (int step = 0; step < 80; ++step) {
                const int x = 40 + (step % 10) * 8, y = 40 + (step % 7) * 2;
                const auto begin = std::chrono::steady_clock::now(); Place(one, x, y);
                do {
                    MSG message{}; while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
                    RECT current{}; GetWindowRect(overlay, &current);
                    if (current.left == x && current.top == y) break;
                    LARGE_INTEGER due{}; due.QuadPart = -10000;
                    if (!SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE)) throw std::runtime_error("Motion timer failed");
                    WaitForSingleObject(timer.get(), 20);
                } while (std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(150));
                times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
                hidden += !IsWindowVisible(overlay); Sleep(2);
            }
            std::sort(times.begin(), times.end());
            std::cout << "{\"probe\":\"movement_latency\",\"steps\":80,\"median_ms\":" << times[40] << ",\"p95_ms\":" << times[76]
                << ",\"max_ms\":" << times.back() << ",\"hidden_steps\":" << hidden << "}\n" << std::flush;
            const bool fast = times[76] <= 1000. / 60;
            if (!baseline) {
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveStart), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 1; }), "interactive_move_begin_received");
                Check(IsWindowVisible(overlay), "interactive_move_keeps_dark_surface_visible");
                Place(one, 88, 80);
                Check(Wait([&] { RECT r{}; GetWindowRect(overlay, &r); return IsWindowVisible(overlay) && r.left == 88 && r.top == 80; }), "interactive_move_repositions_existing_dark_surface");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveEnd), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 0 && IsWindowVisible(overlay); }), "interactive_move_end_resumes_overlay");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveStart), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 1; }), "interactive_resize_begin_received");
                Place(one, 88, 80, 660, 740);
                Check(Wait([&] { return !IsWindowVisible(overlay); }), "interactive_resize_hides_wrong_size_frame");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveEnd), 0, FixtureProbeMessage);
                Check(Wait([&] { return IsWindowVisible(overlay) && Query(control, 10, reinterpret_cast<LPARAM>(one)) == 0; }), "interactive_resize_end_rebuilds_and_resumes");
            }
            CloseApp(app, control); Check(fast, "movement_p95_within_one_60hz_frame"); return 0;
        }
        Check((GetWindowLongPtrW(overlay, GWL_EXSTYLE) & (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) == (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT), "overlays_do_not_activate_or_receive_input");
        const auto before = Query(control, 3); Sleep(3000);
        Check(Query(control, 3) > before && Query(control, 5) == 0, "multiple_capture_frames_progress_without_error");
        Place(two, 300, 140);
        Check(Wait([&] { return !RegionContains(overlay, 350, 200) && RegionContains(overlay, 80, 80); }), "overlapping_window_is_excluded_from_lower_overlay");
        Place(two, 40, 40);
        Check(Wait([&] { return Query(control, 1) == 1 && Query(control, 2) == 1; }), "fully_occluded_window_releases_capture");
        Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "uncovered_window_automatically_recovers");
        const auto popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Synthetic external popup", WS_POPUP | WS_BORDER, 160, 180, 200, 120, one, nullptr, nullptr, nullptr);
        Place(popup, 160, 180, 200, 120);
        UpdateWindow(popup);
        Check(Wait([&] {
            for (auto window = GetTopWindow(nullptr); window && window != one; window = GetWindow(window, GW_HWNDNEXT)) if (window == popup) return true;
            return false;
        }), "external_popup_is_above_target_before_occlusion_check");
        const bool excluded = Wait([&] { return !RegionContains(overlay, 200, 220); });
        if (!excluded) {
            bool above{};
            for (auto window = GetTopWindow(nullptr); window && window != one; window = GetWindow(window, GW_HWNDNEXT)) if (window == popup) above = true;
            std::cout << "{\"probe\":\"external_popup\",\"created\":" << (popup != nullptr) << ",\"visible\":" << IsWindowVisible(popup)
                << ",\"above_source\":" << above << ",\"overlay_still_current\":" << (Query(control, 4, reinterpret_cast<LPARAM>(one)) == reinterpret_cast<LRESULT>(overlay)) << "}\n";
        }
        Check(excluded, "external_popup_not_covered");
        DestroyWindow(popup);
        Check(Wait([&] { return RegionContains(overlay, 200, 220); }), "popup_close_restores_dark_region");
        Query(one, static_cast<WPARAM>(FixtureProbe::OpenPopup), 0, FixtureProbeMessage);
        Check(Wait([&] { return Query(control, 0) >= 3; }), "owned_popup_discovered_automatically");
        Query(one, static_cast<WPARAM>(FixtureProbe::ClosePopup), 0, FixtureProbeMessage);
        ShowWindow(two, SW_HIDE);
        Check(Wait([&] { return Query(control, 1) == 1; }), "hidden_window_releases_resources");
        Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "restored_window_reconnects_without_selection");
        PostMessageW(one, WM_CLOSE, 0, 0);
        Check(WaitForSingleObject(first.info.hProcess, 3000) == WAIT_OBJECT_0 && Wait([&] { return Query(control, 1) == 1; }), "closed_target_process_releases_capture");
        first.Close(); first.Start(directory / L"WindowShade.Fixture.exe", L"--automated --probe");
        one = Find(first.info.dwProcessId, L"WindowShadeFixture"); Place(one, 40, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "new_process_and_window_connect_without_configuration");
        Check(Query(control, 5) == 0, "multi_window_graphics_without_errors");
        PostMessageW(control, WM_COMMAND, 201, 0);
        Check(Wait([&] { return Query(control, 6) == 0 && Query(control, 1) == 0 && Query(control, 2) == 0; }), "basic_mode_removes_all_overlays_and_captures");
        CloseApp(app, control);
        app.Start(directory / L"WindowShade.exe", arguments + L" --report measurements/multi-restart.jsonl"); control = Find(app.info.dwProcessId, L"KakaoDarkControl");
        Check(Query(control, 6) == 0 && Query(control, 1) == 0, "restart_preserves_basic_mode");
        PostMessageW(control, WM_COMMAND, 201, 0);
        Check(Wait([&] { return Query(control, 2) == 2; }), "one_button_restores_automatic_dark_mode");
        bool cycles = true;
        for (int i = 0; i < 100 && cycles; ++i) {
            PostMessageW(control, WM_COMMAND, 201, 0);
            cycles = Wait([&] { return Query(control, 1) == 0 && Query(control, 6) == 0; });
            PostMessageW(control, WM_COMMAND, 201, 0);
            cycles = cycles && Wait([&] { return Query(control, 2) == 2; });
            Query(control, 5);
        }
        Check(cycles && Query(control, 5) == 0, "two_window_dark_basic_mode_100_cycles");
        Query(control, 5); CloseApp(app, control); return 0;
    } catch (const std::exception& error) { std::cerr << "Multi check failed: " << error.what() << '\n'; return 1; }
}
