#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <imm.h>
#include <string>
#include <algorithm>
#include <vector>
#include "probe_protocol.h"

namespace {
HWND editor{}, list{}, countLabel{}, pulseLabel{};
int clicks{}, pulse{};
bool animate{};
bool automated{}, sizes{}, alternate{};
bool probe{};
HWND popup{};
HWND scrollDate{}, syntheticScroll{};
HWND attachmentViewer{};
int imeStarts{}, imeUpdates{}, imeResults{}, imeEnds{}, candidates{};
HKL previousLayout{};
DWORD previousConversion{}, previousSentence{};
BOOL previousOpen{};
bool inputSaved{};
ULONGLONG started{GetTickCount64()};
int lastPhase{-1};
LRESULT CALLBACK EditProbeProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
    if (message == WM_IME_STARTCOMPOSITION) ++imeStarts;
    if (message == WM_IME_COMPOSITION) {
        if (lparam & GCS_COMPSTR) ++imeUpdates;
        if (lparam & GCS_RESULTSTR) ++imeResults;
    }
    if (message == WM_IME_ENDCOMPOSITION) ++imeEnds;
    if (message == WM_IME_NOTIFY && (wparam == IMN_OPENCANDIDATE || wparam == IMN_CHANGECANDIDATE)) ++candidates;
    return DefSubclassProc(window, message, wparam, lparam);
}

void RestoreInput() {
    if (!inputSaved) return;
    const auto context = ImmGetContext(editor);
    if (context) {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmSetConversionStatus(context, previousConversion, previousSentence);
        ImmSetOpenStatus(context, previousOpen);
        ImmReleaseContext(editor, context);
    }
    ActivateKeyboardLayout(previousLayout, 0);
    inputSaved = false;
}

