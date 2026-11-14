#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <string>

// 캡처 장치와 무관한 GDI 자원만 유지하는 설정 창 테마
struct Dashboard {
    static constexpr COLORREF Background = RGB(35, 35, 52), Header = RGB(23, 23, 34);
    static constexpr COLORREF Text = RGB(237, 237, 246), Muted = RGB(179, 179, 198);
    static constexpr COLORREF Track = RGB(64, 64, 83), Yellow = RGB(255, 220, 73);
    UINT dpi{96};
    HFONT body{}, heading{}, title{};
    HBRUSH background{CreateSolidBrush(Background)}, field{CreateSolidBrush(Header)};
    SIZE_T ram{};
    UINT64 gpu{};
    bool gpuKnown{};
    size_t profiles{};
    std::wstring connection{L"처음 설정"};

    ~Dashboard() {
        DeleteObject(body); DeleteObject(heading); DeleteObject(title);
        DeleteObject(background); DeleteObject(field);
    }
    int Px(int value) const { return MulDiv(value, dpi, 96); }
    RECT Box(int x, int y, int width, int height) const { return {Px(x), Px(y), Px(x + width), Px(y + height)}; }
    void Fonts(UINT value) {
        dpi = value;
        DeleteObject(body); DeleteObject(heading); DeleteObject(title);
        body = CreateFontW(-Px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"맑은 고딕");
        heading = CreateFontW(-Px(13), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"맑은 고딕");
        title = CreateFontW(-Px(25), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"맑은 고딕");
    }
    void Label(HDC dc, const wchar_t* text, RECT rect, HFONT font, COLORREF color, UINT align = DT_LEFT) const {
        const auto old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, color);
        DrawTextW(dc, text, -1, &rect, align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, old);
    }
    void Rounded(HDC dc, RECT rect, COLORREF color, int radius = 8) const {
        const auto brush = CreateSolidBrush(color);
        const auto oldBrush = SelectObject(dc, brush), oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, Px(radius), Px(radius));
        SelectObject(dc, oldPen); SelectObject(dc, oldBrush); DeleteObject(brush);
    }
    void Meter(HDC dc, int y, const wchar_t* label, const std::wstring& value, double ratio, COLORREF color) const {
        Label(dc, label, Box(28, y, 112, 25), body, Muted);
        Rounded(dc, Box(152, y + 9, 242, 7), Track);
        const int length = static_cast<int>(242 * std::clamp(ratio, 0., 1.));
        if (length > 0) Rounded(dc, Box(152, y + 9, length, 7), color);
        Label(dc, value.c_str(), Box(410, y, 192, 25), heading, Text, DT_RIGHT);
    }
    void Paint(HWND window, HDC supplied = nullptr) const {
        PAINTSTRUCT paint{}; const auto dc = supplied ? supplied : BeginPaint(window, &paint);
        RECT client{}; GetClientRect(window, &client); FillRect(dc, &client, background);
        const auto top = Box(0, 0, 632, 86); FillRect(dc, &top, field);
        Rounded(dc, Box(28, 25, 9, 29), Yellow, 4);
        Label(dc, L"KAKAO DARK", Box(49, 17, 350, 40), title, Text);
        Label(dc, L"카카오톡 다크 표시 · 최초 설정 후 자동 연결", Box(49, 55, 500, 21), body, Muted);
        Label(dc, L"자동 연결", Box(28, 101, 100, 26), heading, Muted);
        Label(dc, connection.c_str(), Box(150, 101, 452, 26), heading, Text, DT_RIGHT);
        Label(dc, L"창 종류별 첫 설정", Box(28, 192, 250, 27), heading, Text);
        Label(dc, L"창 선택 → 미리보기 → 영역 지정 → 저장 후 적용", Box(28, 221, 574, 22), body, Muted);
        const auto pen = CreatePen(PS_SOLID, 1, Track); const auto old = SelectObject(dc, pen);
        for (int y : {179, 486}) { MoveToEx(dc, Px(28), Px(y), nullptr); LineTo(dc, Px(604), Px(y)); }
        SelectObject(dc, old); DeleteObject(pen);
        wchar_t value[100]{};
        swprintf_s(value, L"%.1f MiB", static_cast<double>(ram) / 1048576.);
        Meter(dc, 500, L"앱 메모리", value, static_cast<double>(ram) / (128 * 1048576.), RGB(93, 202, 247));
        swprintf_s(value, L"%.1f MiB", static_cast<double>(gpu) / 1048576.);
        Meter(dc, 532, L"그래픽 메모리", gpuKnown ? value : L"장치 해제됨", static_cast<double>(gpu) / (256 * 1048576.), RGB(101, 224, 182));
        swprintf_s(value, L"%zu개", profiles);
        Meter(dc, 564, L"저장된 창 종류", value, static_cast<double>(profiles) / 32., RGB(243, 137, 196));
        Label(dc, L"막대 기준: 앱 128 MiB · 그래픽 256 MiB · 설정 32개 / 1초마다 갱신", Box(28, 597, 576, 22), body, Muted);
        if (!supplied) EndPaint(window, &paint);
    }
    void Button(const DRAWITEMSTRUCT& item) const {
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool primary = item.CtlID == 101;
        auto rect = item.rcItem;
        const auto fill = primary && !disabled ? Yellow : (item.itemState & ODS_SELECTED) ? RGB(70, 70, 91) : RGB(51, 51, 71);
        Rounded(item.hDC, rect, fill);
        wchar_t label[128]{}; GetWindowTextW(item.hwndItem, label, 128);
        Label(item.hDC, label, rect, heading, disabled ? Muted : primary ? Header : Text, DT_CENTER);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            InflateRect(&rect, -Px(4), -Px(4)); SetTextColor(item.hDC, Text); DrawFocusRect(item.hDC, &rect);
        }
    }
};
