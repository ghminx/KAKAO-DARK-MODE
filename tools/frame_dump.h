#pragma once

// 명시적인 시험 요청에서만 해당 창의 GPU 입력·출력을 로컬 파일로 저장
void DumpTexture(Graphics& graphics, ID3D11Resource* resource, const std::filesystem::path& path) {
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(resource->QueryInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    desc.BindFlags = desc.MiscFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> staging;
    winrt::check_hresult(graphics.device->CreateTexture2D(&desc, nullptr, staging.put()));
    graphics.context->CopyResource(staging.get(), texture.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    winrt::check_hresult(graphics.context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const DWORD size = DWORD(graphics.width * graphics.height * 4);
    BITMAPFILEHEADER file{0x4d42, DWORD(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)) + size, 0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)};
    BITMAPINFOHEADER info{sizeof(info), graphics.width, -graphics.height, 1, 32, BI_RGB, size};
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&file), sizeof(file)); output.write(reinterpret_cast<const char*>(&info), sizeof(info));
    for (int y = 0; y < graphics.height; ++y)
        output.write(static_cast<const char*>(mapped.pData) + size_t(y) * mapped.RowPitch, size_t(graphics.width) * 4);
    graphics.context->Unmap(staging.get(), 0);
    if (!output) throw std::runtime_error("Cannot write diagnostic frame");
}

void DumpFrame(Graphics& graphics, const std::filesystem::path& directory, UINT_PTR identity) {
    winrt::com_ptr<ID3D11Resource> resource; graphics.inputView->GetResource(resource.put());
    DumpTexture(graphics, resource.get(), directory / (L"input-" + std::to_wstring(identity) + L".bmp"));
    resource = nullptr; graphics.outputView->GetResource(resource.put());
    DumpTexture(graphics, resource.get(), directory / (L"output-" + std::to_wstring(identity) + L".bmp"));
}
