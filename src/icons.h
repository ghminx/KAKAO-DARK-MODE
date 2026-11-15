#pragma once
#include <windows.h>
#include <winrt/base.h>
#include "resource.h"

// 공유 캐시 대신 현재 표시 크기의 아이콘만 소유하여 교체 시 반환
struct ResourceIcon {
    HICON value{};
    ResourceIcon() = default;
    ResourceIcon(int resource, int size) {
        value = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource), IMAGE_ICON, size, size, 0));
        if (!value) winrt::throw_last_error();
    }
    ResourceIcon(const ResourceIcon&) = delete;
    ResourceIcon& operator=(const ResourceIcon&) = delete;
    ~ResourceIcon() { if (value) DestroyIcon(value); }
};
