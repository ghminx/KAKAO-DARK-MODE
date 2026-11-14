#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>
#include <iostream>

int main() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        const auto status = winrt::Windows::Graphics::Capture::GraphicsCaptureAccess::RequestAccessAsync(
            winrt::Windows::Graphics::Capture::GraphicsCaptureAccessKind::Borderless).get();
        std::cout << "{\"borderless_access_status\":" << static_cast<int>(status) << "}\n";
        return status == winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus::Allowed ? 0 : 1;
    } catch (const winrt::hresult_error& error) {
        std::cout << "{\"borderless_access_hresult\":" << static_cast<unsigned long>(error.code()) << "}\n"; return 2;
    }
}
