#pragma once
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include "palette.h"
#include "icons.h"

// 캡처 장치와 무관한 GDI 자원만 유지하는 설정 창 테마
struct Dashboard {
    static constexpr COLORREF Background = RGB(KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND, KAKAO_DARK_BACKGROUND), Header = Background;
    static constexpr COLORREF Text = RGB(KAKAO_DARK_TEXT, KAKAO_DARK_TEXT, KAKAO_DARK_TEXT), Muted = RGB(KAKAO_DARK_MUTED, KAKAO_DARK_MUTED, KAKAO_DARK_MUTED);
    static constexpr COLORREF Yellow = RGB(KAKAO_DARK_YELLOW_R, KAKAO_DARK_YELLOW_G, KAKAO_DARK_YELLOW_B);
    UINT dpi{96};
    HFONT body{}, heading{}, title{};
    ResourceIcon logo;
    float switchPosition{}, switchFrom{}, switchTarget{};
    ULONGLONG switchStarted{};
    bool switchInitialized{};
    static constexpr UINT_PTR SwitchTimer=0x4B44;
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
        ResourceIcon next(IDI_KAKAO_HEADER, Px(32));
        std::swap(logo.value, next.value);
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
        DrawIconEx(dc, Px(28), Px(21), logo.value, Px(32), Px(32), 0, nullptr, DI_NORMAL);
        Label(dc, L"KAKAO DARK", Box(72, 17, 320, 40), title, Text);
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
    void StartupSwitch(HWND window, HDC dc) const {
        RECT client{}; GetClientRect(window, &client); FillRect(dc, &client, background);
        const bool checked = SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const bool enabled = IsWindowEnabled(window) != FALSE;
        RECT track{client.right-Px(47), (client.bottom-Px(24))/2, client.right-Px(3), (client.bottom+Px(24))/2};
        RECT label{0,0,track.left-Px(48),client.bottom};
        wchar_t text[128]{}; GetWindowTextW(window,text,128);
        Label(dc,text,label,body,enabled ? Text : Muted);
        Label(dc,checked ? L"켬" : L"끔",{track.left-Px(38),0,track.left-Px(8),client.bottom},body,Muted,DT_RIGHT);
        const float position=switchInitialized ? switchPosition : checked ? 1.f : 0.f;
        const auto blend=[position](COLORREF from,COLORREF to) {
            return RGB(int(GetRValue(from)+(int(GetRValue(to))-GetRValue(from))*position),
                int(GetGValue(from)+(int(GetGValue(to))-GetGValue(from))*position),
                int(GetBValue(from)+(int(GetBValue(to))-GetBValue(from))*position));
        };
        Rounded(dc,track,enabled ? blend(RGB(64,64,64),Yellow) : RGB(64,64,64),24);
        const int knobLeft=track.left+Px(3)+int(Px(20)*position+.5f);
        Rounded(dc,{knobLeft,track.top+Px(3),knobLeft+Px(18),track.top+Px(21)},enabled ? blend(Text,Background) : Text,18);
        if (GetFocus()==window && !(SendMessageW(window,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) {
            RECT focus=track; InflateRect(&focus,Px(2),Px(2));
            const auto pen=CreatePen(PS_SOLID,Px(1),Muted);
            const auto oldPen=SelectObject(dc,pen),oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
            RoundRect(dc,focus.left,focus.top,focus.right,focus.bottom,Px(28),Px(28));
            SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(pen);
        }
    }
    void AdvanceSwitch() {
        const float time=std::min(float(GetTickCount64()-switchStarted)/160.f,1.f);
        const float remaining=1.f-time;
        switchPosition=switchFrom+(switchTarget-switchFrom)*(1.f-remaining*remaining*remaining);
    }
    void UpdateSwitch(HWND window) {
        const float next=SendMessageW(window,BM_GETCHECK,0,0)==BST_CHECKED ? 1.f : 0.f;
        if (!switchInitialized) { switchPosition=switchFrom=switchTarget=next;switchInitialized=true;return; }
        if (next==switchTarget) return;
        AdvanceSwitch();switchFrom=switchPosition;switchTarget=next;switchStarted=GetTickCount64();
        BOOL animate=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
        // Windows 애니메이션 설정 존중 및 전환 중에만 짧은 타이머 사용
        if (!animate || !IsWindowVisible(window) || !SetTimer(window,SwitchTimer,16,nullptr)) {
            switchFrom=switchPosition=switchTarget;KillTimer(window,SwitchTimer);
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    static LRESULT CALLBACK SwitchProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data) {
        auto& theme=*reinterpret_cast<Dashboard*>(data);
        if (message==WM_PAINT) {
            PAINTSTRUCT paint{}; const auto dc=BeginPaint(window,&paint);
            theme.StartupSwitch(window,dc); EndPaint(window,&paint); return 0;
        }
        if (message==WM_PRINTCLIENT) { theme.StartupSwitch(window,reinterpret_cast<HDC>(wparam)); return 0; }
        if (message==WM_ERASEBKGND) return 1;
        if (message==WM_TIMER && wparam==SwitchTimer) {
            theme.AdvanceSwitch();
            if (GetTickCount64()-theme.switchStarted>=160) { theme.switchPosition=theme.switchTarget;KillTimer(window,SwitchTimer); }
            RECT dirty{};GetClientRect(window,&dirty);dirty.left=dirty.right-theme.Px(50);
            InvalidateRect(window,&dirty,FALSE);return 0;
        }
        if (message==WM_NCDESTROY) { KillTimer(window,SwitchTimer);RemoveWindowSubclass(window,SwitchProcedure,id); }
        // 입력·키보드·접근성 상태는 표준 자동 체크 컨트롤에 위임
        const auto result=DefSubclassProc(window,message,wparam,lparam);
        if (message==BM_SETCHECK || message==WM_LBUTTONUP || message==WM_KEYUP) theme.UpdateSwitch(window);
        if (message==BM_SETCHECK || message==BM_SETSTATE || message==WM_ENABLE || message==WM_SETFOCUS || message==WM_KILLFOCUS || message==WM_UPDATEUISTATE)
            InvalidateRect(window,nullptr,FALSE);
        return result;
    }
};
