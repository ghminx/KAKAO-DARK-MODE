#pragma once
#include <windows.h>
#include <cstdlib>
#include <cwchar>

// 현재 카카오톡 첨부 보기의 날짜 접미사와 컨트롤 부재로 일반 창과 구분
inline bool IsAttachmentViewer(HWND window) {
    wchar_t type[128]{};GetClassNameW(window,type,128);
    if(wcscmp(type,L"EVA_Window_Dblclk")!=0)return false;
    for(auto child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
        DWORD pid{};GetWindowThreadProcessId(child,&pid);
        wchar_t childType[128]{};GetClassNameW(child,childType,128);
        // 이동 준비용 숨김 자식은 카카오톡의 입력·목록 컨트롤로 세지 않음
        if(pid!=GetCurrentProcessId()||wcscmp(childType,L"KakaoDarkSurface")!=0)return false;
    }
    wchar_t title[512]{};const int length=GetWindowTextW(window,title,512);
    if(length<11 || length>=511)return false;
    const auto date=title+length-10;
    if(date[-1]!=L' ' || date[4]!=L'-' || date[7]!=L'-')return false;
    for(int index=0;index<10;++index)
        if(index!=4 && index!=7 && (date[index]<L'0' || date[index]>L'9'))return false;
    const int month=(date[5]-L'0')*10+date[6]-L'0',day=(date[8]-L'0')*10+date[9]-L'0';
    return month>=1 && month<=12 && day>=1 && day<=31;
}

// 이미 어두운 스크롤 날짜 팝업을 텍스트 내용 없이 식별
inline bool IsScrollDateIndicator(HWND window, DWORD pid) {
    wchar_t name[128]{}; GetClassNameW(window,name,128);
    if (wcscmp(name,L"EVA_Window")!=0) return false;
    RECT bounds{}; if(!GetWindowRect(window,&bounds)) return false;
    const int dpi=static_cast<int>(GetDpiForWindow(window));
    const int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    if(width<40*dpi/96 || width>240*dpi/96 || height<16*dpi/96 || height>64*dpi/96) return false;
    struct Search { DWORD pid; RECT popup; int margin; bool found{}; } search{pid,bounds,static_cast<int>(8*dpi/96)};
    EnumWindows([](HWND root,LPARAM value)->BOOL {
        auto& search=*reinterpret_cast<Search*>(value); DWORD owner{}; GetWindowThreadProcessId(root,&owner);
        if(owner!=search.pid) return TRUE;
        EnumChildWindows(root,[](HWND child,LPARAM value)->BOOL {
            auto& search=*reinterpret_cast<Search*>(value); wchar_t type[128]{}; GetClassNameW(child,type,128);
            if(wcscmp(type,L"_EVA_CustomScrollCtrl")!=0 || !IsWindowVisible(child)) return TRUE;
            RECT scroll{}; if(!GetWindowRect(child,&scroll)) return TRUE;
            const auto& p=search.popup;
            if(std::abs(p.left-scroll.right)<=search.margin && p.top>=scroll.top-search.margin && p.bottom<=scroll.bottom+search.margin){search.found=true;return FALSE;}
            return TRUE;
        },value);
        return !search.found;
    },reinterpret_cast<LPARAM>(&search));
    return search.found;
}