LRESULT ProbeCommand(HWND window, FixtureProbe command, LPARAM argument) {
    switch (command) {
    case FixtureProbe::Focus:
        SetForegroundWindow(window); SetFocus(editor);
        return GetForegroundWindow() == window && GetFocus() == editor;
    case FixtureProbe::FocusMatches: return GetForegroundWindow() == window && GetFocus() == editor;
    case FixtureProbe::Clear:
        SetWindowTextW(editor, L""); imeStarts = imeUpdates = imeResults = imeEnds = candidates = 0; return 1;
    case FixtureProbe::PrepareKorean: {
        previousLayout = GetKeyboardLayout(0);
        const int count = GetKeyboardLayoutList(0, nullptr);
        std::vector<HKL> layouts(count); GetKeyboardLayoutList(count, layouts.data());
        const auto korean = std::find_if(layouts.begin(), layouts.end(), [](HKL layout) { return LOWORD(reinterpret_cast<UINT_PTR>(layout)) == 0x0412; });
        if (korean == layouts.end()) return 0;
        if (!ActivateKeyboardLayout(*korean, 0)) return 0;
        SetFocus(editor);
        const auto context = ImmGetContext(editor);
        if (!context) { ActivateKeyboardLayout(previousLayout, 0); return 0; }
        previousOpen = ImmGetOpenStatus(context);
        if (!ImmGetConversionStatus(context, &previousConversion, &previousSentence)) {
            ImmReleaseContext(editor, context); ActivateKeyboardLayout(previousLayout, 0); return 0;
        }
        inputSaved = true;
        ImmSetOpenStatus(context, TRUE);
        const bool changed = ImmSetConversionStatus(context, IME_CMODE_NATIVE, 0) != FALSE;
        ImmReleaseContext(editor, context);
        return changed;
    }
    case FixtureProbe::SetComposition: {
        const auto context = ImmGetContext(editor);
        if (!context) return 0;
        const auto text = argument ? L"한" : ProbeText;
        const bool changed = ImmSetCompositionStringW(context, SCS_SETSTR, const_cast<wchar_t*>(text), static_cast<DWORD>(wcslen(text) * sizeof(wchar_t)), nullptr, 0) != FALSE;
        ImmReleaseContext(editor, context); return changed;
    }
    case FixtureProbe::CompositionLength: {
        const auto context = ImmGetContext(editor);
        if (!context) return -1;
        const auto bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
        ImmReleaseContext(editor, context); return bytes;
    }
    case FixtureProbe::CompleteComposition: {
        const auto context = ImmGetContext(editor);
        if (!context) return 0;
        const bool changed = ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0) != FALSE;
        ImmReleaseContext(editor, context); return changed;
    }
    case FixtureProbe::ImeStarts: return imeStarts;
    case FixtureProbe::ImeUpdates: return imeUpdates;
    case FixtureProbe::ImeResults: return imeResults;
    case FixtureProbe::ImeEnds: return imeEnds;
    case FixtureProbe::CandidateShown: return candidates;
    case FixtureProbe::OpenCandidates: return ImmSimulateHotKey(editor, IME_KHOTKEY_HANJACONVERT);
    case FixtureProbe::CloseCandidates: {
        const auto context = ImmGetContext(editor);
        if (!context) return 0;
        const auto closed = ImmNotifyIME(context, NI_CLOSECANDIDATE, 0, 0);
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmReleaseContext(editor, context); return closed;
    }
    case FixtureProbe::Editor: return reinterpret_cast<LRESULT>(editor);
    case FixtureProbe::TextMatches: {
        wchar_t text[256]{}; GetWindowTextW(editor, text, 256);
        return std::wstring(text) == (argument ? L"한글 입력 테스트 " : ProbeText);
    }
    case FixtureProbe::OpenPopup:
        if (!popup) {
            popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Synthetic popup / 팝업 가림 시험",
                WS_POPUP | WS_BORDER | SS_CENTER, argument ? 900 : 150, 180, 360, 100, window, nullptr, nullptr, nullptr);
            SetWindowPos(popup, HWND_TOPMOST, argument ? 900 : 150, 180, 360, 100, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        return popup != nullptr;
    case FixtureProbe::ClosePopup:
        if (popup) { DestroyWindow(popup); popup = nullptr; } return 1;
    case FixtureProbe::OpenMenu: PostMessageW(window, WM_APP + 44, 0, 0); return 1;
    case FixtureProbe::CloseMenu: EndMenu(); return 1;
    case FixtureProbe::MoveStart: NotifyWinEvent(EVENT_SYSTEM_MOVESIZESTART, window, OBJID_WINDOW, CHILDID_SELF); return 1;
    case FixtureProbe::MoveEnd: NotifyWinEvent(EVENT_SYSTEM_MOVESIZEEND, window, OBJID_WINDOW, CHILDID_SELF); return 1;
    case FixtureProbe::OpenScrollDate: {
        if(!syntheticScroll) syntheticScroll=CreateWindowW(L"_EVA_CustomScrollCtrl",L"",WS_CHILD|WS_VISIBLE,600,260,20,220,window,nullptr,nullptr,nullptr);
        RECT r{};GetWindowRect(syntheticScroll,&r);
        scrollDate=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"EVA_Window",L"",WS_POPUP,r.right+2,r.top+20,120,40,window,nullptr,nullptr,nullptr);
        SetWindowRgn(scrollDate,CreateRoundRectRgn(0,0,120,40,16,16),TRUE);
        ShowWindow(scrollDate,SW_SHOWNOACTIVATE);return reinterpret_cast<LRESULT>(scrollDate);
    }
    case FixtureProbe::CloseScrollDate:
        if(scrollDate){DestroyWindow(scrollDate);scrollDate=nullptr;}return 1;
    case FixtureProbe::OpenAttachmentViewer:
        attachmentViewer=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"EVA_Window_Dblclk",L"Synthetic image 2026-11-15",
            WS_POPUP,1520,40,640,720,window,nullptr,nullptr,nullptr);
        SetWindowPos(attachmentViewer,HWND_TOPMOST,1520,40,640,720,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        return reinterpret_cast<LRESULT>(attachmentViewer);
    case FixtureProbe::RenameAttachmentViewer:
        if(argument==2)CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE,20,20,100,40,attachmentViewer,reinterpret_cast<HMENU>(1006),nullptr,nullptr);
        if(argument==3)DestroyWindow(GetDlgItem(attachmentViewer,1006));
        return SetWindowTextW(attachmentViewer,argument==1 ? L"Synthetic ordinary popup" : L"Synthetic image 2026-11-15");
    case FixtureProbe::CloseAttachmentViewer:
        if(attachmentViewer){DestroyWindow(attachmentViewer);attachmentViewer=nullptr;}return 1;
    case FixtureProbe::RestoreInput: RestoreInput(); return 1;
    default: return 0;
    }
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == FixtureProbeMessage && probe) return ProbeCommand(window, static_cast<FixtureProbe>(wparam), lparam);
    if (message == WM_APP + 44 && probe) {
        const auto menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 1, L"Synthetic menu / 메뉴 가림 시험");
        TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, 200, 250, window, nullptr);
        DestroyMenu(menu); return 0;
    }
    switch (message) {
    case WM_CREATE:
        CreateWindowW(L"STATIC", L"Synthetic data only / 한글 입력 시험", WS_CHILD | WS_VISIBLE,
            100, 10, 460, 24, window, nullptr, nullptr, nullptr);
        editor = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL,
            100, 45, 480, 110, window, reinterpret_cast<HMENU>(101), nullptr, nullptr);
        if (probe) SetWindowSubclass(editor, EditProbeProc, 1, 0);
        CreateWindowW(L"BUTTON", L"Click counter", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 100, 170, 135, 32, window, reinterpret_cast<HMENU>(102), nullptr, nullptr);
        countLabel = CreateWindowW(L"STATIC", L"Clicks: 0", WS_CHILD | WS_VISIBLE, 250, 177, 180, 25, window, nullptr, nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Open popup", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 100, 215, 135, 32, window, reinterpret_cast<HMENU>(103), nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Animate", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 250, 215, 130, 32, window, reinterpret_cast<HMENU>(104), nullptr, nullptr);
        pulseLabel = CreateWindowW(L"STATIC", L"Frame: 0", WS_CHILD | WS_VISIBLE, 400, 220, 180, 25, window, nullptr, nullptr, nullptr);
        list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY,
            100, 270, 480, 330, window, reinterpret_cast<HMENU>(105), nullptr, nullptr);
        for (int i = 0; i < 200; ++i) {
            const auto text = L"Synthetic row " + std::to_wstring(i) + L" / 시험 항목";
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        SetTimer(window, 1, 33, nullptr);
        return 0;
    case WM_SIZE:
        MoveWindow(editor, 100, 45, std::max(150, LOWORD(lparam) - 120), 110, TRUE);
        MoveWindow(list, 100, 270, std::max(150, LOWORD(lparam) - 120), std::max(100, HIWORD(lparam) - 290), TRUE);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wparam) == 102) {
            const auto text = L"Clicks: " + std::to_wstring(++clicks);
            SetWindowTextW(countLabel, text.c_str());
        } else if (LOWORD(wparam) == 103) {
            MessageBoxW(window, L"Synthetic popup / 팝업 가림 시험", L"WindowShade Fixture Popup", MB_OK);
        } else if (LOWORD(wparam) == 104) {
            animate = SendMessageW(reinterpret_cast<HWND>(lparam), BM_GETCHECK, 0, 0) == BST_CHECKED;
        } else if (LOWORD(wparam) == 105 && HIWORD(wparam) == LBN_DBLCLK) {
            SetWindowTextW(countLabel, L"Double click: PASS");
        }
        return 0;
    case WM_TIMER:
        if (sizes) {
            const auto elapsed = GetTickCount64() - started;
            const int phase = static_cast<int>(std::min<ULONGLONG>(elapsed / 15000, 4));
            if (phase != lastPhase) {
                const int widths[]{640, 640, 1600, 3840, 640};
                const int heights[]{720, 720, 1200, 2160, 720};
                SetWindowPos(window, HWND_BOTTOM, 0, 0, widths[phase], heights[phase], SWP_NOACTIVATE);
                animate = phase >= 1 && phase <= 3;
                lastPhase = phase;
            }
        }
        if (animate) {
            const auto text = L"Frame: " + std::to_wstring(++pulse);
            SetWindowTextW(pulseLabel, text.c_str());
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        for (int i = 0; i < 6; ++i) {
            RECT box{15, 20 + i * 85, 75, 80 + i * 85};
            const COLORREF colors[]{RGB(240, 40, 40), RGB(40, 190, 50), RGB(40, 80, 240), RGB(0, 0, 0), RGB(128, 128, 128), RGB(255, 255, 255)};
            const auto brush = CreateSolidBrush(colors[i]);
            FillRect(dc, &box, brush);
            DeleteObject(brush);
        }
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DPICHANGED: {
        const auto rect = reinterpret_cast<RECT*>(lparam);
        SetWindowPos(window, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DESTROY: if (probe) RestoreInput(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int argc{};
    const auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    for (int i = 1; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--automated") automated = true;
        else if (std::wstring(argv[i]) == L"--probe") probe = true;
        else if (std::wstring(argv[i]) == L"--sizes") sizes = true;
        else if (std::wstring(argv[i]) == L"--alternate") alternate = true;
        else { LocalFree(argv); return 1; }
    }
    LocalFree(argv);
    if (sizes && !automated) return 1;
    animate = automated && !sizes;
    WNDCLASSW wc{};
    wc.hInstance = instance; wc.lpfnWndProc = WindowProc; wc.lpszClassName = alternate ? L"WindowShadeFixtureOther" : L"WindowShadeFixture";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&wc)) return 1;
    if(probe){WNDCLASSW helper{};helper.hInstance=instance;helper.lpfnWndProc=DefWindowProcW;helper.hbrBackground=static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        helper.lpszClassName=L"_EVA_CustomScrollCtrl";if(!RegisterClassW(&helper))return 1;
        helper.lpszClassName=L"EVA_Window";if(!RegisterClassW(&helper))return 1;
        helper.hbrBackground=static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        helper.lpszClassName=L"EVA_Window_Dblclk";if(!RegisterClassW(&helper))return 1;}
    const auto window = CreateWindowExW(automated ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0,
        wc.lpszClassName, L"WindowShade Fixture - synthetic only", automated ? WS_POPUP : WS_OVERLAPPEDWINDOW,
        automated ? 0 : 80, automated ? 0 : 80, 640, 720, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    ShowWindow(window, automated ? SW_SHOWNOACTIVATE : show);
    if (automated) SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    return static_cast<int>(message.wParam);
}
