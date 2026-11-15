#pragma once
#include <d3d11.h>
#include <winrt/base.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <utility>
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
    std::vector<std::pair<UINT, UINT>> cardSpans;
    std::vector<std::array<UINT, 4>> clippedCards;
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
    void ProtectThumbnail(UINT left, UINT top, UINT right, UINT bottom, float sx, float sy, UINT dpi,
        bool clipped, const NormalizedRect& content) {
        UINT imageLeft=right, imageRight{}, imageTop=bottom, imageBottom{}, details{};
        const UINT searchBottom=clipped ? std::min(bottom,top+UINT(dpi*80.f/96/sy)) : top+UINT((bottom-top+1)*.62f);
        for(UINT y=top; y<=searchBottom; ++y) for(UINT x=left+UINT((right-left+1)*.7f);x<=right;++x) {
            const auto value=cells[size_t(y)*width+x];
            if(!(value&(4|8|64))) continue;
            imageLeft=std::min(imageLeft,x);imageRight=std::max(imageRight,x);
            imageTop=std::min(imageTop,y);imageBottom=std::max(imageBottom,y);
            details+=(value&512)!=0;
        }
        if(imageRight<imageLeft || imageBottom<imageTop || details<6 ||
            (imageRight-imageLeft+1)*sx<dpi*40.f/96 || (imageBottom-imageTop+1)*sy<dpi*(clipped?4.f:36.f)/96) return;
        const UINT expectedHeight=UINT(std::ceil((imageRight-imageLeft+1)*sx/sy));
        if(clipped && content.Valid() && imageBottom-imageTop+1<expectedHeight*.9f) {
            if(top<=content.top*height+1.5f) imageTop=UINT(std::max(int(top),int(imageBottom+1)-int(expectedHeight)));
            if(bottom+1>=content.bottom*height-1.5f) imageBottom=std::min(bottom,imageTop+expectedHeight-1);
        }
        // 카드 배경과 별개인 미리보기의 흰색·검은색을 함께 보존
        for(UINT y=imageTop;y<=imageBottom;++y) for(UINT x=imageLeft;x<=imageRight;++x) pixels[size_t(y)*width+x]=6;
        ++photos;
    }
    void Classify(UINT sourceWidth, UINT sourceHeight, UINT dpi, bool chat, const NormalizedRect& content) {
        std::fill(pixels.begin(), pixels.end(), uint8_t{}); std::fill(visited.begin(), visited.end(), uint8_t{}); photos = cards = 0;
        clippedCards.clear();
        if (!chat) cardSpans.clear();
        const float sx = static_cast<float>(sourceWidth) / width, sy = static_cast<float>(sourceHeight) / height;
        const float minimum = dpi * 32.f / 96;
        for (UINT start = 0; start < cells.size(); ++start) {
            if (visited[start] || !(cells[start] & 1)) continue;
            queue.clear(); queue.push_back(start); visited[start] = 1;
            UINT left = start % width, right = left, top = start / width, bottom = top;
            std::array<UINT, 192> rowLeft, rowRight{}; rowLeft.fill(width);
            UINT whites{}, colors{}, tints{}, colorLeft = width, colorRight{}, colorTop = height, colorBottom{};
            for (size_t index = 0; index < queue.size(); ++index) {
                const auto cell = queue[index], x = cell % width, y = cell / width;
                left = std::min(left, x); right = std::max(right, x); top = std::min(top, y); bottom = std::max(bottom, y);
                rowLeft[y] = std::min(rowLeft[y], x); rowRight[y] = std::max(rowRight[y], x);
                whites += (cells[cell] & 2) != 0;
                tints += (cells[cell] & 256) != 0;
                if (cells[cell] & 8) { ++colors; colorLeft = std::min(colorLeft, x); colorRight = std::max(colorRight, x); colorTop = std::min(colorTop, y); colorBottom = std::max(colorBottom, y); }
                const auto visit = [&](UINT next) { if (!visited[next] && (cells[next] & 1)) { visited[next] = 1; queue.push_back(next); } };
                if (x) visit(cell - 1); if (x + 1 < width) visit(cell + 1);
                if (y && !(cells[cell-width]&2048)) visit(cell-width);
                if (y+1<height && !(cells[cell]&2048)) visit(cell+width);
            }
            // 카드·사진에 닿은 우측 이동 버튼의 연결부를 분리하고 나머지 영역 재검사
            if(chat){
                const auto recount=[&]{
                    right=left;whites=colors=tints=0;colorLeft=width;colorRight=0;colorTop=height;colorBottom=0;
                    for(const auto cell:queue){
                        const UINT x=cell%width,y=cell/width;right=std::max(right,x);
                        whites+=(cells[cell]&2)!=0;tints+=(cells[cell]&256)!=0;
                        if(cells[cell]&8){++colors;colorLeft=std::min(colorLeft,x);colorRight=std::max(colorRight,x);colorTop=std::min(colorTop,y);colorBottom=std::max(colorBottom,y);}
                    }
                };
                UINT bodyTop=top;const UINT originalWidth=right-left+1;
                while(bodyTop<bottom && rowLeft[bodyTop]>left+originalWidth*.4f &&
                    rowRight[bodyTop]-rowLeft[bodyTop]+1<originalWidth*.6f)++bodyTop;
                UINT prefix{},bodyCount{},bodyWhite{};
                for(const auto cell:queue){if(cell/width<bodyTop)++prefix;else{++bodyCount;bodyWhite+=(cells[cell]&2)!=0;}}
                if(prefix && bodyWhite>bodyCount*.6f){
                    for(const auto cell:queue)if(cell/width<bodyTop){visited[cell]=0;if(cells[cell]&2)cells[cell]&=~1u;}
                    queue.erase(std::remove_if(queue.begin(),queue.end(),[&](UINT cell){return cell/width<bodyTop;}),queue.end());
                    top=bodyTop;recount();
                }
                if(whites>queue.size()*.6f){
                UINT bodyBottom=bottom;const UINT fullWidth=right-left+1;
                UINT wideRows{};
                for(UINT y=top;y<=bottom;++y){
                    const UINT rowWidth=rowLeft[y]<width?rowRight[y]-rowLeft[y]+1:0;
                    if(rowLeft[y]<=left+fullWidth*.2f && rowWidth>fullWidth*.75f){++wideRows;continue;}
                    if(rowLeft[y]>left+fullWidth*.6f && rowWidth<fullWidth*.4f && wideRows*sy>=dpi*32.f/96){bodyBottom=y-1;break;}
                    wideRows=0;
                }
                while(bodyBottom>top && rowLeft[bodyBottom]>left+fullWidth*.6f &&
                    rowRight[bodyBottom]-rowLeft[bodyBottom]+1<fullWidth*.4f)--bodyBottom;
                if(bodyBottom<bottom && (bodyBottom-top+1)*sy>=dpi*32.f/96){
                    UINT bridgeEnd=bodyBottom+1;
                    while(bridgeEnd<=bottom && rowLeft[bridgeEnd]>left+fullWidth*.6f &&
                        rowRight[bridgeEnd]-rowLeft[bridgeEnd]+1<fullWidth*.4f)++bridgeEnd;
                    for(const auto cell:queue)if(cell/width>bodyBottom){
                        visited[cell]=0;
                        if(cell/width<bridgeEnd)cells[cell]&=~1u;
                    }
                    queue.erase(std::remove_if(queue.begin(),queue.end(),[&](UINT cell){return cell/width>bodyBottom;}),queue.end());
                    bottom=bodyBottom;recount();
                }
                }
            }
            const UINT bw = right - left + 1, bh = bottom - top + 1;
            const float pixelWidth = bw * sx, pixelHeight = bh * sy;
            const bool clipped = chat && pixelWidth<sourceWidth*.9f &&
                std::any_of(queue.begin(),queue.end(),[&](UINT cell){return (cells[cell]&128)!=0;}) && queue.size()>size_t(bw)*bh*.65f;
            // 대화 중앙의 배경색 계열 날짜 배지를 사진 크기 임계값과 무관하게 처리
            const bool dateGeometry = chat && pixelHeight>=dpi*16.f/96 && pixelHeight<=dpi*48.f/96 && pixelWidth>=dpi*80.f/96 &&
                pixelWidth>pixelHeight*3 && pixelWidth<pixelHeight*(clipped?24:10) &&
                std::abs((left+right+1)*sx-sourceWidth)<dpi*32.f/96 && tints>queue.size()*.35f;
            bool date = false;
            if (dateGeometry) {
                // 글자 밀도 변화 대신 연속된 바탕 행으로 날짜 배지 확인
                UINT consecutive{};
                for (UINT y=top; y<=bottom; ++y) {
                    UINT rowTints{};
                    for (UINT x=left; x<=right; ++x) rowTints += (cells[size_t(y)*width+x]&256)!=0;
                    consecutive = rowTints>bw*.8f ? consecutive+1 : 0;
                    if (consecutive>=2) { date=true; break; }
                }
            }
            UINT solidDark{};
            for (UINT y = top; y <= bottom; ++y) for (UINT x = left; x <= right; ++x) solidDark += (cells[size_t(y) * width + x] & 16) != 0;
            UINT edge{};
            for (const auto cell : queue) edge += cell % width == left || cell % width == right || cell / width == top || cell / width == bottom;
            if (!date && (pixelWidth < minimum || pixelHeight < (clipped ? dpi*4.f/96 : minimum) ||
                (queue.size() < size_t(bw) * bh * .4f && edge < (2 * bw + 2 * bh - 4) * .6f))) continue;
            // 창 전체 선택 배경이나 가느다란 구분선은 사진으로 취급하지 않는 제한
            if (!date && ((!chat && (bw > width * .8f || pixelWidth > pixelHeight * 2 || pixelHeight > pixelWidth * 2.5f)) ||
                (!clipped && (pixelWidth > pixelHeight * 7 || pixelHeight > pixelWidth * 15)))) continue;
            // 성긴 글자 묶음을 사진으로 보호하지 않는 면적 조건
            if (!chat && queue.size() < size_t(bw) * bh * .78f && solidDark < bw * bh * .65f) continue;
            uint8_t kind = date ? 4 : 1;
            const float whiteRatio = static_cast<float>(whites) / queue.size();
            UINT links{}, upperLinks{}, linkRight{}, rightMark{};
            UINT footerTop=bottom,footerBottom=top,footerRight{};
            UINT markLeft=right,markRight=left,markTop=bottom,markBottom=top;
            for (const auto cell : queue) {
                const auto x=cell%width,y=cell/width;
                if(cells[cell]&32){
                    footerTop=std::min(footerTop,y);footerBottom=std::max(footerBottom,y);footerRight=std::max(footerRight,x);
                    if(y>top+bh*.6f){++links;linkRight=std::max(linkRight,x);}else ++upperLinks;
                }
                if((cells[cell]&(64|8)) && x>left+bw*.7f && y>top+bh*.1f && y<top+bh*(clipped?.45f:.65f)){
                    ++rightMark;markLeft=std::min(markLeft,x);markRight=std::max(markRight,x);
                    markTop=std::min(markTop,y);markBottom=std::max(markBottom,y);
                }
            }
            const bool linkCard = links>=3 && upperLinks<=links && linkRight<left+bw*.65f && rightMark>=2;
            const bool clippedFooter=clipped && content.Valid() && top<=content.top*height+1.5f &&
                links+upperLinks>=3 && footerTop>=top+bh*.25f && footerBottom>=top+bh*.5f &&
                (footerBottom-footerTop+1)*sy<=dpi*28.f/96 && footerRight<left+bw*.65f;
            bool iconFrame=false;
            if(rightMark>=2){
                UINT topEdge{},bottomEdge{},leftEdge{},rightEdge{};
                for(UINT x=markLeft;x<=markRight;++x){topEdge+=(cells[size_t(markTop)*width+x]&64)!=0;bottomEdge+=(cells[size_t(markBottom)*width+x]&64)!=0;}
                for(UINT y=markTop;y<=markBottom;++y){leftEdge+=(cells[size_t(y)*width+markLeft]&64)!=0;rightEdge+=(cells[size_t(y)*width+markRight]&64)!=0;}
                iconFrame=topEdge>(markRight-markLeft+1)*.5f &&
                    (bottomEdge>(markRight-markLeft+1)*.5f || clipped) &&
                    leftEdge>(markBottom-markTop+1)*.5f && rightEdge>(markBottom-markTop+1)*.5f;
            }
            const bool clippedIcon=clipped && content.Valid() && bottom+1>=content.bottom*height-1.5f && iconFrame &&
                (markRight-markLeft+1)*sx>=dpi*16.f/96 && (markBottom-markTop+1)*sy>=dpi*16.f/96 &&
                (markRight-markLeft+1)*sx<=dpi*80.f/96 && (markBottom-markTop+1)*sy<=dpi*60.f/96;
            bool colorIcon = pixelWidth > pixelHeight * 2.2f && colors >= 3 &&
                (colorLeft >= left + bw * .65f || colorRight <= left + bw * .35f) && colorRight - colorLeft + 1 <= bw * .3f &&
                (colorRight-colorLeft+1)*sx>=dpi*12.f/96 && (colorBottom-colorTop+1)*sy>=dpi*12.f/96 &&
                colorTop > top && colorBottom < bottom;
            if(colorIcon){
                UINT coloredRows{};
                for(UINT y=colorTop;y<=colorBottom;++y){
                    bool colored=false;for(UINT x=colorLeft;x<=colorRight;++x)colored=colored||(cells[size_t(y)*width+x]&8)!=0;
                    coloredRows+=colored;
                }
                colorIcon=coloredRows>=(colorBottom-colorTop+1)*.5f;
            }
            if(clipped && content.Valid() && bottom+1>=content.bottom*height-1.5f){
                UINT iconLeft=width,iconRight{},iconTop=height,iconBottom{},iconColors{};
                for(const auto cell:queue)if((cells[cell]&8) && cell%width>left+bw*.65f){
                    const UINT x=cell%width,y=cell/width;++iconColors;
                    iconLeft=std::min(iconLeft,x);iconRight=std::max(iconRight,x);iconTop=std::min(iconTop,y);iconBottom=std::max(iconBottom,y);
                }
                if(iconColors>=3 && (iconRight-iconLeft+1)*sx>=dpi*12.f/96 &&
                    (iconBottom-iconTop+1)*sy>=dpi*4.f/96 && (iconBottom-iconTop+1)*sy<=dpi*80.f/96){
                    UINT coloredRows{};
                    for(UINT y=iconTop;y<=iconBottom;++y){
                        bool colored=false;for(UINT x=iconLeft;x<=iconRight;++x)colored=colored||(cells[size_t(y)*width+x]&8)!=0;
                        coloredRows+=colored;
                    }
                    colorIcon=colorIcon || coloredRows>=(iconBottom-iconTop+1)*.5f;
                }
            }
            // 넓은 노란 머리띠와 흰 본문을 가진 세로 알림 카드 구분
            bool notification=false;
            UINT headerTop=bottom,headerBottom=top;
            if(chat && whiteRatio>.65f && pixelWidth>dpi*160.f/96 && pixelHeight>dpi*120.f/96){
                UINT consecutive{};
                for(UINT y=top;y<=top+bh/3;++y){
                    UINT yellow{};for(UINT x=left;x<=right;++x)yellow+=(cells[size_t(y)*width+x]&1024)!=0;
                    consecutive=yellow>bw*.8f?consecutive+1:0;
                    if(yellow>bw*.8f){headerTop=std::min(headerTop,y);headerBottom=y;}
                    if(consecutive>=2)notification=true;
                }
            }
            if (!date && chat && pixelWidth > pixelHeight*1.6f && pixelHeight <= dpi*200.f/96 && whiteRatio>.72f && (colorIcon||linkCard||clippedFooter||clippedIcon)) kind=2;
            if(!date && notification)kind=2;
            if (kind==2) {
                const auto span=std::pair{left,right};
                if (std::find(cardSpans.begin(),cardSpans.end(),span)==cardSpans.end()) cardSpans.push_back(span);
            } else if (kind==1 && clipped && whiteRatio>.72f) {
                // 아이콘·링크가 잘린 카드는 확인된 카드 열과 비교하도록 판정 보류
                kind=5; clippedCards.push_back({left,top,right,bottom});
            }
            if (kind == 1) ++photos; else if (kind == 2) ++cards;
            for (UINT y = top; y <= bottom; ++y) {
                if (rowLeft[y] < width) std::fill(pixels.begin() + size_t(y) * width + rowLeft[y], pixels.begin() + size_t(y) * width + rowRight[y] + 1, kind);
            }
            if(notification)for(UINT y=headerTop;y<=headerBottom;++y)
                if(rowLeft[y]<width)std::fill(pixels.begin()+size_t(y)*width+rowLeft[y],pixels.begin()+size_t(y)*width+rowRight[y]+1,uint8_t{7});
            if(kind==2 && !notification) ProtectThumbnail(left,top,right,bottom,sx,sy,dpi,clipped,content);
        }
        for (const auto& candidate : clippedCards) {
            UINT titleLeft=width,titleRight{},titleTop=height,titleBottom{};
            for(UINT y=candidate[1];y<=candidate[3];++y)for(UINT x=candidate[0];x<candidate[0]+(candidate[2]-candidate[0]+1)*.65f;++x){
                if(!(cells[size_t(y)*width+x]&(4|64)))continue;
                titleLeft=std::min(titleLeft,x);titleRight=std::max(titleRight,x);titleTop=std::min(titleTop,y);titleBottom=std::max(titleBottom,y);
            }
            const bool smallHeader=(candidate[3]-candidate[1]+1)*sy<=dpi*32.f/96 && titleLeft<width &&
                (titleRight-titleLeft+1)*sx>=dpi*24.f/96 && (titleBottom-titleTop+1)*sy>=dpi*8.f/96;
            const bool card=(candidate[1]<=content.top*height+1.5f || smallHeader) && std::any_of(cardSpans.begin(),cardSpans.end(),[&](const auto& span) {
                return std::abs(int(span.first)-int(candidate[0]))<=1 && std::abs(int(span.second)-int(candidate[2]))<=1;
            });
            const uint8_t kind=card?2:1;
            if(card) ++cards; else ++photos;
            for(UINT y=candidate[1];y<=candidate[3];++y) for(UINT x=candidate[0];x<=candidate[2];++x) {
                auto& pixel=pixels[size_t(y)*width+x]; if(pixel==5) pixel=kind;
            }
            if(card) ProtectThumbnail(candidate[0],candidate[1],candidate[2],candidate[3],sx,sy,dpi,true,content);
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
        const float* background, const NormalizedRect& input, const NormalizedRect& content = {}) {
        const bool chat = input.Valid();
        Parameters params{sourceWidth, sourceHeight, width, height, {background[0], background[1], background[2], background[3]},
            {chat ? 1.f : 0.f, chat ? std::min(input.top, dpi * 32.f / 96 / sourceHeight) : 0,
                chat && content.Valid()?content.top:0, chat ? content.Valid()?content.bottom:input.top : 1}};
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
        Classify(sourceWidth, sourceHeight, dpi, chat, content);
        context->UpdateSubresource(maskTexture.get(), 0, nullptr, pixels.data(), width, 0);
    }
};
