#include <iostream>
#include "../src/poc.cpp"

namespace {
AutomaticApp* observing{};
int callbacks{};
bool checkRelease{}, releaseStateValid{true};

LRESULT CALLBACK LifecycleWindow(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    if(message==WM_SHOWWINDOW && !wparam && observing) {
        ++callbacks;
        if(checkRelease && observing->targets.front()->shown) releaseStateValid=false;
        // 창 정리 중 다시 들어오는 실제 Win32 위치 갱신 경로 재현
        observing->AlignPositions();
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
void Check(bool pass,const char* name) {
    std::cout<<"{\"test\":\""<<name<<"\",\"result\":\""<<(pass?"PASS":"FAIL")<<"\"}\n"<<std::flush;
    if(!pass)throw std::runtime_error(name);
}
}

int wmain() {
    AddVectoredExceptionHandler(1,[](EXCEPTION_POINTERS* error)->LONG {
        if(error->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION) {
            std::fputs("{\"test\":\"retiring_target_keeps_list_valid_during_window_callbacks\",\"result\":\"FAIL\"}\n",stdout);
            std::fflush(stdout);ExitProcess(77);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    });
    try {
        Options options;options.multiProbe=true;options.settingsPath=L"measurements/lifecycle.settings";
        AutomaticApp app(options);
        WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=LifecycleWindow;cls.lpszClassName=L"WindowShadeLifecycle";
        if(!RegisterClassW(&cls))winrt::throw_last_error();
        HWND sources[2]{};
        for(int index=0;index<2;++index) {
            const auto create=[&] { return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"Synthetic lifecycle only",WS_POPUP|WS_VISIBLE,-30000+index*100,-30000,80,80,nullptr,nullptr,cls.hInstance,nullptr); };
            auto target=std::make_unique<AutomaticApp::Target>();
            target->source=sources[index]=create();target->surface=create();
            if(!target->source || !target->surface)winrt::throw_last_error();
            target->pid=GetCurrentProcessId();target->process.value=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,target->pid);
            target->seen=target->ready=target->shown=true;
            GetWindowRect(target->source,&target->windowBounds);target->bounds=target->windowBounds;
            app.targets.push_back(std::move(target));
        }
        ShowWindow(sources[0],SW_HIDE);observing=&app;
        app.Discover();
        Check(callbacks>0 && app.targets.size()==1 && app.targets.front()->source==sources[1],
            "retiring_target_keeps_list_valid_during_window_callbacks");
        checkRelease=true;app.targets.front()->Release();
        Check(releaseStateValid && !app.targets.front()->shown,"release_hides_state_before_window_callbacks");
        observing=nullptr;app.targets.clear();for(auto source:sources)DestroyWindow(source);
        return 0;
    }catch(const std::exception&) { return 1; }
    catch(const winrt::hresult_error&) { return 2; }
}
