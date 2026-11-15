#pragma once
#include "window_roles.h"

constexpr UINT AutomaticProbe = WM_APP + 40, TrayEvent = WM_APP + 41, ShowSettings = WM_APP + 42;

struct AutomaticPreferences {
    bool dark{true}, startup{true};
};
AutomaticPreferences ReadAutomaticPreferences(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return {};
    if (std::filesystem::file_size(path) > 128) throw std::runtime_error("Automatic settings too large");
    std::ifstream input(path); std::string tag; int version{}, dark{}, startup{};
    if (!(input >> tag >> version) || tag != "KakaoDark" || version != 1 ||
        !(input >> tag >> dark) || tag != "dark" || !(input >> tag >> startup) || tag != "startup" ||
        (dark != 0 && dark != 1) || (startup != 0 && startup != 1)) throw std::runtime_error("Invalid automatic settings");
    input >> std::ws;
    if (!input.eof()) throw std::runtime_error("Invalid automatic settings tail");
    return {dark != 0, startup != 0};
}
void WriteAutomaticPreferences(const std::filesystem::path& path, AutomaticPreferences preferences) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    auto temporary = path; temporary += L".tmp";
    { std::ofstream output(temporary); output << "KakaoDark 1\ndark " << preferences.dark << "\nstartup " << preferences.startup << '\n';
      output.flush(); if (!output) throw std::runtime_error("Cannot save automatic settings"); }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) winrt::throw_last_error();
}
std::wstring AutomaticExecutable() {
    std::wstring path(32768, L'\0'); const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size == path.size()) winrt::throw_last_error();
    path.resize(size); return path;
}
void SetAutomaticStartup(bool enabled) {
    HKEY key{};
    const auto result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (result != ERROR_SUCCESS) winrt::throw_hresult(HRESULT_FROM_WIN32(result));
    const auto command = L"\"" + AutomaticExecutable() + L"\" --background";
    const auto written = enabled ? RegSetValueExW(key, L"KakaoDark", 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) : RegDeleteValueW(key, L"KakaoDark");
    RegCloseKey(key);
    if (written != ERROR_SUCCESS && !(written == ERROR_FILE_NOT_FOUND && !enabled)) winrt::throw_hresult(HRESULT_FROM_WIN32(written));
}

struct AutomaticApp {
    struct Target {
        HWND source{}, surface{}, movingSurface{};
        DWORD pid{};
        UniqueHandle process;
        std::unique_ptr<Graphics> graphics;
        com_ptr<IDCompositionTarget> movingTarget;
        com_ptr<IDCompositionVisual> movingVisual;
        RECT bounds{}, windowBounds{};
        NormalizedRect inputRect;
        NormalizedRect contentRect;
        bool seen{}, ready{}, shown{}, failed{}, moving{}, movingBlocked{}, movingAttached{};
        void ClearMovingSurface() noexcept {
            const auto child=movingSurface;movingSurface=nullptr;movingAttached=false;
            const bool bound=movingTarget!=nullptr;
            const auto record=[this](HRESULT result) {
                if(FAILED(result)&&graphics&&graphics->closeReport)
                    *graphics->closeReport<<"{\"event\":\"moving_surface_close_error\",\"hresult\":"<<static_cast<unsigned long>(result)<<"}\n";
            };
            if(movingTarget)record(movingTarget->SetRoot(nullptr));
            if(movingVisual)record(movingVisual->SetContent(nullptr));
            if(graphics&&graphics->target)record(graphics->target->SetRoot(graphics->visual.get()));
            movingVisual=nullptr;movingTarget=nullptr;
            if(child)DestroyWindow(child);
            if(bound&&graphics)record(graphics->composition->Commit());
        }
        ~Target() { Release(); if (surface) DestroyWindow(surface); }
        void Release() {
            ready = shown = moving = false;
            if (surface) ShowWindow(surface, SW_HIDE);
            ClearMovingSurface();movingBlocked=false;
            graphics.reset();
        }
        void Hide() { if (surface) ShowWindow(surface, SW_HIDE); shown = false; }
    };
    Options options;
    AutomaticPreferences preferences;
    Dashboard dashboard;
    HWND control{}, status{}, toggle{}, startup{};
    HINSTANCE instance{};
    std::vector<std::unique_ptr<Target>> targets;
    size_t nativeDates{};
    std::vector<HWND> nativeDateWindows;
    std::ofstream report;
    HWINEVENTHOOK hook{};
    NOTIFYICONDATAW tray{sizeof(tray)};
    ResourceIcon applicationIcon, smallApplicationIcon, trayIcon;
    int trayResource{}, traySize{};
    UINT taskbarRestart{};
    bool locked{}, settingsError{}, startupError{};
    ULONGLONG started{GetTickCount64()}, nextScan{}, nextPolicy{}, frames{}, errors{};
    UniqueHandle singleton;

