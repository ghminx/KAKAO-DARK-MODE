#pragma once
#include <algorithm>
#include <cstdint>

struct NormalizedRect {
    float left{}, top{}, right{}, bottom{};
    bool Valid() const { return right > left && bottom > top; }
};

struct ShaderSettings {
    uint32_t mode{2};
    uint32_t showBounds{};
    float pixelX{}, pixelY{};
    NormalizedRect apply{0, 0, 1, 1};
    NormalizedRect exclude{0, 0, .15f, 1}; // mode 2의 보호 영역 또는 mode 3의 자동 입력창 영역
    float backgroundR{}, backgroundG{}, backgroundB{}, backgroundKnown{};
    uint32_t mediaWidth{}, mediaHeight{};
    float frameBorder{}, reserved{};
};
static_assert(sizeof(ShaderSettings) == 80);

inline NormalizedRect SelectionRect(int x1, int y1, int x2, int y2, int width, int height) {
    const auto x = [width](int value) { return std::clamp(static_cast<float>(value) / width, 0.f, 1.f); };
    const auto y = [height](int value) { return std::clamp(static_cast<float>(value) / height, 0.f, 1.f); };
    return {x(std::min(x1, x2)), y(std::min(y1, y2)), x(std::max(x1, x2)), y(std::max(y1, y2))};
}
