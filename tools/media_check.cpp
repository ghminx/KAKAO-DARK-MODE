#include <windows.h>
#include <d3d11.h>
#include <winrt/base.h>
#include <iostream>
#include <vector>
#include "../src/media_mask.h"
#include "vs.h"
#include "ps.h"

int main() {
    try {
        using winrt::check_hresult; using winrt::com_ptr;
        constexpr UINT width = 320, allocation = 352, height = 240;
        std::vector<UINT32> source(size_t(allocation) * height, 0xffff00ff);
        for (UINT y = 0; y < height; ++y) for (UINT x = 0; x < width; ++x) source[size_t(y) * allocation + x] = 0xffb2c7d9;
        const auto fill = [&](UINT x, UINT y, UINT w, UINT h, UINT32 color) {
            for (UINT row = y; row < y + h; ++row) std::fill(source.begin() + size_t(row) * allocation + x, source.begin() + size_t(row) * allocation + x + w, color);
        };
        fill(20, 80, 90, 90, 0xff000000);
        fill(20, 100, 1, 1, 0xff59636c);
        fill(20, 32, 60, 40, 0xff8dc0ee); fill(35, 40, 15, 20, 0xffcccccc);
        fill(150, 80, 160, 58, 0xffffffff);
        fill(160, 91, 70, 2, 0xff000000); fill(160, 106, 55, 2, 0xff777777);
        fill(278, 94, 22, 24, 0xff00aa44);
        for (UINT y = 178; y < 223; ++y) for (UINT x = 20; x < 110; ++x)
            source[size_t(y) * allocation + x] = (x / 8 + y / 8) % 2 ? 0xffffffff : 0xff000000;
        fill(130, 20, 170, 20, 0xffffffff);
        fill(169, 24, 2, 12, 0xff000000); fill(171, 24, 1, 12, 0xff808080);
        fill(193, 24, 2, 12, 0xff000000); fill(195, 24, 1, 12, 0xff804020);
        source[0] = 0;
        com_ptr<ID3D11Device> device; com_ptr<ID3D11DeviceContext> context;
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = allocation; desc.Height = height; desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{source.data(), allocation * 4, 0}; com_ptr<ID3D11Texture2D> input, output, staging;
        check_hresult(device->CreateTexture2D(&desc, &data, input.put()));
        com_ptr<ID3D11ShaderResourceView> view; check_hresult(device->CreateShaderResourceView(input.get(), nullptr, view.put()));
        MediaMask mask; mask.Initialize(device.get(), width, height, nullptr);
        const float background[]{178 / 255.f, 199 / 255.f, 217 / 255.f, 1};
        mask.Update(context.get(), view.get(), width, height, 96, background, {0, .95f, 1, 1});
        desc.Width = width; desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        check_hresult(device->CreateTexture2D(&desc, nullptr, output.put()));
        com_ptr<ID3D11RenderTargetView> target; check_hresult(device->CreateRenderTargetView(output.get(), nullptr, target.put()));
        desc.BindFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
        com_ptr<ID3D11VertexShader> vs; com_ptr<ID3D11PixelShader> ps;
        check_hresult(device->CreateVertexShader(vs_bytes, sizeof(vs_bytes), nullptr, vs.put()));
        check_hresult(device->CreatePixelShader(ps_bytes, sizeof(ps_bytes), nullptr, ps.put()));
        ShaderSettings settings; settings.mode = 3; settings.pixelX = 1.f / width; settings.pixelY = 1.f / height;
        settings.backgroundR = background[0]; settings.backgroundG = background[1]; settings.backgroundB = background[2]; settings.backgroundKnown = 1;
        settings.mediaWidth = mask.width; settings.mediaHeight = mask.height; settings.exclude = {0, .95f, 1, 1}; settings.frameBorder = 1;
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth = sizeof(settings); cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA cbData{&settings, 0, 0}; com_ptr<ID3D11Buffer> buffer;
        check_hresult(device->CreateBuffer(&cb, &cbData, buffer.put()));
        D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1}; context->RSSetViewports(1, &viewport);
        auto rtv = target.get(); context->OMSetRenderTargets(1, &rtv, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); context->VSSetShader(vs.get(), nullptr, 0); context->PSSetShader(ps.get(), nullptr, 0);
        ID3D11ShaderResourceView* views[]{view.get(), mask.maskView.get()}; context->PSSetShaderResources(0, 2, views);
        auto constants = buffer.get(); context->PSSetConstantBuffers(0, 1, &constants); context->Draw(3, 0);
        context->CopyResource(staging.get(), output.get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto pixel = [&](UINT x, UINT y) { return reinterpret_cast<const UINT32*>(static_cast<const BYTE*>(mapped.pData) + size_t(y) * mapped.RowPitch)[x]; };
        int failed{};
        const auto check = [&](bool passed, const char* name) {
            failed += !passed; std::cout << "{\"test\":\"" << name << "\",\"result\":\"" << (passed ? "PASS" : "FAIL") << "\"}\n";
        };
        check(mask.photos >= 2 && mask.cards == 1, "automatic_photo_and_file_card_classification");
        bool identical = true;
        for (UINT y = 82; y < 168; ++y) for (UINT x = 22; x < 108; ++x) identical &= pixel(x, y) == source[size_t(y) * allocation + x];
        for (UINT y = 180; y < 221; ++y) for (UINT x = 22; x < 108; ++x) identical &= pixel(x, y) == source[size_t(y) * allocation + x];
        check(identical, "black_white_photo_pixels_preserved_without_manual_mask");
        check(pixel(20, 100) == 0xff040404, "photo_edge_background_blend_recomposited_on_dark");
        check(pixel(40, 50) == source[size_t(50) * allocation + 40], "header_profile_picture_neutral_pixels_preserved");
        check(pixel(200, 120) == 0xff282828, "file_card_surface_is_mobile_gray");
        check(pixel(289, 105) == 0xff00aa44, "file_type_icon_original_color_preserved");
        check(pixel(200, 91) == 0xfff2f2f2, "file_card_text_is_readable");
        check(pixel(0, 0) == 0, "transparent_corner_not_turned_into_white_border");
        check(pixel(width - 1, 120) == 0xff080808, "outer_frame_is_dark");
        const auto aa = pixel(171, 30); const auto value = aa & 255;
        check((aa & 0xffffff) == value * 0x010101 && value >= 124 && value <= 126, "glyph_edge_coverage_without_bright_halo");
        const auto colored = pixel(195, 30) & 0xffffff;
        check((colored & 255) == ((colored >> 8) & 255) && (colored & 255) == ((colored >> 16) & 255), "clear_type_color_fringe_neutralized");
        check(pixel(2, 150) == 0xff080808 && pixel(318, 150) == 0xff080808, "padded_capture_texture_uses_content_pixel_coordinates");
        context->Unmap(staging.get(), 0);
        for (UINT y = 80; y < 138; ++y) std::reverse(source.begin() + size_t(y) * allocation + 150, source.begin() + size_t(y) * allocation + 310);
        views[0] = views[1] = nullptr; context->PSSetShaderResources(0, 2, views);
        context->UpdateSubresource(input.get(), 0, nullptr, source.data(), allocation * 4, 0);
        mask.Update(context.get(), view.get(), width, height, 96, background, {0, .95f, 1, 1});
        views[0] = view.get(); views[1] = mask.maskView.get(); context->PSSetShaderResources(0, 2, views);
        context->Draw(3, 0); context->CopyResource(staging.get(), output.get());
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        check(mask.cards == 1 && pixel(250, 120) == 0xff282828, "file_card_with_left_icon_is_also_gray");
        context->Unmap(staging.get(), 0);
        // 선택된 목록 행의 단색 배경이 사진과 연결되는 사례 재현
        fill(0, 70, width, 110, 0xffdddddd); fill(20, 80, 90, 90, 0xff000000);
        for (UINT x = 150; x < 230; x += 10) fill(x, 90, 3, 60, 0xff000000);
        fill(150, 90, 80, 3, 0xff000000); fill(150, 120, 80, 3, 0xff000000); fill(150, 147, 80, 3, 0xff000000);
        views[0] = views[1] = nullptr; context->PSSetShaderResources(0, 2, views);
        context->UpdateSubresource(input.get(), 0, nullptr, source.data(), allocation * 4, 0);
        mask.Update(context.get(), view.get(), width, height, 96, background, {});
        settings.exclude = {}; context->UpdateSubresource(buffer.get(), 0, nullptr, &settings, 0, 0);
        views[0] = view.get(); views[1] = mask.maskView.get(); context->PSSetShaderResources(0, 2, views);
        context->Draw(3, 0); context->CopyResource(staging.get(), output.get());
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        check(pixel(65, 125) == 0xff000000, "black_photo_in_selected_list_row_preserved");
        check(pixel(19, 125) == pixel(5, 125), "photo_boundary_matches_surrounding_surface");
        check(pixel(155, 100) == pixel(5, 100), "connected_text_strokes_do_not_preserve_a_light_rectangle");
        context->Unmap(staging.get(), 0);
        // 흰 바탕 전용 시험에서 누락된 파란 바탕의 ClearType 가장자리 재현
        fill(130, 20, 170, 20, 0xffb2c7d9);
        fill(169, 24, 2, 12, 0xff000000); fill(171, 24, 1, 12, 0xff804020);
        views[0] = views[1] = nullptr; context->PSSetShaderResources(0, 2, views);
        context->UpdateSubresource(input.get(), 0, nullptr, source.data(), allocation * 4, 0);
        mask.Update(context.get(), view.get(), width, height, 96, background, {});
        views[0] = view.get(); views[1] = mask.maskView.get(); context->PSSetShaderResources(0, 2, views);
        context->Draw(3, 0); context->CopyResource(staging.get(), output.get());
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto blueEdge = pixel(171, 30) & 0xffffff;
        check((blueEdge & 255) == ((blueEdge >> 8) & 255) && (blueEdge & 255) == ((blueEdge >> 16) & 255), "clear_type_on_colored_background_is_neutral");
        context->Unmap(staging.get(), 0);
        fill(130, 20, 170, 20, 0xffffffff);
        fill(170, 24, 1, 12, 0xffa67676); fill(171, 24, 1, 12, 0xff76a6d4);
        views[0] = views[1] = nullptr; context->PSSetShaderResources(0, 2, views);
        context->UpdateSubresource(input.get(), 0, nullptr, source.data(), allocation * 4, 0);
        views[0] = view.get(); views[1] = mask.maskView.get(); context->PSSetShaderResources(0, 2, views);
        context->Draw(3, 0); context->CopyResource(staging.get(), output.get());
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto grayEdge = pixel(171, 30) & 0xffffff;
        check((grayEdge & 255) == ((grayEdge >> 8) & 255) && (grayEdge & 255) == ((grayEdge >> 16) & 255), "clear_type_gray_text_without_black_core_is_neutral");
        context->Unmap(staging.get(), 0); return failed ? 1 : 0;
    } catch (const winrt::hresult_error& error) { std::cerr << "GPU test error " << static_cast<unsigned long>(error.code()) << '\n'; return 2; }
}
