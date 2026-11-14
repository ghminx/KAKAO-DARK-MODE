#pragma once
#include <d3d11.h>
#include <winrt/base.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include "mask.h"
#include "media.h"

// RGB 영상 대신 셀별 배경·밝기·색 유무만 읽는 보수적 미디어 영역 판별
struct MediaMask {
    winrt::com_ptr<ID3D11ComputeShader> compute;
    winrt::com_ptr<ID3D11Buffer> constants;
    winrt::com_ptr<ID3D11Texture2D> flagTexture, staging, maskTexture;
    winrt::com_ptr<ID3D11UnorderedAccessView> flagView;
    winrt::com_ptr<ID3D11ShaderResourceView> maskView;
    UINT width{}, height{}, photos{}, cards{};
    std::vector<uint32_t> cells, queue;
    std::vector<uint8_t> visited, pixels;
    struct Parameters { UINT sourceWidth, sourceHeight, gridWidth, gridHeight; float background[4]; float region[4]; };

    void Initialize(ID3D11Device* device, UINT sourceWidth, UINT sourceHeight, const MediaMask* shared) {
        width = std::min(192u, sourceWidth); height = std::min(192u, sourceHeight);
        if (shared) { compute = shared->compute; constants = shared->constants; }
        else {
            winrt::check_hresult(device->CreateComputeShader(media_bytes, sizeof(media_bytes), nullptr, compute.put()));
            D3D11_BUFFER_DESC buffer{}; buffer.ByteWidth = sizeof(Parameters); buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            winrt::check_hresult(device->CreateBuffer(&buffer, nullptr, constants.put()));
        }
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = width; desc.Height = height; desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32_UINT; desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, flagTexture.put()));
        winrt::check_hresult(device->CreateUnorderedAccessView(flagTexture.get(), nullptr, flagView.put()));
        desc.BindFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
        desc.Format = DXGI_FORMAT_R8_UINT; desc.Usage = D3D11_USAGE_DEFAULT; desc.CPUAccessFlags = 0; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, maskTexture.put()));
        winrt::check_hresult(device->CreateShaderResourceView(maskTexture.get(), nullptr, maskView.put()));
        cells.resize(size_t(width) * height); pixels.resize(cells.size()); visited.resize(cells.size()); queue.reserve(cells.size());
    }
    void Classify(UINT sourceWidth, UINT sourceHeight, UINT dpi, bool chat) {
        std::fill(pixels.begin(), pixels.end(), uint8_t{}); std::fill(visited.begin(), visited.end(), uint8_t{}); photos = cards = 0;
        const float sx = static_cast<float>(sourceWidth) / width, sy = static_cast<float>(sourceHeight) / height;
        const float minimum = dpi * 32.f / 96;
        for (UINT start = 0; start < cells.size(); ++start) {
            if (visited[start] || !(cells[start] & 1)) continue;
            queue.clear(); queue.push_back(start); visited[start] = 1;
            UINT left = start % width, right = left, top = start / width, bottom = top;
            std::array<UINT, 192> rowLeft, rowRight{}; rowLeft.fill(width);
            UINT whites{}, colors{}, colorLeft = width, colorRight{}, colorTop = height, colorBottom{};
            for (size_t index = 0; index < queue.size(); ++index) {
                const auto cell = queue[index], x = cell % width, y = cell / width;
                left = std::min(left, x); right = std::max(right, x); top = std::min(top, y); bottom = std::max(bottom, y);
                rowLeft[y] = std::min(rowLeft[y], x); rowRight[y] = std::max(rowRight[y], x);
                whites += (cells[cell] & 2) != 0;
                if (cells[cell] & 8) { ++colors; colorLeft = std::min(colorLeft, x); colorRight = std::max(colorRight, x); colorTop = std::min(colorTop, y); colorBottom = std::max(colorBottom, y); }
                const auto visit = [&](UINT next) { if (!visited[next] && (cells[next] & 1)) { visited[next] = 1; queue.push_back(next); } };
                if (x) visit(cell - 1); if (x + 1 < width) visit(cell + 1);
                if (y) visit(cell - width); if (y + 1 < height) visit(cell + width);
            }
            const UINT bw = right - left + 1, bh = bottom - top + 1;
            const float pixelWidth = bw * sx, pixelHeight = bh * sy;
            UINT solidDark{};
            for (UINT y = top; y <= bottom; ++y) for (UINT x = left; x <= right; ++x) solidDark += (cells[size_t(y) * width + x] & 16) != 0;
            UINT edge{};
            for (const auto cell : queue) edge += cell % width == left || cell % width == right || cell / width == top || cell / width == bottom;
            if (pixelWidth < minimum || pixelHeight < minimum ||
                (queue.size() < size_t(bw) * bh * .4f && edge < (2 * bw + 2 * bh - 4) * .6f)) continue;
            // 창 전체 선택 배경이나 가느다란 구분선은 사진으로 취급하지 않는 제한
            if ((!chat && (bw > width * .8f || pixelWidth > pixelHeight * 2 || pixelHeight > pixelWidth * 2.5f)) ||
                pixelWidth > pixelHeight * 7 || pixelHeight > pixelWidth * 15) continue;
            // 성긴 글자 묶음을 사진으로 보호하지 않는 면적 조건
            if (!chat && queue.size() < size_t(bw) * bh * .78f && solidDark < bw * bh * .65f) continue;
            uint8_t kind = 1;
            const float whiteRatio = static_cast<float>(whites) / queue.size();
            if (chat && pixelWidth > pixelHeight * 2.2f && pixelHeight <= dpi * 150.f / 96 && whiteRatio > .72f && colors >= 3 &&
                (colorLeft >= left + bw * .65f || colorRight <= left + bw * .35f) && colorRight - colorLeft + 1 <= bw * .3f &&
                colorTop > top && colorBottom < bottom) kind = 2;
            if (kind == 1) ++photos; else ++cards;
            for (UINT y = top; y <= bottom; ++y) {
                if (rowLeft[y] < width) std::fill(pixels.begin() + size_t(y) * width + rowLeft[y], pixels.begin() + size_t(y) * width + rowRight[y] + 1, kind);
            }
        }
        for (UINT y = 0; y < height; ++y) for (UINT x = 0; x < width; ++x) {
            const auto i = size_t(y) * width + x;
            if (pixels[i] != 1) continue;
            for (UINT radius = 1; radius <= (chat ? 1u : 2u); ++radius) {
                if (x < radius || y < radius || x + radius >= width || y + radius >= height ||
                    !pixels[i - radius] || !pixels[i + radius] || !pixels[i - size_t(radius) * width] || !pixels[i + size_t(radius) * width]) { pixels[i] = 3; break; }
            }
        }
    }
    void Update(ID3D11DeviceContext* context, ID3D11ShaderResourceView* source, UINT sourceWidth, UINT sourceHeight, UINT dpi,
        const float* background, const NormalizedRect& input) {
        const bool chat = input.Valid();
        Parameters params{sourceWidth, sourceHeight, width, height, {background[0], background[1], background[2], background[3]},
            {chat ? 1.f : 0.f, chat ? std::min(input.top, dpi * 32.f / 96 / sourceHeight) : 0, 1, chat ? input.top : 1}};
        if (background[3] == 0) params.background[0] = params.background[1] = params.background[2] = 1;
        context->UpdateSubresource(constants.get(), 0, nullptr, &params, 0, 0);
        context->CSSetShader(compute.get(), nullptr, 0);
        auto buffer = constants.get(); context->CSSetConstantBuffers(0, 1, &buffer);
        context->CSSetShaderResources(0, 1, &source);
        auto output = flagView.get(); context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
        context->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
        output = nullptr; source = nullptr;
        context->CSSetUnorderedAccessViews(0, 1, &output, nullptr); context->CSSetShaderResources(0, 1, &source);
        context->CopyResource(staging.get(), flagTexture.get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        for (UINT y = 0; y < height; ++y) std::memcpy(cells.data() + size_t(y) * width, static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch, size_t(width) * sizeof(uint32_t));
        context->Unmap(staging.get(), 0);
        Classify(sourceWidth, sourceHeight, dpi, chat);
        context->UpdateSubresource(maskTexture.get(), 0, nullptr, pixels.data(), width, 0);
    }
};
