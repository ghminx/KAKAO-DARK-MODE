#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include "palette.h"

// 캡처 장치와 무관한 GDI 자원만 유지하는 설정 창 테마
struct Dashboard {
    static constexpr COLORREF Background = RGB(KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND), Header = Background;
    static constexpr COLORREF Text = RGB(KAKAO_DARK_TEXT, KAKAO_DARK_TEXT, KAKAO_DARK_TEXT), Muted = RGB(KAKAO_DARK_MUTED, KAKAO_DARK_MUTED, KAKAO_DARK_MUTED);
    static constexpr COLORREF Yellow = RGB(KAKAO_DARK_YELLOW_R, KAKAO_DARK_YELLOW_G, KAKAO_DARK_YELLOW_B);
    UINT dpi{96};
    HFONT body{}, heading{}, title{};
    HBRUSH background{CreateSolidBrush(Background)}, field{CreateSolidBrush(Header)};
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
    void Paint(HWND window, HDC supplied = nullptr) const {
        PAINTSTRUCT paint{}; const auto dc = supplied ? supplied : BeginPaint(window, &paint);
        RECT client{}; GetClientRect(window, &client); FillRect(dc, &client, background);
        const auto top = RECT{0, 0, client.right, Px(86)}; FillRect(dc, &top, field);
        Rounded(dc, Box(28, 25, 9, 29), Yellow, 4);
        Label(dc, L"KAKAO DARK", Box(49, 17, 350, 40), title, Text);
        Label(dc, L"카카오톡에 자동으로 적용합니다", Box(28, 57, 360, 21), body, Muted);
        if (!supplied) EndPaint(window, &paint);
    }
    void Button(const DRAWITEMSTRUCT& item) const {
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool primary = item.CtlID == 101 || item.CtlID == 201;
        auto rect = item.rcItem;
        const auto fill = primary && !disabled ? Yellow : (item.itemState & ODS_SELECTED) ? RGB(57, 57, 57) : RGB(KAKAO_DARK_CARD, KAKAO_DARK_CARD, KAKAO_DARK_CARD);
        Rounded(item.hDC, rect, fill);
        wchar_t label[128]{}; GetWindowTextW(item.hwndItem, label, 128);
        Label(item.hDC, label, rect, heading, disabled ? Muted : primary ? Header : Text, DT_CENTER);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            InflateRect(&rect, -Px(4), -Px(4)); SetTextColor(item.hDC, Text); DrawFocusRect(item.hDC, &rect);
        }
    }
};
