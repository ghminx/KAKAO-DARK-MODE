#include <windows.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <functional>
#include <vector>
#include <iomanip>
#include "probe_protocol.h"
#include "../src/mask.h"
#include "../src/profile.h"

namespace {
struct ChildProcess {
    PROCESS_INFORMATION info{};
    ~ChildProcess() {
        if (info.hProcess) {
            if (WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(info.hProcess, 0);
            CloseHandle(info.hProcess); CloseHandle(info.hThread);
        }
    }
    bool Start(const std::filesystem::path& executable, const std::wstring& arguments) {
        auto command = L"\"" + executable.wstring() + L"\" " + arguments;
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_SHOWNORMAL;
        return CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info) != FALSE;
    }
};
HWND FindWindowForProcess(DWORD pid, const wchar_t* className) {
    struct Search { DWORD pid; const wchar_t* name; HWND window; } search{pid, className, nullptr};
    EnumWindows([](HWND window, LPARAM param) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(param); DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        wchar_t name[64]{}; GetClassNameW(window, name, 64);
        if (pid == search.pid && std::wstring(name) == search.name) { search.window = window; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.window;
}
LRESULT Command(HWND fixture, FixtureProbe command, LPARAM argument = 0) {
    DWORD_PTR result{};
    if (!SendMessageTimeoutW(fixture, FixtureProbeMessage, static_cast<WPARAM>(command), argument, SMTO_ABORTIFHUNG, 1000, &result)) return -1;
    return static_cast<LRESULT>(result);
}
void Result(const char* name, const char* result) {
    std::cout << "{\"test\":\"" << name << "\",\"result\":\"" << result << "\"}\n" << std::flush;
}
bool WaitUntil(const std::function<bool()>& predicate, DWORD milliseconds = 3000) {
    const auto until = GetTickCount64() + milliseconds;
    do { if (predicate()) return true; Sleep(20); } while (GetTickCount64() < until);
    return false;
}
LRESULT EngineState(HWND engine) {
    DWORD_PTR result{};
    if (!SendMessageTimeoutW(engine, EngineProbeMessage, 0, 0, SMTO_ABORTIFHUNG, 1000, &result)) return -1;
    return static_cast<LRESULT>(result);
}
std::vector<HWND> VisibleWindows() {
    std::vector<HWND> windows;
    EnumWindows([](HWND window, LPARAM param) -> BOOL {
        RECT rect{};
        if (IsWindowVisible(window) && GetWindowRect(window, &rect) && !IsRectEmpty(&rect))
            reinterpret_cast<std::vector<HWND>*>(param)->push_back(window);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
    return windows;
}
bool NewImeWindow(const std::vector<HWND>& before) {
    bool found{};
    for (const auto window : VisibleWindows()) {
        if (std::find(before.begin(), before.end(), window) != before.end()) continue;
        DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) continue;
        wchar_t path[32768]{}; DWORD length = 32768;
        const bool read = QueryFullProcessImageNameW(process, 0, path, &length) != FALSE;
        CloseHandle(process);
        if (!read) continue;
        const auto file = std::filesystem::path(path).filename().wstring();
        wchar_t name[256]{}; GetClassNameW(window, name, 256);
        const std::wstring className(name);
        const auto utf8 = [](const std::wstring& text) {
            const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
            std::string bytes(count, '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), count, nullptr, nullptr);
            return bytes;
        };
        std::cout << "{\"probe\":\"new_popup_metadata\",\"image\":" << std::quoted(utf8(file))
            << ",\"class\":" << std::quoted(utf8(className)) << "}\n";
        if (_wcsicmp(file.c_str(), L"TextInputHost.exe") == 0 || _wcsicmp(file.c_str(), L"IMEBroker.exe") == 0) found = true;
    }
    return found;
}
}

int wmain(int argc, wchar_t** argv) {
    const bool waitForFocus = argc == 2 && std::wstring(argv[1]) == L"--wait-for-focus";
    const bool selectorCheck = argc == 2 && std::wstring(argv[1]) == L"--selector-check";
    const bool imeOnly = argc == 2 && std::wstring(argv[1]) == L"--ime-only";
    const bool maskCheck = argc == 2 && std::wstring(argv[1]) == L"--mask-check";
    if (argc > 1 && !waitForFocus && !selectorCheck && !imeOnly && !maskCheck) return 2;
    wchar_t own[MAX_PATH]{}; GetModuleFileNameW(nullptr, own, MAX_PATH);
    const auto directory = std::filesystem::path(own).parent_path();
    if (selectorCheck) {
        const auto rect = SelectionRect(800, 900, -100, 200, 1000, 1000);
        const bool rectangle = rect.left == 0 && rect.top == .2f && rect.right == .8f && rect.bottom == .9f;
        const bool empty = !SelectionRect(10, 10, 10, 10, 100, 100).Valid();
        Result("normalized_mask_contract", rectangle && empty ? "PASS" : "FAIL");
        ChildProcess application;
        const auto settingsFile = std::filesystem::absolute(L"measurements/selector-empty.settings");
        SaveSettings(settingsFile, {});
        if (!application.Start(directory / L"WindowShade.exe", L"--settings \"" + settingsFile.wstring() + L"\" --report measurements/selector-engine.jsonl")) return 2;
        if (WaitForInputIdle(application.info.hProcess, 10000) != 0) return 2;
        const auto control = FindWindowForProcess(application.info.dwProcessId, L"WindowShadeControl");
        if (!control) return 2;
        const auto candidateList = GetDlgItem(control, 110);
        const auto count = SendMessageW(candidateList, CB_GETCOUNT, 0, 0);
        const bool noSelection = SendMessageW(candidateList, CB_GETCURSEL, 0, 0) == CB_ERR;
        const bool unchecked = SendMessageW(GetDlgItem(control, 112), BM_GETCHECK, 0, 0) == BST_UNCHECKED;
        SendMessageW(control, WM_COMMAND, 101, 0);
        Sleep(100);
        const auto surface = FindWindowForProcess(application.info.dwProcessId, L"WindowShadeSurface");
        const bool hidden = surface && !IsWindowVisible(surface);
        Result("selector_starts_without_capture", noSelection && unchecked && hidden ? "PASS" : "FAIL");
        std::cout << "{\"probe\":\"selector\",\"candidate_count\":" << count << ",\"automatic_selection\":false,\"overlay_visible\":" << !hidden << "}\n";
        PostMessageW(control, WM_CLOSE, 0, 0); WaitForSingleObject(application.info.hProcess, 2000);
        return rectangle && empty && noSelection && unchecked && hidden ? 0 : 1;
    }
    ChildProcess fixture;
    if (!fixture.Start(directory / L"WindowShade.Fixture.exe", imeOnly || maskCheck ? L"--probe --automated" : L"--probe")) return 2;
    if (WaitForInputIdle(fixture.info.hProcess, 10000) != 0) return 2;
    const auto source = FindWindowForProcess(fixture.info.dwProcessId, L"WindowShadeFixture");
    if (!source) return 2;
    if (maskCheck) {
        ChildProcess application;
        const auto args = L"--fixture-pid " + std::to_wstring(fixture.info.dwProcessId) + L" --probe-overlay --seconds 30 --report measurements/mask-engine.jsonl";
        if (!application.Start(directory / L"WindowShade.exe", args)) return 2;
        if (WaitForInputIdle(application.info.hProcess, 10000) != 0) return 2;
        const auto control = FindWindowForProcess(application.info.dwProcessId, L"WindowShadeControl");
        if (!control) return 2;
        const auto ready = [&] { const auto state = EngineState(control); return state >= 0 && (state & EngineHasFrame); };
        if (!WaitUntil(ready)) return 2;
        DWORD_PTR result{};
        if (!SendMessageTimeoutW(control, EngineProbeMessage, 2, 0, SMTO_ABORTIFHUNG, 1000, &result)) return 2;
        if (!WaitUntil(ready)) return 2;
        SendMessageTimeoutW(control, EngineProbeMessage, 3, 0, SMTO_ABORTIFHUNG, 1000, &result);
        const bool blocked = result == 0;
        Result("empty_mask_blocks_apply", blocked ? "PASS" : "FAIL");
        SendMessageTimeoutW(control, EngineProbeMessage, 4, 0, SMTO_ABORTIFHUNG, 1000, &result);
        const auto surface = reinterpret_cast<HWND>(result);
        if (!surface) return 2;
        RECT previewBounds{}, controlBounds{};
        GetWindowRect(surface, &previewBounds); GetWindowRect(control, &controlBounds);
        const bool separated = previewBounds.top > controlBounds.bottom;
        Result("preview_does_not_cover_controls", separated ? "PASS" : "FAIL");
        SendMessageW(surface, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(220, 80));
        SendMessageW(surface, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(550, 500));
        SendMessageW(surface, WM_LBUTTONUP, 0, MAKELPARAM(550, 500));
        SendMessageTimeoutW(control, EngineProbeMessage, 5, 0, SMTO_ABORTIFHUNG, 1000, &result);
        const bool selected = result == 1;
        Result("preview_drag_selects_mask", selected ? "PASS" : "FAIL");
        SendMessageTimeoutW(control, EngineProbeMessage, 3, 0, SMTO_ABORTIFHUNG, 1000, &result);
        const bool armed = result == 1;
        Result("selected_mask_allows_apply", armed ? "PASS" : "FAIL");
        PostMessageW(control, WM_CLOSE, 0, 0); WaitForSingleObject(application.info.hProcess, 2000);
        return blocked && separated && selected && armed ? 0 : 1;
    }
    const auto prepared = Command(source, FixtureProbe::PrepareKorean);
    const auto composition = prepared == 1 ? Command(source, FixtureProbe::SetComposition) : 0;
    const bool composing = composition == 1 && WaitUntil([&] { return Command(source, FixtureProbe::CompositionLength) > 0; }, 1000);
    const auto committed = composition == 1 ? Command(source, FixtureProbe::CompleteComposition) : 0;
    // IME가 생성한 비동기 메시지의 처리 기회 확보
    Sleep(200);
    const auto matched = Command(source, FixtureProbe::TextMatches);
    std::cout << "{\"probe\":\"background_imm\",\"prepared\":" << prepared << ",\"set\":" << composition
        << ",\"composing\":" << composing << ",\"commit\":" << committed << ",\"matches\":" << matched
        << ",\"starts\":" << Command(source, FixtureProbe::ImeStarts)
        << ",\"updates\":" << Command(source, FixtureProbe::ImeUpdates)
        << ",\"results\":" << Command(source, FixtureProbe::ImeResults)
        << ",\"ends\":" << Command(source, FixtureProbe::ImeEnds) << "}\n";
    Result("background_ime_api", matched == 1 && committed == 1 && composing ? "PASS" : "NOT_SUPPORTED");
    Command(source, FixtureProbe::RestoreInput);
    if (imeOnly) return matched == 1 && committed == 1 && composing ? 0 : 3;
    Command(source, FixtureProbe::Clear);
    ChildProcess engine;
    const auto arguments = L"--fixture-pid " + std::to_wstring(fixture.info.dwProcessId) + L" --probe-overlay --seconds 180 --report measurements/input-engine.jsonl";
    if (!engine.Start(directory / L"WindowShade.exe", arguments)) return 2;
    if (WaitForInputIdle(engine.info.hProcess, 10000) != 0) return 2;
    const auto control = FindWindowForProcess(engine.info.dwProcessId, L"WindowShadeControl");
    if (!control) return 2;
    const auto visible = [&] { const auto state = EngineState(control); return state >= 0 && (state & EngineOverlayVisible); };
    if (waitForFocus) std::cout << "{\"event\":\"awaiting_fixture_input_click\"}\n" << std::flush;
    if (!WaitUntil(visible, waitForFocus ? 60000 : 3000)) {
        Result("foreground_overlay", "NOT_RUN");
        std::cout << "{\"reason\":\"foreground_or_overlay_unavailable\",\"engine_state\":" << EngineState(control) << "}\n";
        PostMessageW(control, WM_CLOSE, 0, 0); WaitForSingleObject(engine.info.hProcess, 2000);
        return 3;
    }
    Result("foreground_overlay", "PASS");
    int failures{};
    const auto imePrepared = Command(source, FixtureProbe::PrepareKorean);
    const auto imeSet = imePrepared == 1 ? Command(source, FixtureProbe::SetComposition) : 0;
    const bool imeComposing = imeSet == 1 && WaitUntil([&] { return Command(source, FixtureProbe::CompositionLength) > 0; }, 1000);
    const auto imeCommit = imeSet == 1 ? Command(source, FixtureProbe::CompleteComposition) : 0;
    const bool textPassed = WaitUntil([&] { return Command(source, FixtureProbe::TextMatches) == 1 && Command(source, FixtureProbe::ImeResults) > 0; });
    const bool focusPassed = Command(source, FixtureProbe::FocusMatches) == 1;
    const bool resumed = WaitUntil(visible);
    Result("ime_composition_under_overlay", textPassed && focusPassed && resumed && imeCommit == 1 && imeComposing ? "PASS" : "FAIL");
    if (!textPassed || !focusPassed || !resumed || imeCommit != 1 || !imeComposing) ++failures;
    std::cout << "{\"probe\":\"overlay_imm\",\"prepared\":" << imePrepared << ",\"set\":" << imeSet << ",\"commit\":" << imeCommit
        << ",\"composing\":" << imeComposing << ",\"matches\":" << textPassed << ",\"focus_preserved\":" << focusPassed
        << ",\"starts\":" << Command(source, FixtureProbe::ImeStarts) << ",\"updates\":" << Command(source, FixtureProbe::ImeUpdates)
        << ",\"results\":" << Command(source, FixtureProbe::ImeResults) << ",\"ends\":" << Command(source, FixtureProbe::ImeEnds) << "}\n";
    Command(source, FixtureProbe::RestoreInput);
    Command(source, FixtureProbe::Clear);
    Command(source, FixtureProbe::PrepareKorean);
    const bool candidateComposition = Command(source, FixtureProbe::SetComposition, 1) == 1 &&
        WaitUntil([&] { return Command(source, FixtureProbe::CompositionLength) > 0; }, 1000);
    const auto beforeCandidates = VisibleWindows();
    const auto candidateOpened = candidateComposition ? Command(source, FixtureProbe::OpenCandidates) : 0;
    const bool candidateNotified = candidateOpened == 1 && WaitUntil([&] { return Command(source, FixtureProbe::CandidateShown) > 0; }, 1000);
    const auto candidateState = EngineState(control);
    const bool candidateWindow = candidateOpened == 1 && NewImeWindow(beforeCandidates);
    Command(source, FixtureProbe::CloseCandidates);
    Command(source, FixtureProbe::RestoreInput);
    const bool candidateResumed = WaitUntil(visible);
    if (candidateNotified || candidateWindow) {
        const bool candidatePassed = candidateState >= 0 && !(candidateState & EngineOverlayVisible) && candidateResumed;
        Result("korean_hanja_candidate", candidatePassed ? "PASS" : "FAIL");
        if (!candidatePassed) ++failures;
    } else Result("korean_hanja_candidate", "NOT_SUPPORTED");
    std::cout << "{\"probe\":\"candidate\",\"opened\":" << candidateOpened << ",\"notified\":" << candidateNotified
        << ",\"window_observed\":" << candidateWindow << ",\"engine_state_during_candidate\":" << candidateState << ",\"resumed\":" << candidateResumed << "}\n";
    const auto hidden = [&] { const auto state = EngineState(control); return state >= 0 && !(state & EngineOverlayVisible); };
    Command(source, FixtureProbe::OpenPopup);
    const bool popupHidden = WaitUntil(hidden);
    Command(source, FixtureProbe::ClosePopup);
    const bool popupResumed = WaitUntil(visible);
    Result("nonactivating_owned_popup", popupHidden && popupResumed ? "PASS" : "FAIL");
    if (!popupHidden || !popupResumed) ++failures;
    const auto otherPopup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Synthetic cross-process popup",
        WS_POPUP | WS_BORDER, 200, 200, 300, 100, nullptr, nullptr, nullptr, nullptr);
    if (!otherPopup) return 2;
    SetWindowPos(otherPopup, HWND_TOPMOST, 200, 200, 300, 100, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const bool externalHidden = WaitUntil(hidden);
    DestroyWindow(otherPopup);
    const bool externalResumed = WaitUntil(visible);
    Result("cross_process_popup", externalHidden && externalResumed ? "PASS" : "FAIL");
    if (!externalHidden || !externalResumed) ++failures;
    Command(source, FixtureProbe::OpenMenu);
    const bool menuHidden = WaitUntil(hidden);
    Command(source, FixtureProbe::CloseMenu);
    const bool menuResumed = WaitUntil(visible);
    Result("native_menu", menuHidden && menuResumed ? "PASS" : "FAIL");
    if (!menuHidden || !menuResumed) ++failures;
    DWORD_PTR stopResult{};
    const bool stopped = SendMessageTimeoutW(control, EngineProbeMessage, 1, 0, SMTO_ABORTIFHUNG, 1000, &stopResult) && stopResult == 1;
    const bool stopHidden = WaitUntil(hidden);
    std::cout << "{\"probe\":\"stop\",\"acknowledged\":" << stopped << ",\"hidden\":" << stopHidden << ",\"state\":" << EngineState(control) << "}\n";
    Result("stop_hides_overlay", stopped && stopHidden ? "PASS" : "FAIL");
    if (!stopped || !stopHidden) ++failures;
    PostMessageW(control, WM_CLOSE, 0, 0); WaitForSingleObject(engine.info.hProcess, 2000);
    return failures ? 1 : 0;
}