    bool Test() const { return options.multiProbe || options.liveCheck; }
    explicit AutomaticApp(Options value) : options(std::move(value)) {
        if (!Test()) {
            options.settingsPath = std::filesystem::path(AutomaticExecutable()).parent_path() / L"automatic.txt";
            options.report = options.settingsPath.parent_path() / L"diagnostics.jsonl";
        }
        try { preferences = ReadAutomaticPreferences(options.settingsPath); }
        catch (const std::runtime_error&) { preferences = {false, false}; settingsError = true; }
    }
    ~AutomaticApp() {
        if (hook) UnhookWinEvent(hook);
        targets.clear();
        if (control) {
            Shell_NotifyIconW(NIM_DELETE, &tray); UnregisterHotKey(control, 1);
            WTSUnRegisterSessionNotification(control); DestroyWindow(control);
        }
    }
    void ReleaseAll() { for (auto& target : targets) target->Release(); }
    void UpdateStatus() {
        const auto count = std::count_if(targets.begin(), targets.end(), [](const auto& target) { return target->shown; });
        const bool unsupported = std::any_of(targets.begin(), targets.end(), [](const auto& target) { return target->failed; });
        std::wstring text = settingsError ? L"설정을 읽지 못했습니다. 다크모드를 다시 켜 주세요." :
            !preferences.dark ? L"기본 화면입니다. 언제든 다시 켤 수 있습니다." :
            unsupported ? L"일부 창은 다크모드를 적용하지 못해 기본 화면입니다." :
            count ? L"카카오톡에 다크모드를 적용하고 있습니다." : L"카카오톡 창을 열면 자동으로 적용됩니다.";
        if (startupError) text = L"시작 시 실행을 등록하지 못했습니다. 다시 선택해 주세요.";
        wchar_t current[200]{}; GetWindowTextW(status, current, 200);
        if (text != current) SetWindowTextW(status, text.c_str());
        SetWindowTextW(toggle, preferences.dark ? L"기본 화면으로" : L"다크모드 켜기");
    }
    void EnableDark(bool enabled) {
        ReleaseAll(); preferences.dark = enabled; nextScan = nextPolicy = 0;
        if (enabled) for (auto& target : targets) target->failed = false;
        WriteAutomaticPreferences(options.settingsPath, preferences); settingsError = false;
        UpdateTray();
        UpdateStatus(); Sample();
    }
    bool AllowedProcess(DWORD pid, HANDLE process) const {
        wchar_t path[32768]{}; DWORD size = 32768;
        if (!QueryFullProcessImageNameW(process, 0, path, &size)) return false;
        const auto file = std::filesystem::path(path);
        if (!options.multiProbe) return _wcsicmp(file.filename().c_str(), L"KakaoTalk.exe") == 0;
        const auto expected = std::filesystem::path(AutomaticExecutable()).parent_path() / L"WindowShade.Fixture.exe";
        return pid != GetCurrentProcessId() && file == expected;
    }
    bool OwnOverlay(HWND window) const {
        return std::any_of(targets.begin(), targets.end(), [window](const auto& target) { return target->surface == window; });
    }
    static bool Visible(HWND window) {
        if (!IsWindowVisible(window) || IsIconic(window)) return false;
        DWORD cloaked{};
        return FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || !cloaked;
    }
    void Discover() {
        nativeDates=0;
        nativeDateWindows.clear();
        for (auto& target : targets) target->seen = false;
        EnumWindows([](HWND window, LPARAM value) -> BOOL {
            auto& app = *reinterpret_cast<AutomaticApp*>(value);
            if (!Visible(window)) return TRUE;
            DWORD pid{}; GetWindowThreadProcessId(window, &pid);
            if(IsScrollDateIndicator(window,pid)){++app.nativeDates;app.nativeDateWindows.push_back(window);return TRUE;}
            if(IsAttachmentViewer(window))return TRUE;
            auto found = std::find_if(app.targets.begin(), app.targets.end(), [window, pid](const auto& target) {
                return target->source == window && target->pid == pid && WaitForSingleObject(target->process.value, 0) == WAIT_TIMEOUT;
            });
            if (found != app.targets.end()) { (*found)->seen = true; return TRUE; }
            UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)};
            if (!process.value || !app.AllowedProcess(pid, process.value)) return TRUE;
            RECT bounds{};
            if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) return TRUE;
            auto target = std::make_unique<Target>(); target->source = window; target->pid = pid;
            target->process.value = process.value; process.value = nullptr; target->seen = true;
            app.targets.push_back(std::move(target)); return TRUE;
        }, reinterpret_cast<LPARAM>(this));
        for (;;) {
            const auto stale=std::find_if(targets.begin(),targets.end(),[](const auto& target){return !target->seen;});
            if(stale==targets.end())break;
            // 이동 중인 unique_ptr의 빈 항목이 콜백에 노출되지 않도록 목록 정리 후 창 해제
            auto retired=std::move(*stale);targets.erase(stale);retired.reset();
        }
    }
    HRGN VisibleRegion(const Target& target, const RECT& bounds) const {
        const auto region = CreateRectRgn(0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top);
        for (auto other = GetTopWindow(nullptr); other && other != target.source; other = GetWindow(other, GW_HWNDNEXT)) {
            if (OwnOverlay(other) || std::find(nativeDateWindows.begin(),nativeDateWindows.end(),other)!=nativeDateWindows.end() || !Visible(other)) continue;
            // 입력 통과형 합성 창의 투명 부분은 사각 구멍으로 만들지 않고 실제 창 순서로 합성
            const auto style = GetWindowLongPtrW(other, GWL_EXSTYLE);
            if ((style & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) continue;
            RECT box{}, intersection{};
            if (!GetWindowRect(other, &box)) continue;
            if (!IntersectRect(&intersection, &bounds, &box)) continue;
            const auto excluded = CreateRectRgn(0, 0, 0, 0);
            if (GetWindowRgn(other, excluded) != ERROR) {
                // 둥근 창의 투명 모서리까지 하위 다크 화면에서 제거하지 않도록 실제 영역 사용
                OffsetRgn(excluded, box.left - bounds.left, box.top - bounds.top);
            } else {
                RECT frame{};
                if (SUCCEEDED(DwmGetWindowAttribute(other, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) box = frame;
                SetRectRgn(excluded, box.left - bounds.left, box.top - bounds.top, box.right - bounds.left, box.bottom - bounds.top);
            }
            CombineRgn(region, region, excluded, RGN_DIFF); DeleteObject(excluded);
        }
        return region;
    }
    void PositionSurface(Target& target, const RECT& bounds) {
        if(target.movingAttached)return;
        const bool topmost = (GetWindowLongPtrW(target.source, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (topmost != ((GetWindowLongPtrW(target.surface, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0))
            SetWindowPos(target.surface, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        RECT current{}; GetWindowRect(target.surface, &current);
        if (GetWindow(target.source, GW_HWNDPREV) == target.surface && EqualRect(&current, &bounds) && IsWindowVisible(target.surface)) return;
        HWND above = GetWindow(target.source, GW_HWNDPREV);
        while (above && OwnOverlay(above)) above = GetWindow(above, GW_HWNDPREV);
        SetWindowPos(target.surface, above ? above : topmost ? HWND_TOPMOST : HWND_TOP, bounds.left, bounds.top,
            bounds.right - bounds.left, bounds.bottom - bounds.top, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    }
    bool AlignPosition(Target& target) {
        if (!target.shown || !target.surface) return false;
        RECT window{};
        if (!GetWindowRect(target.source, &window)) { target.Hide(); return true; }
        if (EqualRect(&window, &target.windowBounds)) return false;
        RECT bounds = target.bounds;
        OffsetRect(&bounds, window.left-target.windowBounds.left, window.top-target.windowBounds.top);
        bounds.right += (window.right-window.left)-(target.windowBounds.right-target.windowBounds.left);
        bounds.bottom += (window.bottom-window.top)-(target.windowBounds.bottom-target.windowBounds.top);
        if (bounds.right-bounds.left != target.bounds.right-target.bounds.left || bounds.bottom-bounds.top != target.bounds.bottom-target.bounds.top) {
            target.graphics->StretchOutput(bounds.right-bounds.left,bounds.bottom-bounds.top);
            SetWindowPos(target.surface,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOZORDER|SWP_NOACTIVATE);
            // 크기 조절은 기존 최상위 출력의 확대·축소 방식으로 복귀
            if(target.movingAttached){target.ClearMovingSurface();target.movingBlocked=true;}
            if(target.shown)ShowWindow(target.surface,SW_SHOWNOACTIVATE);
            nextPolicy = 0;
        } else if(!target.movingAttached) {
            // 가림 영역 계산과 다른 창 조회 전에 이동한 화면의 위치부터 반영
            SetWindowPos(target.surface, nullptr, bounds.left, bounds.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        target.bounds = bounds; target.windowBounds = window;
        return true;
    }
    void PrepareMovingSurface(Target& target) {
        if(target.movingBlocked||target.movingSurface||!target.ready||!target.graphics)return;
        RECT client{};
        if(!GetClientRect(target.source,&client)||client.right<=0||client.bottom<=0)return;
        const auto parentDpi=GetWindowDpiAwarenessContext(target.source);
        if(!parentDpi)return;
        try {
            // 숨겨진 자식 화면을 미리 연결하여 드래그 시작 시 생성·합성 대기 제거
            const auto previous=SetThreadDpiAwarenessContext(parentDpi);
            if(!previous)winrt::throw_last_error();
            GetClientRect(target.source,&client);
            target.movingSurface=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_NOPARENTNOTIFY,
                L"KakaoDarkSurface",L"KAKAO DARK moving surface",WS_CHILD,0,0,client.right,client.bottom,target.source,nullptr,instance,&target);
            const auto error=GetLastError();SetThreadDpiAwarenessContext(previous);
            if(!target.movingSurface)winrt::throw_hresult(HRESULT_FROM_WIN32(error));
            if(!SetLayeredWindowAttributes(target.movingSurface,0,255,LWA_ALPHA))winrt::throw_last_error();
            auto& graphics=*target.graphics;
            check_hresult(graphics.composition->CreateTargetForHwnd(target.movingSurface,TRUE,target.movingTarget.put()));
            check_hresult(graphics.composition->CreateVisual(target.movingVisual.put()));
            check_hresult(target.movingVisual->SetContent(graphics.swap.get()));
            check_hresult(target.movingTarget->SetRoot(nullptr));
            check_hresult(graphics.composition->Commit());
            check_hresult(graphics.composition->WaitForCommitCompletion());
        }catch(const winrt::hresult_error& error){
            target.ClearMovingSurface();target.movingBlocked=true;
            report<<"{\"event\":\"moving_surface_fallback\",\"hresult\":"<<static_cast<unsigned long>(error.code())<<"}\n";
        }
    }
    void BeginMovingSurface(Target& target) {
        if(!target.moving||target.movingBlocked||target.movingAttached||!target.ready||!target.graphics||target.graphics->capturePaused)return;
        PrepareMovingSurface(target);
        if(!target.movingSurface)return;
        // 자기 화면이 보이기 전에 입력 캡처를 닫고 기존 출력만 공유
        target.graphics->PauseCapture();
        if(!Visible(target.source)||!target.surface||!IsWindow(target.movingSurface)){target.Release();return;}
        const auto previous=SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(target.source));
        RECT client{};GetClientRect(target.source,&client);
        SetWindowPos(target.movingSurface,nullptr,0,0,client.right,client.bottom,SWP_NOZORDER|SWP_NOACTIVATE);
        if(previous)SetThreadDpiAwarenessContext(previous);
        auto& graphics=*target.graphics;
        // 부모의 시스템 배율 변환과 이미 물리 픽셀인 캡처 영상의 중복 확대 상쇄
        const float dpiScale=float(GetDpiForWindow(target.movingSurface))/GetDpiForWindow(target.surface);
        const D2D_MATRIX_3X2_F scale{dpiScale*graphics.displayWidth/graphics.width,0,0,dpiScale*graphics.displayHeight/graphics.height,0,0};
        check_hresult(target.movingVisual->SetTransform(scale));
        target.movingAttached=true;
        ShowWindow(target.movingSurface,SW_SHOWNOACTIVATE);
        // 같은 합성 명령에서 출력 위치를 교체하여 전환 프레임의 겹침·공백 방지
        check_hresult(graphics.target->SetRoot(nullptr));
        check_hresult(target.movingTarget->SetRoot(target.movingVisual.get()));
        check_hresult(graphics.composition->Commit());
    }
    void EndMovingSurface(Target& target) {
        if(target.moving||!target.graphics||!target.graphics->capturePaused)return;
        if(!Visible(target.source)){target.Release();return;}
        AlignPosition(target);
        // 원래 출력으로 덮은 뒤 자식을 숨기고 새 원본 프레임 풀 생성
        target.movingAttached=false;
        PositionSurface(target,target.bounds);
        check_hresult(target.graphics->target->SetRoot(target.graphics->visual.get()));
        if(target.movingTarget)check_hresult(target.movingTarget->SetRoot(nullptr));
        check_hresult(target.graphics->composition->Commit());
        DwmFlush();
        if(target.movingSurface)ShowWindow(target.movingSurface,SW_HIDE);
        if(!Visible(target.source)){target.Release();return;}
        target.graphics->ResumeCapture(GetDpiForWindow(target.source));
        target.movingBlocked=false;nextPolicy=0;
    }
    void AlignPositions(bool visibilityChanged = false, HWND changed = nullptr) {
        Target* priority{};
        for (auto& target : targets) if (target->source == changed) { priority = target.get(); break; }
        if (priority && AlignPosition(*priority)) visibilityChanged = true;
        for (auto& target : targets) {
            if (!target->shown || !target->surface) continue;
            if (GetWindow(target->source, GW_HWNDPREV) != target->surface) visibilityChanged = true;
            if (target.get() != priority && AlignPosition(*target)) visibilityChanged = true;
        }
        if (visibilityChanged) for (auto& target : targets) {
            if (!target->shown || !target->surface) continue;
            // 표시 영역을 직접 잘라 두지 않고 실제 창 순서에 따른 Windows 합성 사용
            PositionSurface(*target, target->bounds);
        }
    }
    void Policy(Target& target) {
        if (!Visible(target.source) || WaitForSingleObject(target.process.value, 0) != WAIT_TIMEOUT) { target.Release(); return; }
        RECT bounds{};
        if (FAILED(DwmGetWindowAttribute(target.source, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))) { target.Release(); return; }
        GUITHREADINFO gui{sizeof(gui)};
        const bool nativeMove = GetGUIThreadInfo(GetWindowThreadProcessId(target.source, nullptr), &gui) &&
            (gui.flags & GUI_INMOVESIZE) && gui.hwndMoveSize == target.source;
        if (nativeMove) target.moving = true;
        // 이동·크기 조절 중에는 기존 출력을 유지하고 최종 크기 확정 후 입력 풀 갱신
        if (((target.moving || nativeMove)&&target.ready) || (target.graphics&&target.graphics->capturePaused)) return;
        const auto region = VisibleRegion(target, bounds); RECT visible{};
        const auto visibility = GetRgnBox(region, &visible); DeleteObject(region);
        if (visibility == NULLREGION) { target.Release(); return; }
        const bool monitorChanged = target.graphics && target.graphics->monitor != MonitorFromWindow(target.source, MONITOR_DEFAULTTONEAREST);
        std::vector<std::pair<UINT,UINT>> movedCardSpans;
        if (monitorChanged) {
            // 같은 대화창의 기존 카드 열 이력을 복사 없이 새 배율의 분류기로 이전
            movedCardSpans=std::move(target.graphics->media.cardSpans);
            if (target.graphics) report << "{\"event\":\"geometry_recreate\",\"source\":" << reinterpret_cast<UINT_PTR>(target.source)
                << ",\"old_width\":" << target.graphics->width << ",\"old_height\":" << target.graphics->height
                << ",\"width\":" << bounds.right-bounds.left << ",\"height\":" << bounds.bottom-bounds.top
                << ",\"known_card_columns\":" << movedCardSpans.size() << "}\n";
            target.Release(); target.failed = false;
        }
        target.bounds = bounds;
        GetWindowRect(target.source, &target.windowBounds);
        struct InputRegion { RECT frame, editor{}, content{}; bool found{}, contentFound{}; } input{bounds};
        EnumChildWindows(target.source, [](HWND child, LPARAM value) -> BOOL {
            auto& input = *reinterpret_cast<InputRegion*>(value);
            if (!IsWindowVisible(child)) return TRUE;
            wchar_t name[128]{}; GetClassNameW(child, name, 128);
            if(wcscmp(name,L"EVA_VH_ListControl_Dblclk")==0){RECT content{};if(GetWindowRect(child,&content))input.contentFound=IntersectRect(&input.content,&input.frame,&content)!=FALSE;}
            if(GetDlgCtrlID(child)!=1006) return TRUE;
            if (_wcsnicmp(name, L"RICHEDIT", 8) != 0) return TRUE;
            RECT editor{}; if (GetWindowRect(child, &editor)) input.found = IntersectRect(&input.editor, &input.frame, &editor) != FALSE;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&input));
        target.inputRect = input.found ? SelectionRect(input.editor.left - bounds.left, input.editor.top - bounds.top,
            input.editor.right - bounds.left, input.editor.bottom - bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top) : NormalizedRect{};
        target.contentRect=input.found && input.contentFound ? SelectionRect(input.content.left-bounds.left,input.content.top-bounds.top,
            input.content.right-bounds.left,input.content.bottom-bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top):NormalizedRect{};
        if (target.failed) return;
        if (!target.surface) {
            target.surface = CreateWindowExW(OverlayStyles, L"KakaoDarkSurface", L"KAKAO DARK overlay", WS_POPUP,
                bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, target.source, nullptr, instance, &target);
            if (!target.surface || !SetLayeredWindowAttributes(target.surface, 0, 255, LWA_ALPHA)) winrt::throw_last_error();
            const COLORREF none = DWMWA_COLOR_NONE;
            DwmSetWindowAttribute(target.surface, DWMWA_BORDER_COLOR, &none, sizeof(none));
            // 합성 Fixture 전용 실행에서만 실제 합성 픽셀 검사 허용
            SetWindowDisplayAffinity(target.surface, options.multiProbe ? WDA_NONE : WDA_EXCLUDEFROMCAPTURE);
        }
        if (target.graphics) {
            target.graphics->StretchOutput(bounds.right-bounds.left,bounds.bottom-bounds.top);
            target.graphics->RequestSize(bounds.right-bounds.left,bounds.bottom-bounds.top,GetDpiForWindow(target.source));
        }
        if (!target.graphics) {
            const Graphics* shared{};
            for (const auto& other : targets) if (other->graphics) { shared = other->graphics.get(); break; }
            target.graphics = std::make_unique<Graphics>(); target.graphics->directFrames = true;
            try { target.graphics->Initialize(target.source, target.surface, report, shared); }
            catch (const winrt::hresult_error& error) {
                target.Release();
                DWORD pid{}; GetWindowThreadProcessId(target.source, &pid);
                if (!IsWindow(target.source) || !Visible(target.source) || pid != target.pid || WaitForSingleObject(target.process.value, 0) != WAIT_TIMEOUT) return;
                target.failed = true; ++errors;
                report << "{\"event\":\"unsupported_window\",\"hresult\":" << static_cast<unsigned long>(error.code()) << "}\n";
                return;
            }
        }
        if(!movedCardSpans.empty())target.graphics->media.cardSpans=std::move(movedCardSpans);
        if (!target.ready) return;
        PrepareMovingSurface(target);
        PositionSurface(target, bounds);
        target.shown = true;
    }
    void Tick() {
        const auto now = GetTickCount64();
        if (Test() && now - started >= static_cast<ULONGLONG>(options.seconds) * 1000) { PostQuitMessage(0); return; }
        if (!preferences.dark || locked) return;
        AlignPositions();
        if (now >= nextScan) { Discover(); nextScan = now + 500; }
        if (now >= nextPolicy) {
            for (auto& target : targets) Policy(*target);
            nextPolicy = now + 150; UpdateStatus();
        }
        for (auto& target : targets) {
            if (!target->surface || !target->graphics || (target->moving&&target->ready)) continue;
            try {
                ShaderSettings shader; shader.mode = 3; shader.exclude = target->inputRect; shader.apply=target->contentRect;
                if (target->graphics->Render(shader, false)) {
                    target->ready = true; ++frames;
                    if(target->moving){target->shown=true;BeginMovingSurface(*target);}
                    else if (!target->shown) Policy(*target);
                }
            } catch (const winrt::hresult_error& error) {
                target->Release();
                DWORD pid{}; GetWindowThreadProcessId(target->source, &pid);
                if (!IsWindow(target->source) || !Visible(target->source) || pid != target->pid || WaitForSingleObject(target->process.value, 0) != WAIT_TIMEOUT) continue;
                target->failed = true; ++errors;
                report << "{\"event\":\"render_error\",\"hresult\":" << static_cast<unsigned long>(error.code()) << "}\n";
            }
        }
    }
    void Sample(UINT_PTR timer = 0) {
        PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb = sizeof(memory);
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
        DWORD handles{}; GetProcessHandleCount(GetCurrentProcess(), &handles);
        size_t captures{}, shown{}, photos{}, cards{}, borderless{}, borderErrors{}, prepared{}, attached{}, paused{}; UINT64 payload{}; const Graphics* graphics{};
        for (const auto& target : targets) {
            shown += target->shown;
            prepared+=target->movingSurface!=nullptr;attached+=target->movingAttached;
            if (target->graphics) {
                ++captures; graphics = target->graphics.get();
                paused+=graphics->capturePaused;
                payload += UINT64(graphics->width)*graphics->height*4*OutputBuffers + (graphics->capturePaused ? 0 :
                    UINT64(graphics->requestedWidth ? graphics->requestedWidth : graphics->width)*
                    (graphics->requestedHeight ? graphics->requestedHeight : graphics->height)*4*CaptureBuffers);
                photos += graphics->media.photos; cards += graphics->media.cards;
                borderless += graphics->borderSuppressed; borderErrors += FAILED(graphics->borderError);
            }
        }
        report << "{\"event\":\"automatic_sample\",\"timer_id\":" << timer << ",\"elapsed_ms\":" << GetTickCount64() - started << ",\"dark\":" << preferences.dark
            << ",\"tray_resource\":" << trayResource << ",\"tray_icon_size\":" << traySize
            << ",\"targets\":" << targets.size() << ",\"captures\":" << captures << ",\"overlays\":" << shown << ",\"devices\":" << (graphics ? 1 : 0)
            << ",\"prepared_move_surfaces\":"<<prepared<<",\"attached_move_surfaces\":"<<attached<<",\"paused_captures\":"<<paused
            << ",\"frames\":" << frames << ",\"errors\":" << errors << ",\"photo_regions\":" << photos << ",\"file_card_regions\":" << cards
            << ",\"native_date_indicators\":" << nativeDates
            << ",\"borderless_access\":" << BorderlessAccess.load() << ",\"borderless_access_hresult\":" << static_cast<unsigned long>(BorderlessAccessError.load())
            << ",\"borderless_sessions\":" << borderless << ",\"border_errors\":" << borderErrors
            << ",\"working_set_bytes\":" << memory.WorkingSetSize << ",\"private_commit_bytes\":" << memory.PrivateUsage
            << ",\"handles\":" << handles << ",\"surface_payload_bytes_estimate\":" << payload << ",\"gpu_local_bytes\":";
        DXGI_QUERY_VIDEO_MEMORY_INFO video{};
        if (graphics && graphics->adapter && SUCCEEDED(graphics->adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &video))) report << video.CurrentUsage;
        else report << "null";
        report << "}\n"; report.flush();
    }
    void Layout(UINT dpi, UINT previous) {
        dashboard.Fonts(dpi);
        ResourceIcon largeIcon(IDI_KAKAO_APP, GetSystemMetricsForDpi(SM_CXICON, dpi));
        ResourceIcon smallIcon(IDI_KAKAO_APP, GetSystemMetricsForDpi(SM_CXSMICON, dpi));
        SendMessageW(control, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon.value));
        SendMessageW(control, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon.value));
        std::swap(applicationIcon.value, largeIcon.value); std::swap(smallApplicationIcon.value, smallIcon.value);
        const auto place = [&](HWND child, int x, int y, int width, int height) {
            MoveWindow(child, dashboard.Px(x), dashboard.Px(y), dashboard.Px(width), dashboard.Px(height), TRUE);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(dashboard.body), TRUE);
        };
        (void)previous;
        place(status, 28, 102, 364, 42); place(toggle, 28, 155, 230, 36);
        place(GetDlgItem(control, 203), 272, 155, 120, 36); place(startup, 28, 204, 364, 30);
        RECT rect{0, 0, dashboard.Px(420), dashboard.Px(254)};
        AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(control, GWL_STYLE)), FALSE, 0, dpi);
        SetWindowPos(control, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        InvalidateRect(control, nullptr, TRUE);
    }
    bool UpdateTray(bool add = false) {
        if (!add && !tray.hWnd) return true;
        DWORD light = 1, bytes = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
        const auto taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        const UINT dpi = GetDpiForWindow(taskbar ? taskbar : control);
        const int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
        const int resource = light ? preferences.dark ? IDI_KAKAO_TRAY_LIGHT_ON : IDI_KAKAO_TRAY_LIGHT_OFF :
            preferences.dark ? IDI_KAKAO_TRAY_DARK_ON : IDI_KAKAO_TRAY_DARK_OFF;
        if (!add && trayResource == resource && traySize == size) return true;
        ResourceIcon next;
        next.value = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(resource), IMAGE_ICON, size, size, 0));
        auto updated = tray; updated.hIcon = next.value;
        wcscpy_s(updated.szTip, preferences.dark ? L"KAKAO DARK · 다크모드 켜짐 · 눌러서 열기" : L"KAKAO DARK · 기본 모드 · 눌러서 열기");
        if (!next.value || !Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &updated)) {
            report << "{\"event\":\"tray_icon_error\",\"win32\":" << GetLastError() << "}\n";
            return false;
        }
        tray = updated; std::swap(trayIcon.value, next.value);
        trayResource = resource; traySize = size;
        return true;
    }
    void AddTray() {
        tray.hWnd = control; tray.uID = 1; tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        tray.uCallbackMessage = TrayEvent;
        if (!UpdateTray(true)) throw std::runtime_error("Cannot add tray icon");
        tray.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &tray);
    }
    void Menu() {
        const auto menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 204, L"KAKAO DARK 열기");
        AppendMenuW(menu, MF_STRING, 201, preferences.dark ? L"기본 화면으로" : L"다크모드 켜기");
        AppendMenuW(menu, MF_STRING | (preferences.startup ? MF_CHECKED : 0), 202, L"컴퓨터 시작 시 자동 실행");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); AppendMenuW(menu, MF_STRING, 205, L"완전히 종료");
        POINT point{}; GetCursorPos(&point); SetForegroundWindow(control);
        const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, control, nullptr);
        DestroyMenu(menu); if (command) PostMessageW(control, WM_COMMAND, command, 0);
        PostMessageW(control, WM_NULL, 0, 0);
    }
    static LRESULT CALLBACK Surface(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
        } else if (message == WM_NCDESTROY) {
            // 다른 프로세스의 동기 호출 중 COM 종료를 피하도록 자원 해제를 메시지 큐로 연기
            auto target = reinterpret_cast<Target*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (target && target->surface == window) {
                target->surface = nullptr; target->ready = target->shown = target->moving = false;
                if (target->graphics) PostMessageW(Active()->control, WindowEvent, 4, reinterpret_cast<LPARAM>(target->source));
            }
            if(target&&target->movingSurface==window){
                target->movingSurface=nullptr;target->movingAttached=false;
                PostMessageW(Active()->control,WindowEvent,7,reinterpret_cast<LPARAM>(target->source));
            }
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        }
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        return DefWindowProcW(window, message, wparam, lparam);
    }
    static LRESULT CALLBACK Window(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
        auto app = reinterpret_cast<AutomaticApp*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            app = static_cast<AutomaticApp*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        if (!app) return DefWindowProcW(window, message, wparam, lparam);
        try {
            if (message == app->taskbarRestart && app->taskbarRestart) { app->AddTray(); return 0; }
            switch (message) {
            case WM_PAINT: app->dashboard.Paint(window); return 0;
            case WM_PRINTCLIENT: app->dashboard.Paint(window, reinterpret_cast<HDC>(wparam)); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_DRAWITEM: app->dashboard.Button(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam)); return TRUE;
            case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
                SetTextColor(reinterpret_cast<HDC>(wparam), Dashboard::Text); SetBkColor(reinterpret_cast<HDC>(wparam), Dashboard::Background);
                return reinterpret_cast<LRESULT>(app->dashboard.background);
            case WM_DPICHANGED: {
                const auto rect = reinterpret_cast<RECT*>(lparam);
                SetWindowPos(window, nullptr, rect->left, rect->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                app->Layout(HIWORD(wparam), app->dashboard.dpi); app->UpdateTray(); return 0;
            }
            case WM_SETTINGCHANGE: case WM_THEMECHANGED: app->UpdateTray(); break;
            case WM_COMMAND:
                // 외부 SendMessage 처리 중 캡처 COM 호출 금지에 따른 비동기 전환
                if ((LOWORD(wparam) == 201 || LOWORD(wparam) == 205) && (InSendMessageEx(nullptr) & ISMEX_SEND)) {
                    if (!PostMessageW(window, message, wparam, lparam)) winrt::throw_last_error();
                    return 0;
                }
                switch (LOWORD(wparam)) {
                case 201: app->EnableDark(!app->preferences.dark); break;
                case 202: {
                    const bool enabled = reinterpret_cast<HWND>(lparam) == app->startup ? SendMessageW(app->startup, BM_GETCHECK, 0, 0) == BST_CHECKED : !app->preferences.startup;
                    if (!app->Test()) SetAutomaticStartup(enabled);
                    auto next = app->preferences; next.startup = enabled;
                    WriteAutomaticPreferences(app->options.settingsPath, next); app->preferences = next; app->startupError = false;
                    SendMessageW(app->startup, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0); app->UpdateStatus(); break;
                }
                case 203: ShowWindow(window, SW_HIDE); break;
                case 204: ShowWindow(window, SW_SHOWNORMAL); SetForegroundWindow(window); break;
                case 205: app->ReleaseAll(); PostQuitMessage(0); break;
                }
                return 0;
            case WM_CLOSE: ShowWindow(window, SW_HIDE); return 0;
            case ShowSettings: ShowWindow(window, SW_SHOWNORMAL); return 0;
            case WM_HOTKEY: app->EnableDark(false); return 0;
            case WM_TIMER:
                if(wparam==TickTimer) { app->Tick();return 0; }
                if(wparam==SampleTimer) { app->Sample(wparam);return 0; }
                break;
            case WindowEvent:
                if(wparam==5||wparam==6||wparam==7){
                    for(auto& target:app->targets)if(target->source==reinterpret_cast<HWND>(lparam)){
                        if(wparam==5)app->BeginMovingSurface(*target);
                        else if(wparam==6)app->EndMovingSurface(*target);
                        else if(!target->movingSurface)target->Release();
                        break;
                    }
                    app->nextPolicy=0;return 0;
                }
                if (wparam == 4) {
                    for (auto& target : app->targets)
                        if (target->source == reinterpret_cast<HWND>(lparam) && !target->surface) target->Release();
                }
                if (wparam == 1) app->nextScan = 0;
                app->AlignPositions(true, reinterpret_cast<HWND>(lparam)); app->nextPolicy = 0;
                if (wparam == 1) app->Tick();
                return 0;
            case WM_DISPLAYCHANGE:
                app->ReleaseAll();
                for (auto& target : app->targets) target->failed = false; app->nextPolicy = 0; app->UpdateTray(); return 0;
            case WM_WTSSESSION_CHANGE:
                if (wparam == WTS_SESSION_LOCK || wparam == WTS_CONSOLE_DISCONNECT || wparam == WTS_REMOTE_DISCONNECT) { app->locked = true; app->ReleaseAll(); }
                else if (wparam == WTS_SESSION_UNLOCK || wparam == WTS_CONSOLE_CONNECT || wparam == WTS_REMOTE_CONNECT) { app->locked = false; app->nextScan = app->nextPolicy = 0; }
                return 0;
            case WM_POWERBROADCAST:
                if (wparam == PBT_APMSUSPEND) { app->locked = true; app->ReleaseAll(); }
                else if (wparam == PBT_APMRESUMEAUTOMATIC) { app->locked = false; app->nextPolicy = 0; }
                return TRUE;
            case TrayEvent:
                if (LOWORD(lparam) == WM_CONTEXTMENU) app->Menu();
                else if (LOWORD(lparam) == NIN_SELECT || LOWORD(lparam) == NIN_KEYSELECT) ShowWindow(window, SW_SHOWNORMAL);
                return 0;
            case AutomaticProbe:
                if (!app->Test()) return 0;
                if (wparam == 0) return static_cast<LRESULT>(app->targets.size());
                if (wparam == 1) return std::count_if(app->targets.begin(), app->targets.end(), [](const auto& target) { return target->graphics != nullptr; });
                if (wparam == 2) return std::count_if(app->targets.begin(), app->targets.end(), [](const auto& target) { return target->shown; });
                if (wparam == 3) return static_cast<LRESULT>(app->frames);
                if (wparam == 4) { for (const auto& target : app->targets) if (target->source == reinterpret_cast<HWND>(lparam)) return reinterpret_cast<LRESULT>(target->movingAttached?target->movingSurface:target->surface); return 0; }
                if (wparam == 5) { app->Sample(); return static_cast<LRESULT>(app->errors); }
                if (wparam == 6) return app->preferences.dark;
                if (wparam == 7) { const ID3D11Device* device{}; for (const auto& target : app->targets) if (target->graphics) { if (device && device != target->graphics->device.get()) return 0; device = target->graphics->device.get(); } return device != nullptr; }
                if (wparam == 8) return std::all_of(app->targets.begin(), app->targets.end(), [](const auto& target) { return !target->graphics || (!target->graphics->input && target->graphics->directFrames); });
                if (wparam == 10) { for (const auto& target : app->targets) if (target->source == reinterpret_cast<HWND>(lparam)) return target->moving||target->movingAttached||(target->graphics&&target->graphics->capturePaused); return 0; }
                if (wparam == 11) return std::count_if(app->targets.begin(), app->targets.end(), [](const auto& target) { return target->graphics && target->graphics->borderSuppressed; });
                if (wparam == 12) return app->trayResource;
                if (wparam == 13) return app->traySize;
                if (wparam == 14) return GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
                if (wparam == 17 || wparam == 18 || wparam == 19) {
                    for (const auto& target : app->targets) if (target->source == reinterpret_cast<HWND>(lparam) && target->graphics) {
                        const auto& graphics = *target->graphics;
                        if (wparam == 17) return graphics.width;
                        if (wparam == 18) return graphics.height;
                        return !graphics.requestedWidth && graphics.displayWidth == graphics.width && graphics.displayHeight == graphics.height;
                    }
                    return 0;
                }
                if (wparam == 9 && app->options.liveCheck) {
                    for (const auto& target : app->targets) if (target->source == reinterpret_cast<HWND>(lparam) && target->ready && target->graphics) {
                        target->graphics->diagnosticDirectory = app->options.report.parent_path();
                        target->graphics->diagnosticIdentity = reinterpret_cast<UINT_PTR>(target->source);
                        app->report << "{\"event\":\"diagnostic_frame\",\"source\":" << reinterpret_cast<UINT_PTR>(target->source)
                            << ",\"width\":" << target->graphics->width << ",\"height\":" << target->graphics->height
                            << ",\"input_top\":" << target->inputRect.top << ",\"background_known\":" << target->graphics->background[3] << "}\n";
                        app->report.flush(); return 1;
                    }
                    return 0;
                }
                return 0;
            }
        } catch (const winrt::hresult_error& error) {
            app->ReleaseAll(); app->preferences.dark = false; ++app->errors;
            app->report << "{\"event\":\"automatic_error\",\"hresult\":" << static_cast<unsigned long>(error.code()) << "}\n"; app->report.flush();
            app->UpdateTray(); app->UpdateStatus(); SetWindowTextW(app->status, L"오류로 기본 화면으로 돌아왔습니다. 다시 켜 주세요.");
            if (app->Test()) PostQuitMessage(2);
        } catch (const std::exception&) {
            app->ReleaseAll(); app->preferences.dark = false; ++app->errors; app->UpdateTray(); app->UpdateStatus();
            SetWindowTextW(app->status, L"처리를 중지했습니다. 현재는 기본 화면입니다.");
            if (app->Test()) PostQuitMessage(2);
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }
    static AutomaticApp*& Active() { static AutomaticApp* app{}; return app; }
    bool Create(HINSTANCE value) {
        instance = value;
        const auto identity = Test() ? L"Local\\KakaoDark.Test." + std::to_wstring(std::hash<std::wstring>{}(options.settingsPath.wstring())) : L"Local\\KakaoDark.Automatic";
        singleton.value = CreateMutexW(nullptr, FALSE, identity.c_str());
        if (!singleton.value) winrt::throw_last_error();
        if (GetLastError() == ERROR_ALREADY_EXISTS) { PostMessageW(FindWindowW(L"KakaoDarkControl", L"KAKAO DARK"), ShowSettings, 0, 0); return false; }
        if (!options.report.parent_path().empty()) std::filesystem::create_directories(options.report.parent_path());
        report.open(options.report); if (!report) throw std::runtime_error("Cannot open diagnostics");
        WNDCLASSW wc{}; wc.hInstance = instance; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_KAKAO_APP));
        wc.lpszClassName = L"KakaoDarkControl"; wc.lpfnWndProc = Window; wc.hbrBackground = dashboard.background;
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        wc.lpszClassName = L"KakaoDarkSurface"; wc.lpfnWndProc = Surface; wc.hbrBackground = nullptr;
        if (!RegisterClassW(&wc)) winrt::throw_last_error();
        control = CreateWindowW(L"KakaoDarkControl", L"KAKAO DARK", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
            40, 40, 420, 300, nullptr, nullptr, instance, this);
        if (!control) winrt::throw_last_error();
        status = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, control, reinterpret_cast<HMENU>(200), instance, nullptr);
        toggle = CreateWindowW(L"BUTTON", L"기본 화면으로", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, control, reinterpret_cast<HMENU>(201), instance, nullptr);
        CreateWindowW(L"BUTTON", L"숨기기", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, control, reinterpret_cast<HMENU>(203), instance, nullptr);
        startup = CreateWindowW(L"BUTTON", L"컴퓨터 시작 시 자동 실행", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 1, 1, control, reinterpret_cast<HMENU>(202), instance, nullptr);
        if (!SetWindowSubclass(startup, Dashboard::SwitchProcedure, 1, reinterpret_cast<DWORD_PTR>(&dashboard))) winrt::throw_last_error();
        SendMessageW(startup, BM_SETCHECK, preferences.startup ? BST_CHECKED : BST_UNCHECKED, 0);
        Layout(GetDpiForWindow(control), 96);
        BOOL dark = TRUE; const auto color = Dashboard::Header;
        DwmSetWindowAttribute(control, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(control, DWMWA_CAPTION_COLOR, &color, sizeof(color));
        if (!RegisterHotKey(control, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'D')) winrt::throw_last_error();
        if (!WTSRegisterSessionNotification(control, NOTIFY_FOR_THIS_SESSION)) winrt::throw_last_error();
        taskbarRestart = RegisterWindowMessageW(L"TaskbarCreated"); AddTray(); Active() = this;
        hook = SetWinEventHook(EVENT_MIN, EVENT_MAX, nullptr, [](HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
            if (!Active()) return;
            bool beginMove=event==EVENT_SYSTEM_MOVESIZESTART, endMove=event==EVENT_SYSTEM_MOVESIZEEND;
            if(event==EVENT_SYSTEM_CAPTURESTART||event==EVENT_SYSTEM_CAPTUREEND){
                const auto root=GetAncestor(window,GA_ROOT);
                if(std::any_of(Active()->targets.begin(),Active()->targets.end(),[root](const auto& target){return target->source==root;})){
                    GUITHREADINFO info{sizeof(info)};
                    if(GetGUIThreadInfo(GetWindowThreadProcessId(root,nullptr),&info)){
                        const bool nativeMove=(info.flags&GUI_INMOVESIZE)&&info.hwndMoveSize==root;
                        if(event==EVENT_SYSTEM_CAPTURESTART){
                            POINT pointer{};DWORD_PTR hit{};
                            // 제목 표시줄을 누른 시점에 준비하여 첫 위치 변경 전 출력 연결
                            beginMove=nativeMove||(GetCursorPos(&pointer)&&SendMessageTimeoutW(root,WM_NCHITTEST,0,
                                MAKELPARAM(pointer.x,pointer.y),SMTO_ABORTIFHUNG,10,&hit)&&hit==HTCAPTION);
                        }else endMove=!nativeMove;
                    }
                    window=root;
                }
            }
            if (beginMove || endMove) {
                for (auto& target : Active()->targets) {
                    // 목록에 붙은 광고 등 소유 창도 같은 이동 구간으로 처리
                    for(auto owner=target->source;owner;owner=GetWindow(owner,GW_OWNER))if(owner==window){
                        target->moving=beginMove;
                        if(target->moving)target->movingBlocked=false;
                        PostMessageW(Active()->control,WindowEvent,target->moving?5:6,reinterpret_cast<LPARAM>(target->source));
                        break;
                    }
                }
                Active()->AlignPositions(true, window); Active()->nextPolicy = 0; return;
            }
            const bool topLevel = object == OBJID_WINDOW && child == CHILDID_SELF && GetAncestor(window, GA_ROOT) == window;
            if (topLevel && event == EVENT_OBJECT_LOCATIONCHANGE) {
                // 등록한 UI 스레드에서 위치만 즉시 갱신하여 추가 메시지 대기 제거
                Active()->AlignPositions(true, window); Active()->nextPolicy = 0;
            }
            else if (event == EVENT_SYSTEM_FOREGROUND || (event == EVENT_OBJECT_REORDER && child == CHILDID_SELF && GetAncestor(window, GA_ROOT) == window)) {
                // 위치가 그대로인 창의 활성화·순서 변경도 타이머 대기 없이 반영
                Active()->AlignPositions(true, window); Active()->nextPolicy = 0;
            }
            else if (topLevel && (event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_HIDE)) PostMessageW(Active()->control, WindowEvent, 1, 0);
        }, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!hook) winrt::throw_last_error();
        if (!Test() && !settingsError) {
            try { SetAutomaticStartup(preferences.startup); WriteAutomaticPreferences(options.settingsPath, preferences); }
            catch (const winrt::hresult_error&) { startupError = true; }
            catch (const std::runtime_error&) { startupError = true; }
        }
        if (!SetTimer(control, TickTimer, 34, nullptr) || !SetTimer(control, SampleTimer, Test() ? 1000 : 10000, nullptr)) winrt::throw_last_error();
        RequestBorderlessAccess();
        UpdateStatus(); Sample();
        if (!options.background && !options.multiProbe && !options.liveCheck) ShowWindow(control, SW_SHOWNORMAL);
        return true;
    }
};

int RunAutomatic(Options options, HINSTANCE instance) {
    AutomaticApp app(std::move(options));
    if (!app.Create(instance)) return 0;
    MSG message{}; BOOL result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(app.control, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    app.ReleaseAll(); app.Sample(); AutomaticApp::Active() = nullptr;
    return result == -1 ? 2 : static_cast<int>(message.wParam);
}
