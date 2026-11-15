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
#include "../src/resource.h"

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
    const bool inside = type == ERROR ? screenX >= rect.left && screenX < rect.right && screenY >= rect.top && screenY < rect.bottom :
        PtInRegion(region, screenX - rect.left, screenY - rect.top) != FALSE;
    DeleteObject(region); return inside;
}
bool OverlayVisibleAt(HWND overlay, int screenX, int screenY) {
    for (auto window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT)) {
        if (!IsWindowVisible(window) || IsIconic(window) || !RegionContains(window, screenX, screenY)) continue;
        if (window == overlay) return true;
        const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if ((style & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
            wchar_t name[128]{}; GetClassNameW(window, name, 128);
            if (wcscmp(name, L"KakaoDarkSurface") != 0) continue;
        }
        return false;
    }
    return false;
}
COLORREF DesktopColor(int x, int y) {
    const auto dc = GetDC(nullptr); const auto color = GetPixel(dc,x,y); ReleaseDC(nullptr,dc); return color;
}
bool DarkPixel(int x, int y) {
    const auto color = DesktopColor(x,y);
    return color != CLR_INVALID && GetRValue(color)<50 && GetGValue(color)<50 && GetBValue(color)<50;
}
struct SwitchPicture { int center{-1}, brightBorder{}; };
SwitchPicture ReadSwitch(HWND window) {
    RECT rect{};GetClientRect(window,&rect);const auto dc=GetDC(window),memory=CreateCompatibleDC(dc);
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),rect.right,-rect.bottom,1,32,BI_RGB};
    void* pixels{};const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!bitmap)throw std::runtime_error("Switch pixel buffer unavailable");
    const auto previous=SelectObject(memory,bitmap);
    if(!PrintWindow(window,memory,PW_CLIENTONLY|2))throw std::runtime_error("Switch rendering unavailable");
    GdiFlush();
    const auto pixel=[&](int x,int y){const auto value=static_cast<const DWORD*>(pixels)[y*rect.right+x];return RGB((value>>16)&255,(value>>8)&255,value&255);};
    const auto px=[&](int value){return MulDiv(value,GetDpiForWindow(window),96);};
    const int left=rect.right-px(47),right=rect.right-px(3),y=rect.bottom/2;
    const auto track=pixel(left+px(1),y);
    int first=-1,last=-1;SwitchPicture result;
    for(int x=left+px(2);x<right-px(2);++x){const auto color=pixel(x,y);
        const int difference=std::abs(int(GetRValue(color))-GetRValue(track))+std::abs(int(GetGValue(color))-GetGValue(track))+std::abs(int(GetBValue(color))-GetBValue(track));
        if(difference>45){if(first<0)first=x;last=x;}}
    if(first>=0)result.center=(first+last)/2;
    for(int x=px(2);x<rect.right/2;++x){const auto color=pixel(x,px(1));result.brightBorder+=GetRValue(color)>160&&GetGValue(color)>160&&GetBValue(color)>160;}
    SelectObject(memory,previous);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,dc);return result;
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
            uncovered = Wait([&] { return !IsWindowVisible(overlay) || !OverlayVisibleAt(overlay, x, y); });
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
        Check(Query(control, ICON_BIG, 0, WM_GETICON) > 0 && Query(control, ICON_SMALL, 0, WM_GETICON) > 0,
            "chosen_app_icon_in_window_and_taskbar");
        Check(Query(control, 12) == IDI_KAKAO_TRAY_DARK_ON || Query(control, 12) == IDI_KAKAO_TRAY_LIGHT_ON,
            "chosen_tray_icon_in_dark_mode");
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
        const auto foreignTimerSamples=[&] {
            std::ifstream input(motion ? baseline ? "measurements/motion-before-engine.jsonl" : "measurements/motion-after-engine.jsonl" : "measurements/multi-engine.jsonl");std::string row;int count{};
            while(std::getline(input,row))count+=row.find("\"timer_id\":"+std::to_string(0x4B44))!=std::string::npos;
            return count;
        };
        const auto samplesBefore=foreignTimerSamples();
        for(int index=0;index<20;++index)Query(control,0x4B44,0,WM_TIMER);
        Check(foreignTimerSamples()==samplesBefore,"unrelated_timer_does_not_trigger_diagnostic_sampling");
        Snapshot(control);
        const auto startupSwitch=GetDlgItem(control,202);
        Check((GetWindowLongPtrW(startupSwitch,GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX && Query(startupSwitch,0,0,BM_GETCHECK)==BST_CHECKED,
            "startup_switch_preserves_native_toggle_semantics");
        std::filesystem::copy_file(L"measurements/simple-dashboard.png",L"measurements/startup-switch-on.png",std::filesystem::copy_options::overwrite_existing);
        Query(startupSwitch,0,0,BM_CLICK);
        Check(Query(startupSwitch,0,0,BM_GETCHECK)==BST_UNCHECKED,"startup_switch_turns_off_without_manual_state_override");
        Snapshot(control);
        std::filesystem::copy_file(L"measurements/simple-dashboard.png",L"measurements/startup-switch-off.png",std::filesystem::copy_options::overwrite_existing);
        Query(startupSwitch,0,0,BM_CLICK);
        Check(Query(startupSwitch,0,0,BM_GETCHECK)==BST_CHECKED,"startup_switch_restores_enabled_state");
        Query(startupSwitch,0,0,BM_CLICK);
        ShowWindow(control,SW_SHOWNOACTIVATE);UpdateWindow(control);
        RedrawWindow(startupSwitch,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        SwitchPicture offPicture;
        Check(Wait([&]{offPicture=ReadSwitch(startupSwitch);return offPicture.center>=0;},1000),"startup_switch_ready_before_animation_measurement");
        const auto readReady=[&] {
            SwitchPicture picture;
            if(!Wait([&]{picture=ReadSwitch(startupSwitch);return picture.center>=0;},1000))throw std::runtime_error("Switch capture stayed blank");
            return picture;
        };
        BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
        // Windows 타이머 지연을 허용하면서 실제 중간 프레임과 이동 방향 검증
        const auto trajectory=[&] {
            std::vector<int> positions;
            const auto until=GetTickCount64()+300;
            do {const auto picture=ReadSwitch(startupSwitch);if(picture.center>=0)positions.push_back(picture.center);Sleep(8);}while(GetTickCount64()<until);
            return positions;
        };
        Query(startupSwitch,0,0,BM_CLICK);const auto forward=trajectory();const auto onPicture=readReady();
        const auto intermediate=[&](const std::vector<int>& positions) {
            return std::any_of(positions.begin(),positions.end(),[&](int value){return value>offPicture.center&&value<onPicture.center;});
        };
        std::cout<<"{\"probe\":\"startup_switch_knob_positions\",\"off\":"<<offPicture.center<<",\"on\":"<<onPicture.center<<",\"frames\":"<<forward.size()<<"}\n";
        if(animations)Check(onPicture.center>offPicture.center&&intermediate(forward)&&std::is_sorted(forward.begin(),forward.end()),
            "startup_switch_animates_through_intermediate_positions");
        else std::cout<<"{\"test\":\"startup_switch_animates_through_intermediate_positions\",\"result\":\"NOT_RUN\",\"reason\":\"windows_animation_disabled\"}\n";
        Check(onPicture.brightBorder==0,"startup_switch_has_no_white_row_focus_rectangle");
        Query(startupSwitch,0,0,BM_CLICK);const auto backward=trajectory();
        Check(readReady().center==offPicture.center&&(!animations||(intermediate(backward)&&std::is_sorted(backward.rbegin(),backward.rend()))),
            animations ? "startup_switch_animates_back_to_left" : "startup_switch_restores_off_without_animation");
        Query(startupSwitch,0,0,BM_CLICK);SwitchPicture turningPicture;
        const auto untilTurn=GetTickCount64()+200;
        ULONGLONG turnTime{};
        do {turnTime=GetTickCount64();turningPicture=ReadSwitch(startupSwitch);if(turningPicture.center>offPicture.center)break;Sleep(8);}while(GetTickCount64()<untilTurn);

        Query(startupSwitch,0,0,BM_CLICK);const auto reversedPicture=readReady();const auto reverseDelay=GetTickCount64()-turnTime;const auto reversed=trajectory();const auto finalPicture=readReady();
        std::cout<<"{\"probe\":\"startup_switch_reverse\",\"turn\":"<<turningPicture.center<<",\"reverse\":"<<reversedPicture.center<<",\"final\":"<<finalPicture.center<<"}\n";
        if(animations)Check(std::abs(reversedPicture.center-turningPicture.center)<=3*(onPicture.center-offPicture.center)*reverseDelay/160+MulDiv(3,GetDpiForWindow(startupSwitch),96) &&
            turningPicture.center<onPicture.center && std::is_sorted(reversed.rbegin(),reversed.rend()) && finalPicture.center==offPicture.center,"startup_switch_reverses_mid_animation_without_position_jump");
        else Check(!forward.empty()&&forward.front()==onPicture.center&&finalPicture.center==offPicture.center,"startup_switch_respects_windows_disabled_animation_setting");
        ShowWindow(control,SW_HIDE);Query(startupSwitch,0,0,BM_CLICK);
        Process first, second; first.Start(directory / L"WindowShade.Fixture.exe", L"--automated --probe"); second.Start(directory / L"WindowShade.Fixture.exe", L"--automated --alternate --probe");
        auto one = Find(first.info.dwProcessId, L"WindowShadeFixture"), two = Find(second.info.dwProcessId, L"WindowShadeFixtureOther");
        Place(one, 40, 40); Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "two_window_kinds_automatically_dark_without_profiles");
        Check(Query(control, 7) == 1 && Query(control, 8) == 1, "shared_device_and_zero_copy_textures");
        if (!baseline) Check(Wait([&] { return Query(control, 11) == 2; }), "allowed_capture_sessions_disable_border");
        const auto overlay = reinterpret_cast<HWND>(Query(control, 4, reinterpret_cast<LPARAM>(one)));
        Check(GetWindow(overlay, GW_OWNER) == one, "dark_surface_uses_native_owner_stacking");
        const auto viewer=reinterpret_cast<HWND>(Query(one,static_cast<WPARAM>(FixtureProbe::OpenAttachmentViewer),0,FixtureProbeMessage));
        Check(viewer!=nullptr,"synthetic_attachment_viewer_opens");
        Sleep(700);
        Check(Query(control,4,reinterpret_cast<LPARAM>(viewer))==0 && Query(control,1)==2,"attachment_viewer_has_no_capture_or_dark_overlay");
        Check(Wait([&]{return DesktopColor(1720,240)==RGB(255,255,255);}),"white_attachment_image_stays_original_white");
        Query(one,static_cast<WPARAM>(FixtureProbe::RenameAttachmentViewer),1,FixtureProbeMessage);
        Check(Wait([&]{return Query(control,2)==3;}),"ordinary_popup_with_same_class_still_gets_dark_mode");
        Query(one,static_cast<WPARAM>(FixtureProbe::RenameAttachmentViewer),0,FixtureProbeMessage);
        Check(Wait([&]{return Query(control,4,reinterpret_cast<LPARAM>(viewer))==0 && Query(control,1)==2;}),"existing_overlay_released_when_window_becomes_attachment_viewer");
        Query(one,static_cast<WPARAM>(FixtureProbe::RenameAttachmentViewer),2,FixtureProbeMessage);
        Check(Wait([&]{return Query(control,2)==3;}),"date_named_window_with_controls_remains_dark");
        Query(one,static_cast<WPARAM>(FixtureProbe::RenameAttachmentViewer),3,FixtureProbeMessage);
        Check(Wait([&]{return Query(control,1)==2;}),"attachment_viewer_without_controls_returns_to_original");
        Query(one,static_cast<WPARAM>(FixtureProbe::CloseAttachmentViewer),0,FixtureProbeMessage);
        Check(Query(control,2)==2,"chat_windows_stay_dark_after_attachment_viewer_closes");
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
                RECT beforeMove{};GetWindowRect(one,&beforeMove);
                const auto backdrop=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Synthetic ghost check",WS_POPUP|SS_WHITERECT,0,0,720,820,nullptr,nullptr,nullptr,nullptr);
                Place(backdrop,0,0,720,820);Place(one,1480,800);
                Check(Wait([&]{return DesktopColor(beforeMove.left+15,beforeMove.top+15)==RGB(255,255,255);}),"ghost_check_backdrop_is_white_before_move");
                Place(one,beforeMove.left,beforeMove.top);
                Check(Wait([&]{return DarkPixel(beforeMove.left+15,beforeMove.top+15);}),"ghost_check_source_is_dark_before_move");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveStart), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 1; }), "interactive_move_begin_received");
                HWND moving{};
                Check(Wait([&]{moving=reinterpret_cast<HWND>(Query(control,4,reinterpret_cast<LPARAM>(one)));return moving&&(GetWindowLongPtrW(moving,GWL_STYLE)&WS_CHILD)&&GetParent(moving)==one&&IsWindowVisible(moving);}),"interactive_move_uses_native_child_surface");
                Place(one, 1480, 800);
                POINT origin{};ClientToScreen(one,&origin);RECT attached{};GetWindowRect(moving,&attached);
                Check(attached.left==origin.x&&attached.top==origin.y,"interactive_move_child_follows_source_without_event_delay");
                Check(Wait([&]{return DesktopColor(beforeMove.left+15,beforeMove.top+15)==RGB(255,255,255);}),"moving_surface_leaves_no_dark_ghost_at_previous_position");
                Check(Wait([&]{return DarkPixel(origin.x+15,origin.y+15);}),"moving_child_keeps_dark_pixels_at_current_position");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveEnd), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 0 && IsWindowVisible(overlay); }), "interactive_move_end_resumes_overlay");
                DestroyWindow(backdrop);
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveStart), 0, FixtureProbeMessage);
                Check(Wait([&] { return Query(control, 10, reinterpret_cast<LPARAM>(one)) == 1; }), "interactive_resize_begin_received");
                const auto oldWidth=Query(control,17,reinterpret_cast<LPARAM>(one));
                const auto oldHeight=Query(control,18,reinterpret_cast<LPARAM>(one));
                Place(one, 88, 80, 660, 740);
                Check(Wait([&] { RECT r{};GetWindowRect(overlay,&r);return IsWindowVisible(overlay) && r.right-r.left==660 && r.bottom-r.top==740; }), "interactive_resize_keeps_dark_surface_fitted_and_visible");
                Check(Query(control,17,reinterpret_cast<LPARAM>(one))==oldWidth && Query(control,18,reinterpret_cast<LPARAM>(one))==oldHeight && Query(control,1)==2,
                    "interactive_resize_reuses_existing_output_buffers");
                Query(one, static_cast<WPARAM>(FixtureProbe::MoveEnd), 0, FixtureProbeMessage);
                Check(Wait([&] { return IsWindowVisible(overlay) && Query(control, 10, reinterpret_cast<LPARAM>(one)) == 0; }), "interactive_resize_end_rebuilds_and_resumes");
                Check(Wait([&] { return Query(control,17,reinterpret_cast<LPARAM>(one))==660 && Query(control,18,reinterpret_cast<LPARAM>(one))==740 && Query(control,19,reinterpret_cast<LPARAM>(one))==1; }),
                    "resize_end_presents_new_size_without_scaling");
                std::vector<double> stacking;
                for (int step=0; step<20; ++step) {
                    const auto begin=std::chrono::steady_clock::now();
                    SetWindowPos(one,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                    Query(one, static_cast<WPARAM>(FixtureProbe::MoveStart), 0, FixtureProbeMessage);
                    const auto covered=[&] {
                        const auto active=reinterpret_cast<HWND>(Query(control,4,reinterpret_cast<LPARAM>(one)));
                        return active&&(GetWindowLongPtrW(active,GWL_STYLE)&WS_CHILD)&&GetParent(active)==one&&IsWindowVisible(active);
                    };
                    const auto until=GetTickCount64()+1000;
                    while(!covered() && GetTickCount64()<until) {
                        LARGE_INTEGER due{};due.QuadPart=-10000;
                        if(!SetWaitableTimer(timer.get(),&due,0,nullptr,nullptr,FALSE))throw std::runtime_error("Stack timer failed");
                        WaitForSingleObject(timer.get(),20);
                    }
                    if(!covered())throw std::runtime_error("Source stayed above dark surface");
                    stacking.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count());
                    Query(one, static_cast<WPARAM>(FixtureProbe::MoveEnd), 0, FixtureProbeMessage);
                    if(!Wait([&]{return Query(control,10,reinterpret_cast<LPARAM>(one))==0;}))throw std::runtime_error("Move cleanup did not finish");
                }
                std::sort(stacking.begin(),stacking.end());
                std::cout<<"{\"probe\":\"restacking_latency\",\"steps\":20,\"max_ms\":"<<stacking[19]<<"}\n"<<std::flush;
                Check(stacking[19]<=1000./60,"raised_window_keeps_dark_surface_above_within_one_frame");
                Place(one,40,40); Place(two,300,140,200,200);
                Check(Wait([&]{return !OverlayVisibleAt(overlay,350,200) && OverlayVisibleAt(overlay,550,200);}),"moving_occluder_initial_region");
                std::vector<double> restored;
                for(int step=0;step<40;++step) {
                    const bool right=step%2==0;
                    const auto begin=std::chrono::steady_clock::now();Place(two,right?400:300,140,200,200);
                    const auto until=GetTickCount64()+1000;
                    while(!OverlayVisibleAt(overlay,right?350:550,200) && GetTickCount64()<until) {
                        LARGE_INTEGER due{};due.QuadPart=-10000;
                        if(!SetWaitableTimer(timer.get(),&due,0,nullptr,nullptr,FALSE))throw std::runtime_error("Occlusion timer failed");
                        WaitForSingleObject(timer.get(),20);
                    }
                    const bool dark=OverlayVisibleAt(overlay,right?350:550,200);
                    if(!dark) throw std::runtime_error("Moving occluder left a light hole");
                    restored.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count());
                }
                std::sort(restored.begin(),restored.end());
                std::cout<<"{\"probe\":\"exposed_region_latency\",\"steps\":40,\"median_ms\":"<<restored[20]<<",\"p95_ms\":"<<restored[38]<<"}\n"<<std::flush;
                Check(restored[38]<=1000./60,"moving_occluder_restores_dark_underlay_within_one_frame");
            }
            CloseApp(app, control); Check(fast, "movement_p95_within_one_60hz_frame"); return 0;
        }
        Check((GetWindowLongPtrW(overlay, GWL_EXSTYLE) & (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) == (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT), "overlays_do_not_activate_or_receive_input");
        const auto date=reinterpret_cast<HWND>(Query(one,static_cast<WPARAM>(FixtureProbe::OpenScrollDate),0,FixtureProbeMessage));
        Check(date && IsWindowVisible(date),"native_dark_scroll_date_visible");
        Sleep(700);
        Check(Query(control,4,reinterpret_cast<LPARAM>(date))==0 && IsWindowVisible(date),"native_dark_scroll_date_is_not_reconverted");
        RECT dateBox{};GetWindowRect(date,&dateBox);
        Check(Wait([&]{return DarkPixel(dateBox.left+2,dateBox.top+2);}),"native_scroll_date_does_not_cut_a_light_hole_in_dark_parent");
        Query(one,static_cast<WPARAM>(FixtureProbe::CloseScrollDate),0,FixtureProbeMessage);
        const auto before = Query(control, 3); Sleep(3000);
        Check(Query(control, 3) > before && Query(control, 5) == 0, "multiple_capture_frames_progress_without_error");
        Place(two, 300, 140);
        Check(Wait([&] { return !OverlayVisibleAt(overlay, 350, 200) && OverlayVisibleAt(overlay, 80, 80); }), "overlapping_window_is_excluded_from_lower_overlay");
        Place(two, 40, 40);
        Check(Wait([&] { return Query(control, 1) == 1 && Query(control, 2) == 1; }), "fully_occluded_window_releases_capture");
        if(!baseline){
            Query(one,static_cast<WPARAM>(FixtureProbe::MoveStart),0,FixtureProbeMessage);Place(one,40,40);
            Check(Wait([&]{const auto active=reinterpret_cast<HWND>(Query(control,4,reinterpret_cast<LPARAM>(one)));return active&&(GetWindowLongPtrW(active,GWL_STYLE)&WS_CHILD)&&IsWindowVisible(active);}),"occluded_window_recaptures_and_attaches_during_move");
            Query(one,static_cast<WPARAM>(FixtureProbe::MoveEnd),0,FixtureProbeMessage);
            Check(Wait([&]{return Query(control,10,reinterpret_cast<LPARAM>(one))==0;}),"occluded_move_finishes_capture_restart");
        }
        Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "uncovered_window_automatically_recovers");
        const auto popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Synthetic external popup", WS_POPUP | WS_BORDER, 160, 180, 200, 120, one, nullptr, nullptr, nullptr);
        Place(popup, 160, 180, 200, 120);
        UpdateWindow(popup);
        Check(Wait([&] {
            for (auto window = GetTopWindow(nullptr); window && window != one; window = GetWindow(window, GW_HWNDNEXT)) if (window == popup) return true;
            return false;
        }), "external_popup_is_above_target_before_occlusion_check");
        const bool excluded = Wait([&] { return !OverlayVisibleAt(overlay, 200, 220); });
        if (!excluded) {
            bool above{};
            for (auto window = GetTopWindow(nullptr); window && window != one; window = GetWindow(window, GW_HWNDNEXT)) if (window == popup) above = true;
            std::cout << "{\"probe\":\"external_popup\",\"created\":" << (popup != nullptr) << ",\"visible\":" << IsWindowVisible(popup)
                << ",\"above_source\":" << above << ",\"overlay_still_current\":" << (Query(control, 4, reinterpret_cast<LPARAM>(one)) == reinterpret_cast<LRESULT>(overlay)) << "}\n";
        }
        Check(excluded, "external_popup_not_covered");
        POINT popupSample{20,60}; ClientToScreen(popup,&popupSample);
        const auto popupDc=GetDC(popup);const auto popupColor=GetPixel(popupDc,20,60);ReleaseDC(popup,popupDc);
        Check(popupColor!=CLR_INVALID && Wait([&]{return DesktopColor(popupSample.x,popupSample.y)==popupColor;}),
            "external_popup_keeps_original_composited_pixel_color");
        SetWindowRgn(popup,CreateRoundRectRgn(0,0,200,120,64,64),TRUE);
        Check(Wait([&]{return OverlayVisibleAt(overlay,162,182);}),"rounded_popup_transparent_corner_keeps_dark_underlay");
        Check(!OverlayVisibleAt(overlay,200,220),"rounded_popup_visible_center_remains_excluded");
        DestroyWindow(popup);
        Check(Wait([&] { return OverlayVisibleAt(overlay, 200, 220); }), "popup_close_restores_dark_region");
        Check(Wait([&]{return DarkPixel(650,650);}),"uncovered_parent_keeps_dark_composited_pixels");
        Query(one, static_cast<WPARAM>(FixtureProbe::OpenPopup), 0, FixtureProbeMessage);
        Check(Wait([&] { return Query(control, 0) >= 3; }), "owned_popup_discovered_automatically");
        Query(one, static_cast<WPARAM>(FixtureProbe::ClosePopup), 0, FixtureProbeMessage);
        ShowWindow(two, SW_HIDE);
        Check(Wait([&] { return Query(control, 1) == 1; }), "hidden_window_releases_resources");
        Place(two, 780, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "restored_window_reconnects_without_selection");
        Query(one,static_cast<WPARAM>(FixtureProbe::MoveStart),0,FixtureProbeMessage);
        Check(Wait([&]{const auto active=reinterpret_cast<HWND>(Query(control,4,reinterpret_cast<LPARAM>(one)));return active&&(GetWindowLongPtrW(active,GWL_STYLE)&WS_CHILD)&&IsWindowVisible(active);}),"moving_window_can_close_with_attached_surface");
        PostMessageW(one, WM_CLOSE, 0, 0);
        Check(WaitForSingleObject(first.info.hProcess, 3000) == WAIT_OBJECT_0 && Wait([&] { return Query(control, 1) == 1; }), "closed_target_process_releases_capture");
        first.Close(); first.Start(directory / L"WindowShade.Fixture.exe", L"--automated --probe");
        one = Find(first.info.dwProcessId, L"WindowShadeFixture"); Place(one, 40, 40);
        Check(Wait([&] { return Query(control, 2) == 2; }), "new_process_and_window_connect_without_configuration");
        Check(Query(control, 5) == 0, "multi_window_graphics_without_errors");
        Query(control,201,0,WM_COMMAND);
        Check(Wait([&] { return Query(control, 6) == 0 && Query(control, 1) == 0 && Query(control, 2) == 0; }), "basic_mode_removes_all_overlays_and_captures");
        {
            std::ifstream input("measurements/multi-engine.jsonl");
            const std::string diagnostics((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
            Check(diagnostics.find("capture_close_error")==std::string::npos,"synchronous_mode_command_closes_capture_outside_input_sync");
        }
        CloseApp(app, control);
        app.Start(directory / L"WindowShade.exe", arguments + L" --report measurements/multi-restart.jsonl"); control = Find(app.info.dwProcessId, L"KakaoDarkControl");
        Check(Query(control, 6) == 0 && Query(control, 1) == 0, "restart_preserves_basic_mode");
        Check(Query(control, 12) == IDI_KAKAO_TRAY_DARK_OFF || Query(control, 12) == IDI_KAKAO_TRAY_LIGHT_OFF,
            "basic_mode_uses_gray_tray_icon_after_restart");
        PostMessageW(control, WM_COMMAND, 201, 0);
        Check(Wait([&] { return Query(control, 2) == 2; }), "one_button_restores_automatic_dark_mode");
        const auto initialUserObjects = Query(control, 14);
        bool cycles = true;
        for (int i = 0; i < 100 && cycles; ++i) {
            PostMessageW(control, WM_COMMAND, 201, 0);
            cycles = Wait([&] { return Query(control, 1) == 0 && Query(control, 6) == 0; }) &&
                (Query(control, 12) == IDI_KAKAO_TRAY_DARK_OFF || Query(control, 12) == IDI_KAKAO_TRAY_LIGHT_OFF);
            PostMessageW(control, WM_COMMAND, 201, 0);
            cycles = cycles && Wait([&] { return Query(control, 2) == 2; }) &&
                (Query(control, 12) == IDI_KAKAO_TRAY_DARK_ON || Query(control, 12) == IDI_KAKAO_TRAY_LIGHT_ON);
            Query(control, 5);
        }
        Check(cycles && Query(control, 5) == 0, "two_window_dark_basic_mode_100_cycles");
        const auto finalUserObjects = Query(control, 14);
        std::cout << "{\"probe\":\"icon_user_objects\",\"before\":" << initialUserObjects << ",\"after\":" << finalUserObjects << "}\n";
        Check(initialUserObjects > 0 && finalUserObjects <= initialUserObjects, "tray_icon_100_cycles_without_user_handle_growth");
        Query(control, 5); CloseApp(app, control); return 0;
    } catch (const std::exception& error) { std::cerr << "Multi check failed: " << error.what() << '\n'; return 1; }
}
