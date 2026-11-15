#include <windows.h>
#include <exception>
#include <iostream>
#include <sstream>
#include "../src/capture_access.h"

namespace {
int closed{}, released{};
struct ProbeClosable : winrt::implements<ProbeClosable, winrt::Windows::Foundation::IClosable> {
    bool fail;
    explicit ProbeClosable(bool value) : fail(value) {}
    ~ProbeClosable() { ++released; }
    void Close() { if (fail) throw winrt::hresult_error(E_FAIL); ++closed; }
};
}

int main() {
    std::set_terminate([] { std::cout << "{\"test\":\"capture_close_failure_does_not_terminate\",\"result\":\"FAIL\"}\n" << std::flush; ExitProcess(77); });
    winrt::init_apartment();
    std::ostringstream report;
    auto failing = winrt::make<ProbeClosable>(true);
    auto following = winrt::make<ProbeClosable>(false);
    CloseCapture(failing, &report, "session");
    CloseCapture(following, &report, "pool");
    int failed{};
    const auto check = [&](bool pass, const char* name) {
        failed += !pass;
        std::cout << "{\"test\":\"" << name << "\",\"result\":\"" << (pass ? "PASS" : "FAIL") << "\"}\n";
    };
    check(true, "capture_close_failure_does_not_terminate");
    check(closed == 1, "following_capture_is_closed_after_failure");
    check(report.str().find("capture_close_error") != std::string::npos && report.str().find("2147500037") != std::string::npos,
        "capture_close_hresult_is_recorded");
    failing = nullptr; following = nullptr;
    check(released == 2, "failed_and_following_capture_references_are_released");
    winrt::uninit_apartment();
    return failed ? 1 : 0;
}
