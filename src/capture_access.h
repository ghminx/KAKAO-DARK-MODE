#pragma once
#include <atomic>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

inline std::atomic<int> BorderlessAccess{-1};
inline std::atomic<long> BorderlessAccessError{};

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
