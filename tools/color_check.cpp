#include <windows.h>
#include <d3d11.h>
#include <winrt/base.h>
#include <array>
#include <iostream>
#include "../src/mask.h"
#include "../src/palette.h"
#include "vs.h"
#include "ps.h"

int main() {
    try {
        using winrt::check_hresult; using winrt::com_ptr;
        com_ptr<ID3D11Device> device; com_ptr<ID3D11DeviceContext> context;
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
        const std::array<UINT32, 10> source{0xffffffff, 0xff000000, 0xfff0f0f0, 0xfffde500, 0xffff0000, 0xffb2c7d9, 0xffffffff, 0x00000000, 0xff000000, 0xff00ff00};
        std::array<UINT32, 700> tiles{};
        for (size_t y = 0; y < 7; ++y) for (size_t x = 0; x < 100; ++x) tiles[y * 100 + x] = source[x / 10];
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = 100; desc.Height = 7; desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{tiles.data(), 400, 0};
        com_ptr<ID3D11Texture2D> input, output, staging;
        check_hresult(device->CreateTexture2D(&desc, &initial, input.put()));
        desc.BindFlags = D3D11_BIND_RENDER_TARGET; check_hresult(device->CreateTexture2D(&desc, nullptr, output.put()));
        desc.BindFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
        std::array<unsigned char, 10> mask{}; mask[8] = 1;
        D3D11_TEXTURE2D_DESC maskDesc{}; maskDesc.Width = 10; maskDesc.Height = 1; maskDesc.MipLevels = maskDesc.ArraySize = 1;
        maskDesc.Format = DXGI_FORMAT_R8_UINT; maskDesc.SampleDesc.Count = 1; maskDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA maskData{mask.data(), 10, 0}; com_ptr<ID3D11Texture2D> maskTexture;
        check_hresult(device->CreateTexture2D(&maskDesc, &maskData, maskTexture.put()));
        com_ptr<ID3D11ShaderResourceView> mediaView; check_hresult(device->CreateShaderResourceView(maskTexture.get(), nullptr, mediaView.put()));
        com_ptr<ID3D11ShaderResourceView> srv; com_ptr<ID3D11RenderTargetView> rtv;
        check_hresult(device->CreateShaderResourceView(input.get(), nullptr, srv.put()));
        check_hresult(device->CreateRenderTargetView(output.get(), nullptr, rtv.put()));
        com_ptr<ID3D11VertexShader> vertex; com_ptr<ID3D11PixelShader> pixel;
        check_hresult(device->CreateVertexShader(vs_bytes, sizeof(vs_bytes), nullptr, vertex.put()));
        check_hresult(device->CreatePixelShader(ps_bytes, sizeof(ps_bytes), nullptr, pixel.put()));
        D3D11_SAMPLER_DESC sample{}; sample.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        com_ptr<ID3D11SamplerState> sampler; check_hresult(device->CreateSamplerState(&sample, sampler.put()));
        ShaderSettings settings; settings.mode = 3; settings.pixelX = .01f; settings.pixelY = 1.f / 7; settings.exclude = {6.f / 10, 0, 7.f / 10, 1}; settings.mediaWidth = 10; settings.mediaHeight = 1;
        settings.backgroundR = 178 / 255.f; settings.backgroundG = 199 / 255.f; settings.backgroundB = 217 / 255.f; settings.backgroundKnown = 1;
        D3D11_BUFFER_DESC bufferDesc{}; bufferDesc.ByteWidth = sizeof(settings); bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA data{&settings, 0, 0}; com_ptr<ID3D11Buffer> buffer;
        check_hresult(device->CreateBuffer(&bufferDesc, &data, buffer.put()));
        D3D11_VIEWPORT viewport{0, 0, 100, 7, 0, 1}; context->RSSetViewports(1, &viewport);
        auto target = rtv.get(); context->OMSetRenderTargets(1, &target, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.get(), nullptr, 0); context->PSSetShader(pixel.get(), nullptr, 0);
        ID3D11ShaderResourceView* views[]{srv.get(), mediaView.get()}; context->PSSetShaderResources(0, 2, views);
        auto sampleState = sampler.get(); context->PSSetSamplers(0, 1, &sampleState);
        auto constants = buffer.get(); context->PSSetConstantBuffers(0, 1, &constants);
        context->Draw(3, 0); context->CopyResource(staging.get(), output.get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto pixels = reinterpret_cast<const UINT32*>(static_cast<const BYTE*>(mapped.pData) + 3 * mapped.RowPitch);
        const std::array<UINT32, 10> expected{0xff080808, 0xfff2f2f2, 0xff282828, 0xfffde500, 0xffff0000, 0xff080808, 0xff1c1c1c, 0x00000000, 0xff000000, 0xff00ff00};
        const char* names[]{"white_background_matches_mobile", "black_text_matches_mobile", "light_card_matches_mobile", "yellow_preserved", "saturated_color_preserved", "detected_chat_background_matches_mobile", "input_background_matches_mobile", "transparent_corner_stays_transparent", "black_photo_pixel_stays_black", "green_icon_preserved"};
        int failures{};
        for (size_t i = 0; i < expected.size(); ++i) {
            const auto actual = pixels[i * 10 + 5];
            const bool passed = actual == expected[i]; failures += !passed;
            std::cout << "{\"test\":\"" << names[i] << "\",\"result\":\"" << (passed ? "PASS" : "FAIL")
                << "\",\"actual_rgb\":" << (actual & 0xffffff) << ",\"expected_rgb\":" << (expected[i] & 0xffffff) << "}\n";
        }
        context->Unmap(staging.get(), 0); return failures ? 1 : 0;
    } catch (const winrt::hresult_error&) { return 2; }
}
