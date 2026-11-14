#include "profile.h"
#include <shlobj.h>
#include <winrt/base.h>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <locale>
#include <cmath>
#include <stdexcept>

namespace {
bool ValidRect(const NormalizedRect& rect) {
    return std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) && std::isfinite(rect.bottom) &&
        rect.left >= 0 && rect.top >= 0 && rect.right <= 1 && rect.bottom <= 1 && rect.right >= rect.left && rect.bottom >= rect.top;
}
void Validate(const WindowProfile& profile) {
    if (profile.executable.empty() || profile.executable.find_first_of(L"\r\n") != std::wstring::npos ||
        profile.windowKey.empty() || profile.windowKey.size() > 80 || profile.width < 1 || profile.width > 16384 ||
        profile.height < 1 || profile.height > 16384 || profile.dpi < 48 || profile.dpi > 768 ||
        !ValidRect(profile.apply) || !profile.apply.Valid() || !ValidRect(profile.exclude))
        throw std::runtime_error("Invalid window profile");
}
void Expect(std::istream& stream, const char* expected) {
    std::string tag;
    if (!(stream >> tag) || tag != expected) throw std::runtime_error("Invalid settings structure");
}
}

std::filesystem::path DefaultSettingsPath() {
    PWSTR directory{};
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory));
    const auto path = std::filesystem::path(directory) / L"WindowShade" / L"settings.txt";
    CoTaskMemFree(directory);
    return path;
}

SavedSettings LoadSettings(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return {};
    if (std::filesystem::file_size(path) > 65536) throw std::runtime_error("Settings too large");
    std::ifstream input(path); input.imbue(std::locale::classic());
    if (!input) throw std::runtime_error("Cannot read settings");
    int version{}, automatic{}, count{};
    Expect(input, "WindowShade"); input >> version;
    Expect(input, "automatic"); input >> automatic;
    Expect(input, "profiles"); input >> count;
    if (!input || version != 1 || (automatic != 0 && automatic != 1) || count < 0 || count > 32)
        throw std::runtime_error("Unsupported settings values");
    SavedSettings settings; settings.automatic = automatic == 1;
    for (int i = 0; i < count; ++i) {
        WindowProfile profile; std::string executable;
        Expect(input, "profile");
        input >> std::quoted(executable) >> std::quoted(profile.windowKey) >> profile.width >> profile.height >> profile.dpi;
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, executable.data(), static_cast<int>(executable.size()), nullptr, 0))
            throw std::runtime_error("Invalid settings UTF-8");
        profile.executable = winrt::to_hstring(executable).c_str();
        Expect(input, "apply"); input >> profile.apply.left >> profile.apply.top >> profile.apply.right >> profile.apply.bottom;
        Expect(input, "exclude"); input >> profile.exclude.left >> profile.exclude.top >> profile.exclude.right >> profile.exclude.bottom;
        if (!input) throw std::runtime_error("Incomplete settings");
        Validate(profile);
        for (const auto& existing : settings.profiles)
            if (!_wcsicmp(existing.executable.c_str(), profile.executable.c_str()) && existing.windowKey == profile.windowKey)
                throw std::runtime_error("Duplicate window profile");
        settings.profiles.push_back(std::move(profile));
    }
    input >> std::ws;
    if (!input.eof() || (settings.automatic && settings.profiles.empty())) throw std::runtime_error("Invalid settings tail");
    return settings;
}

void SaveSettings(const std::filesystem::path& path, const SavedSettings& settings) {
    if (settings.profiles.size() > 32 || (settings.automatic && settings.profiles.empty())) throw std::runtime_error("Invalid profile count");
    for (const auto& profile : settings.profiles) Validate(profile);
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    auto temporary = path; temporary += L".tmp";
    std::ofstream output(temporary, std::ios::trunc); output.imbue(std::locale::classic());
    output << "WindowShade 1\nautomatic " << settings.automatic << "\nprofiles " << settings.profiles.size() << '\n' << std::setprecision(9);
    for (const auto& profile : settings.profiles) {
        output << "profile " << std::quoted(winrt::to_string(profile.executable)) << ' ' << std::quoted(profile.windowKey)
            << ' ' << profile.width << ' ' << profile.height << ' ' << profile.dpi << '\n';
        output << "apply " << profile.apply.left << ' ' << profile.apply.top << ' ' << profile.apply.right << ' ' << profile.apply.bottom << '\n';
        output << "exclude " << profile.exclude.left << ' ' << profile.exclude.top << ' ' << profile.exclude.right << ' ' << profile.exclude.bottom << '\n';
    }
    output.flush();
    if (!output) throw std::runtime_error("Cannot write settings");
    output.close();
    if (std::filesystem::file_size(temporary) > 65536) throw std::runtime_error("Settings too large");
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) winrt::throw_last_error();
}

bool HasPasswordField(HWND window) {
    bool found{};
    EnumChildWindows(window, [](HWND child, LPARAM param) -> BOOL {
        wchar_t name[128]{}; GetClassNameW(child, name, 128);
        if (_wcsicmp(name, L"Edit") == 0 && (GetWindowLongPtrW(child, GWL_STYLE) & ES_PASSWORD)) {
            *reinterpret_cast<bool*>(param) = true; return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

std::string WindowKey(HWND window) {
    wchar_t name[256]{}, title[80]{};
    GetClassNameW(window, name, 256); GetWindowTextW(window, title, 80);
    const bool main = std::wstring(title) == L"카카오톡" || std::wstring(title) == L"KakaoTalk";
    std::vector<std::wstring> children;
    EnumChildWindows(window, [](HWND child, LPARAM param) -> BOOL {
        wchar_t childClass[256]{}; GetClassNameW(child, childClass, 256);
        auto descriptor = std::wstring(childClass) + L":" + std::to_wstring(GetDlgCtrlID(child));
        reinterpret_cast<std::vector<std::wstring>*>(param)->push_back(std::move(descriptor));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&children));
    std::sort(children.begin(), children.end());
    std::wstring structure(name);
    for (const auto& child : children) structure += L"|" + child;
    uint64_t hash = 14695981039346656037ull;
    for (const wchar_t code : structure) { hash ^= static_cast<uint16_t>(code); hash *= 1099511628211ull; }
    std::ostringstream key; key << (main ? "main-" : "window-") << std::hex << hash;
    return key.str();
}

bool ResolveProfile(const WindowProfile& profile, int width, int height, UINT dpi, ShaderSettings& settings) {
    if (width <= 0 || height <= 0 || dpi == 0) return false;
    const float scale = static_cast<float>(dpi) / profile.dpi;
    const auto resolve = [&](NormalizedRect rect) {
        // 우측·하단에 가까운 끝점은 창 끝에, 나머지는 DPI 기준 고정 거리로 정렬
        return NormalizedRect{
            rect.left * profile.width * scale / width,
            rect.top * profile.height * scale / height,
            rect.right >= .9f ? 1.f - (1.f - rect.right) * profile.width * scale / width : rect.right * profile.width * scale / width,
            rect.bottom >= .9f ? 1.f - (1.f - rect.bottom) * profile.height * scale / height : rect.bottom * profile.height * scale / height};
    };
    const auto apply = resolve(profile.apply), exclude = resolve(profile.exclude);
    if (!ValidRect(apply) || !apply.Valid() || !ValidRect(exclude)) return false;
    settings.apply = apply; settings.exclude = exclude; settings.mode = 2; settings.showBounds = 0;
    return true;
}
