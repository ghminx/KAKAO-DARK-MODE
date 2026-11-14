#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include "mask.h"

struct WindowProfile {
    std::wstring executable;
    std::string windowKey;
    int width{}, height{};
    UINT dpi{};
    NormalizedRect apply, exclude;
};
struct SavedSettings {
    bool automatic{};
    std::vector<WindowProfile> profiles;
};

std::filesystem::path DefaultSettingsPath();
SavedSettings LoadSettings(const std::filesystem::path& path);
void SaveSettings(const std::filesystem::path& path, const SavedSettings& settings);
std::string WindowKey(HWND window);
bool HasPasswordField(HWND window);
bool ResolveProfile(const WindowProfile& profile, int width, int height, UINT dpi, ShaderSettings& settings);
