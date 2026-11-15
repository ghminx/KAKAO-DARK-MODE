#pragma once
#include <atomic>
#include <ostream>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

inline std::atomic<int> BorderlessAccess{-1};
inline std::atomic<long> BorderlessAccessError{};

template<class T>
void CloseCapture(const T& capture, std::ostream* report, const char* stage) noexcept {
    if (!capture) return;
    try { capture.Close(); }
    catch (const winrt::hresult_error& error) {
        // 종료 API 실패가 소멸자 밖으로 전파되어 전체 프로그램을 중단하지 않도록 기록 후 나머지 정리 진행
        if (report) *report << "{\"event\":\"capture_close_error\",\"stage\":\"" << stage
            << "\",\"hresult\":" << static_cast<unsigned long>(error.code()) << "}\n";
    }
}

// 프로세스당 한 번 정식 권한 요청, 대기 중 UI 스레드 차단 방지
inline winrt::fire_and_forget RequestBorderlessAccess() {
    try {
        const auto status = co_await winrt::Windows::Graphics::Capture::GraphicsCaptureAccess::RequestAccessAsync(
            winrt::Windows::Graphics::Capture::GraphicsCaptureAccessKind::Borderless);
        BorderlessAccess.store(static_cast<int>(status));
    } catch (const winrt::hresult_error& error) {
        BorderlessAccessError.store(error.code()); BorderlessAccess.store(-2);
    }
}
