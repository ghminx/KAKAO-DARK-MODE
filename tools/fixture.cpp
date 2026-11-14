#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <string>
#include <algorithm>

namespace {
HWND editor{}, list{}, countLabel{}, pulseLabel{};
int clicks{}, pulse{};
bool animate{};
bool automated{}, sizes{};
ULONGLONG started{GetTickCount64()};
int lastPhase{-1};
LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        CreateWindowW(L"STATIC", L"Synthetic data only / 한글 입력 시험", WS_CHILD | WS_VISIBLE,
            100, 10, 460, 24, window, nullptr, nullptr, nullptr);
        editor = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL,
            100, 45, 480, 110, window, reinterpret_cast<HMENU>(101), nullptr, nullptr);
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
    case WM_DESTROY: PostQuitMessage(0); return 0;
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
        else if (std::wstring(argv[i]) == L"--sizes") sizes = true;
        else { LocalFree(argv); return 1; }
    }
    LocalFree(argv);
    if (sizes && !automated) return 1;
    animate = automated && !sizes;
    WNDCLASSW wc{};
    wc.hInstance = instance; wc.lpfnWndProc = WindowProc; wc.lpszClassName = L"WindowShadeFixture";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&wc)) return 1;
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
