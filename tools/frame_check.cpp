#include <windows.h>
#include <d3d11.h>
#include <winrt/base.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
#include "../src/media_mask.h"
#include "vs.h"
#include "ps.h"

struct Graphics {
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::com_ptr<ID3D11ShaderResourceView> inputView;
    winrt::com_ptr<ID3D11RenderTargetView> outputView;
    int width{}, height{};
};
#include "frame_dump.h"

int wmain(int argc, wchar_t** argv) {
    if (argc != 7 && argc != 9 && argc != 11) return 2;
    try {
        Graphics graphics;
        std::ifstream input(argv[1], std::ios::binary);
        BITMAPFILEHEADER file{}; BITMAPINFOHEADER info{};
        input.read(reinterpret_cast<char*>(&file), sizeof(file)); input.read(reinterpret_cast<char*>(&info), sizeof(info));
        if (!input || file.bfType != 0x4d42 || info.biSize != sizeof(info) || info.biBitCount != 32 || info.biCompression != BI_RGB ||
            info.biWidth <= 0 || info.biWidth > 16384 || info.biHeight >= 0 || info.biHeight < -16384) return 2;
        graphics.width = info.biWidth; graphics.height = -info.biHeight;
        std::vector<UINT32> pixels(size_t(graphics.width) * graphics.height);
        input.seekg(file.bfOffBits); input.read(reinterpret_cast<char*>(pixels.data()), pixels.size() * 4);
        if (!input) return 2;
        const UINT dpi = std::stoul(argv[3]); const float top = std::stof(argv[4]); const auto bg = std::stoul(argv[5], nullptr, 16);
        using winrt::check_hresult; using winrt::com_ptr;
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, graphics.device.put(), nullptr, graphics.context.put()));
        auto device = graphics.device.get(); auto context = graphics.context.get();
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = graphics.width; desc.Height = graphics.height; desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(), desc.Width * 4, 0}; com_ptr<ID3D11Texture2D> source, output;
        check_hresult(device->CreateTexture2D(&desc, &data, source.put()));
        check_hresult(device->CreateShaderResourceView(source.get(), nullptr, graphics.inputView.put()));
        MediaMask media; media.Initialize(device, desc.Width, desc.Height, nullptr);
        ShaderSettings settings; settings.mode = 3; settings.exclude = top > 0 ? NormalizedRect{0, top, 1, 1} : NormalizedRect{};
        if (argc >= 9) settings.apply = {0, std::stof(argv[7]), 1, std::stof(argv[8])};
        if(argc==11){
            const UINT left=std::stoul(argv[9]),right=std::stoul(argv[10]);
            if(left>right || right>=media.width)return 2;
            media.cardSpans.emplace_back(left,right);
        }
        settings.backgroundR = ((bg >> 16) & 255) / 255.f; settings.backgroundG = ((bg >> 8) & 255) / 255.f; settings.backgroundB = (bg & 255) / 255.f;
        settings.backgroundKnown = std::stof(argv[6]);
        const float background[]{settings.backgroundR, settings.backgroundG, settings.backgroundB, settings.backgroundKnown};
        media.Update(context, graphics.inputView.get(), desc.Width, desc.Height, dpi, background, settings.exclude, settings.apply);
        settings.pixelX = 1.f / desc.Width; settings.pixelY = 1.f / desc.Height; settings.mediaWidth = media.width; settings.mediaHeight = media.height; settings.frameBorder = dpi / 96.f;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        check_hresult(device->CreateTexture2D(&desc, nullptr, output.put()));
        check_hresult(device->CreateRenderTargetView(output.get(), nullptr, graphics.outputView.put()));
        com_ptr<ID3D11VertexShader> vertex; com_ptr<ID3D11PixelShader> pixel;
        check_hresult(device->CreateVertexShader(vs_bytes, sizeof(vs_bytes), nullptr, vertex.put()));
        check_hresult(device->CreatePixelShader(ps_bytes, sizeof(ps_bytes), nullptr, pixel.put()));
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth = sizeof(settings); cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA cbData{&settings, 0, 0}; com_ptr<ID3D11Buffer> buffer;
        check_hresult(device->CreateBuffer(&cb, &cbData, buffer.put()));
        D3D11_VIEWPORT viewport{0, 0, float(desc.Width), float(desc.Height), 0, 1}; context->RSSetViewports(1, &viewport);
        auto rtv = graphics.outputView.get(); context->OMSetRenderTargets(1, &rtv, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); context->VSSetShader(vertex.get(), nullptr, 0); context->PSSetShader(pixel.get(), nullptr, 0);
        ID3D11ShaderResourceView* views[]{graphics.inputView.get(), media.maskView.get()}; context->PSSetShaderResources(0, 2, views);
        auto constants = buffer.get(); context->PSSetConstantBuffers(0, 1, &constants); context->Draw(3, 0);
        const std::filesystem::path prefix(argv[2]);
        DumpTexture(graphics, output.get(), prefix.wstring() + L".bmp");
        std::ofstream cells(prefix.wstring() + L".cells", std::ios::binary);
        cells.write(reinterpret_cast<char*>(&media.width), 4); cells.write(reinterpret_cast<char*>(&media.height), 4);
        cells.write(reinterpret_cast<char*>(media.cells.data()), media.cells.size() * 4);
        cells.write(reinterpret_cast<char*>(media.pixels.data()), media.pixels.size());
        std::cout << "{\"photos\":" << media.photos << ",\"cards\":" << media.cards << "}\n";
        return 0;
    } catch (const winrt::hresult_error& error) { std::cerr << "GPU error " << static_cast<unsigned long>(error.code()) << '\n'; return 2; }
      catch (const std::exception&) { return 2; }
}
