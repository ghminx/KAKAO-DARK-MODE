#include "palette.h"
Texture2D image : register(t0);
Texture2D<uint> media : register(t1);
SamplerState pointSampler : register(s0);
cbuffer Settings : register(b0) {
    uint mode; uint showBounds; float2 pixel;
    float4 applyRect;
    float4 excludeRect;
    float4 detectedBackground;
    uint2 mediaSize; float frameBorder; float reserved;
};
bool Inside(float2 uv, float4 rect) {
    return all(uv >= rect.xy) && all(uv < rect.zw);
}
bool Border(float2 uv, float4 rect) {
    return Inside(uv, rect) && !Inside(uv, rect + float4(pixel * 2, -pixel * 2));
}
struct Vertex { float4 position : SV_POSITION; float2 uv : TEXCOORD; };
Vertex VS(uint index : SV_VertexID) {
    Vertex v;
    v.uv = float2((index << 1) & 2, index & 2);
    v.position = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return v;
}
float MobileShade(float light) {
    float shade = lerp(KAKAO_DARK_TEXT / 255., KAKAO_DARK_MUTED / 255., smoothstep(.05, .65, light));
    shade = lerp(shade, KAKAO_DARK_CARD / 255., smoothstep(.65, .94, light));
    return lerp(shade, KAKAO_DARK_BACKGROUND / 255., smoothstep(.94, 1., light));
}
float4 PS(Vertex v) : SV_TARGET {
    int2 coordinate = int2(v.position.xy);
    float4 captured = image.Load(int3(coordinate, 0));
    if (captured.a < .004) return 0;
    float3 original = captured.rgb / captured.a;
    if (showBounds && Border(v.uv, applyRect)) return float4(0, .9, .7, 1);
    if (showBounds && Border(v.uv, excludeRect)) return float4(1, .6, 0, 1);
    if (mode == 0) return captured;
    if (mode == 1) return float4((1 - original) * captured.a, captured.a);
    if (mode == 3) {
        if (detectedBackground.w < 0) return captured;
        if (frameBorder > 0 && (any(v.position.xy < frameBorder) || any(v.position.xy > 1 / pixel - frameBorder)))
            return float4((KAKAO_DARK_BACKGROUND / 255.).xxx * captured.a, captured.a);
        uint kind = 0;
        if (all(mediaSize > 0)) kind = media.Load(int3(min(uint2(v.uv * mediaSize), mediaSize - 1), 0));
        // 경계 셀의 보호 범위가 메시지 목록 아래 입력 영역으로 넘어가지 않도록 제한
        if(applyRect.z>applyRect.x && applyRect.w>applyRect.y && v.uv.y>=applyRect.w)kind=0;
        if(kind==7)return captured;
        if((kind==1||kind==3) && detectedBackground.w==0 && min(original.r,min(original.g,original.b))>.97){
            // 작은 프로필 사이의 좁은 흰 틈은 바깥 배경까지 연결된 경우에만 제거
            int2 limit=int2(1/pixel)-1;
            for(int axis=0;axis<2;++axis){
                int2 across=axis==0?int2(12,0):int2(0,12);
                float3 a=image.Load(int3(clamp(coordinate-across,0,limit),0)).rgb;
                float3 b=image.Load(int3(clamp(coordinate+across,0,limit),0)).rgb;
                if(min(a.r,min(a.g,a.b))>.9 || min(b.r,min(b.g,b.b))>.9)continue;
                for(int side=-1;side<=1;side+=2){
                    int2 along=axis==0?int2(0,side):int2(side,0);
                    for(int distance=1;distance<=64;++distance){
                        int2 p=clamp(coordinate+along*distance,0,limit);
                        float3 value=image.Load(int3(p,0)).rgb;
                        if(min(value.r,min(value.g,value.b))<.97)break;
                        if(media.Load(int3(min(uint2((p+.5)*pixel*mediaSize),mediaSize-1),0))==0)
                            return float4((KAKAO_DARK_BACKGROUND/255.).xxx*captured.a,captured.a);
                    }
                }
            }
        }
        if (kind == 1) {
            // 목록 사진의 바깥 배경에 연결된 흰 틈만 경계 처리 대상으로 확장
            if(detectedBackground.w==0 && min(original.r,min(original.g,original.b))>.97){
                int2 cell=min(int2(v.uv*mediaSize),int2(mediaSize)-1);
                for(int axis=0;axis<4;++axis){
                    int2 delta=axis==0?int2(-2,0):axis==1?int2(2,0):axis==2?int2(0,-2):int2(0,2);
                    if(media.Load(int3(clamp(cell+delta,0,int2(mediaSize)-1),0))==0)kind=3;
                }
            }
            if(kind==1)return captured;
        }
        if (kind == 6) {
            // 셀 경계에 함께 포함된 카드 여백만 정리하고 미리보기 내부의 흰색 보존
            if (min(original.r,min(original.g,original.b)) > .97) {
                int2 cell = min(int2(v.uv * mediaSize), int2(mediaSize) - 1);
                bool top = cell.y > 0 && media.Load(int3(cell + int2(0,-1),0)) == 2;
                bool bottom = cell.y + 1 < int(mediaSize.y) && media.Load(int3(cell + int2(0,1),0)) == 2;
                if (top || bottom) {
                    int left = cell.x, right = cell.x;
                    while (left > 0 && media.Load(int3(left-1,cell.y,0)) == 6) --left;
                    while (right + 1 < int(mediaSize.x) && media.Load(int3(right+1,cell.y,0)) == 6) ++right;
                    float span = (right-left+1.) / mediaSize.x / pixel.x;
                    float start = left / float(mediaSize.x) / pixel.x;
                    bool whiteRow = true;
                    for (uint sampleIndex=0; sampleIndex<16; ++sampleIndex) {
                        int x = int(start + (sampleIndex+.5)*span/16);
                        float3 value = image.Load(int3(x,coordinate.y,0)).rgb;
                        whiteRow = whiteRow && min(value.r,min(value.g,value.b)) > .97;
                    }
                    if (whiteRow) for (uint radius=0; radius<4; ++radius) {
                        int depth = radius==0 ? 1 : radius==1 ? 2 : radius==2 ? 4 : int(ceil(1/pixel.y/mediaSize.y));
                        int y = clamp(coordinate.y + (top ? depth : -depth), 0, int(1/pixel.y)-1);
                        uint colored = 0;
                        for (uint sampleIndex=0; sampleIndex<16; ++sampleIndex) {
                            int x = int(start + (sampleIndex+.5)*span/16);
                            float3 value = image.Load(int3(x,y,0)).rgb;
                            colored += min(value.r,min(value.g,value.b)) < .9;
                        }
                        if (colored >= 12) return float4((KAKAO_DARK_CARD/255.).xxx*captured.a,captured.a);
                    }
                }
            }
            return captured;
        }
        // 작은 분류 셀 밖으로 나온 사진의 옅은 안티앨리어싱도 같은 경계 처리에 포함
        if (kind == 0 && detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .12 && all(mediaSize > 0)) {
            int2 cell = min(int2(v.uv * mediaSize), int2(mediaSize) - 1);
            for (uint axis = 0; axis < 4; ++axis) {
                int2 delta = axis == 0 ? int2(-1,0) : axis == 1 ? int2(1,0) : axis == 2 ? int2(0,-1) : int2(0,1);
                if (media.Load(int3(clamp(cell + delta, 0, int2(mediaSize) - 1), 0)) == 3) kind = 3;
            }
        }
        if (kind == 3) {
            if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015)
                return float4((KAKAO_DARK_BACKGROUND / 255.).xxx * captured.a, captured.a);
            // 색 바탕 또는 인접한 밝은 중성 바탕과 혼합된 경계만 재합성
            {
                for (uint axis = 0; axis < 8; ++axis) {
                    uint side = axis & 3; int radius = int((axis >> 2) + 1);
                    int2 delta = (side == 0 ? int2(-1, 0) : side == 1 ? int2(1, 0) : side == 2 ? int2(0, -1) : int2(0, 1)) * radius;
                    int2 limit = int2(1 / pixel) - 1;
                    float4 outside = image.Load(int3(clamp(coordinate + delta, 0, limit), 0));
                    float4 inside = image.Load(int3(clamp(coordinate - delta, 0, limit), 0));
                    float3 backing = detectedBackground.w > 0 ? detectedBackground.rgb : outside.rgb;
                    bool validBacking = detectedBackground.w > 0 || (min(backing.r,min(backing.g,backing.b))>.85 && max(backing.r,max(backing.g,backing.b))-min(backing.r,min(backing.g,backing.b))<.03);
                    float3 difference = inside.rgb - backing;
                    float lengthSquared = dot(difference, difference);
                    if (validBacking && outside.a > .99 && inside.a > .99 && distance(outside.rgb, backing) < .01 && lengthSquared > .01) {
                        float coverage = dot(original - backing, difference) / lengthSquared;
                        float base = detectedBackground.w > 0 ? KAKAO_DARK_BACKGROUND/255. : MobileShade(dot(backing,float3(.2126,.7152,.0722)));
                        if (coverage > .02 && coverage < .98 && distance(original, lerp(backing, inside.rgb, coverage)) < .04)
                            return float4(lerp(base.xxx, inside.rgb, coverage) * captured.a, captured.a);
                    }
                }
            }
            float high = max(original.r, max(original.g, original.b)), low = min(original.r, min(original.g, original.b));
            if ((detectedBackground.w == 0 || low < .97) && high - low < .03 && low > .85) {
                int2 step = int2(ceil(1 / pixel / mediaSize));
                for (uint axis = 0; axis < 8; ++axis) {
                    uint side = axis & 3, radius = (axis >> 2) + 1;
                    int2 delta = (side == 0 ? int2(-step.x, 0) : side == 1 ? int2(step.x, 0) : side == 2 ? int2(0, -step.y) : int2(0, step.y)) * radius;
                    int2 p = clamp(coordinate + delta, 0, int2(1 / pixel) - 1);
                    uint neighborKind = media.Load(int3(min(uint2((p + .5) * pixel * mediaSize), mediaSize - 1), 0));
                    float4 neighbor = image.Load(int3(p, 0));
                    float4 interior = image.Load(int3(clamp(coordinate-delta,0,int2(1/pixel)-1),0));
                    if (!neighborKind && neighbor.a > .99 && distance(original, neighbor.rgb) < .015 && distance(original,interior.rgb)>.05)
                        return float4(MobileShade(dot(original, float3(.2126, .7152, .0722))).xxx * captured.a, captured.a);
                }
            }
            return captured;
        }
        if (kind == 2) {
            if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015 &&
                max(detectedBackground.r, max(detectedBackground.g, detectedBackground.b)) - min(detectedBackground.r, min(detectedBackground.g, detectedBackground.b)) > .07)
                return float4((KAKAO_DARK_BACKGROUND / 255.).xxx * captured.a, captured.a);
        }
        if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015) {
            float background = Inside(v.uv, excludeRect) ? KAKAO_DARK_INPUT / 255. : KAKAO_DARK_BACKGROUND / 255.;
            return float4(background.xxx * captured.a, captured.a);
        }
        float high = max(original.r, max(original.g, original.b));
        float low = min(original.r, min(original.g, original.b));
        float neutral = kind==4 ? 1 : 1 - smoothstep(0.08, 0.25, high - low);
        float luminance = dot(original, float3(0.2126, 0.7152, 0.0722));
        float shade = kind==4 ? lerp(KAKAO_DARK_TEXT/255.,KAKAO_DARK_DATE/255.,smoothstep(.05,.5,luminance)) :
            kind==2 ? lerp(KAKAO_DARK_TEXT/255.,KAKAO_DARK_CARD/255.,luminance) : MobileShade(luminance);
        if (Inside(v.uv, excludeRect)) shade = max(shade, KAKAO_DARK_INPUT / 255.);
        if (luminance <= .0001) {
            uint yellow = 0; int2 limit = int2(1 / pixel) - 1;
            for (int y = -1; y <= 1; ++y) for (int x = -3; x <= 3; ++x) {
                float3 sample = image.Load(int3(clamp(coordinate + int2(x, y), 0, limit), 0)).rgb;
                yellow += sample.r > .85 && sample.g > .7 && sample.b < .15;
            }
            if (yellow >= 3) return captured;
        }
        if (luminance > .0001 && luminance < 1) {
            bool darkNeighbor = false, redEdge = false, blueEdge = false; float bright = 0, darkest = 1; float3 backdrop = 0;
            float3 blueInk = 1; uint blueSamples = 0, yellowSamples = 0;
            int2 limit = max(int2(1 / max(pixel, .000001)) - 1, 0);
            for (int y = -1; y <= 1; ++y) for (int x = -3; x <= 3; ++x) {
                float4 sample = image.Load(int3(clamp(coordinate + int2(x, y), 0, limit), 0));
                if (sample.a < .99) continue;
                float top = max(sample.r, max(sample.g, sample.b)), bottom = min(sample.r, min(sample.g, sample.b));
                float light = dot(sample.rgb, float3(.2126, .7152, .0722));
                yellowSamples += sample.r > .85 && sample.g > .7 && sample.b < .15;
                darkest = min(darkest, light);
                redEdge = redEdge || sample.r - sample.b > .05;
                blueEdge = blueEdge || sample.b - sample.r > .05;
                if (sample.b>.75 && sample.r<.3 && sample.b - sample.r > .5 && sample.g - sample.r > .15 && sample.b - sample.g > .1) {
                    ++blueSamples;
                    if (sample.r < blueInk.r) blueInk = sample.rgb;
                }
                if (top < .4 || (top - bottom < .04 && light < .75)) darkNeighbor = true;
                bool knownBackdrop = detectedBackground.w > 0 && distance(sample.rgb, detectedBackground.rgb) < .015;
                if (((top - bottom < .025 && bottom > .85) || knownBackdrop) && light > bright) { bright = light; backdrop = sample.rgb; }
            }
            // 노란 말풍선의 검은 글자는 원래 대비와 가장자리 색상 유지
            if (yellowSamples >= 3) return captured;
            darkNeighbor = darkNeighbor || (redEdge && blueEdge);
            // 굵은 획의 안쪽에서는 탐색 창에 흰 바탕이 없어도 알려진 목록 바탕 사용
            if(detectedBackground.w==0 && darkNeighbor && (blueSamples<2 || (redEdge&&blueEdge)) && high-low>.08 && bright<.85){backdrop=1;bright=1;}
            // 초록 채널이 양 끝 채널 사이에 놓인 강한 서브픽셀 가장자리 구분
            bool subpixelEdge=high-low>.65 && original.g>low+.05 && original.g<high-.05 && blueSamples<2;
            // 흰 바탕에 합성된 링크 가장자리를 같은 잉크색과 어두운 바탕으로 재합성
            if (!redEdge && blueSamples >= 2 && bright > .85) {
                float3 delta = blueInk - backdrop;
                float coverage = saturate(dot(original - backdrop, delta) / max(dot(delta, delta), .001));
                if (coverage > .02 && distance(original, lerp(backdrop, blueInk, coverage)) < .012) {
                    float base = kind==2 ? KAKAO_DARK_CARD/255. : MobileShade(bright);
                    return float4(lerp(base.xxx, blueInk, coverage) * captured.a, captured.a);
                }
            }
            if (bright <= .45 && darkNeighbor && detectedBackground.w > 0 && all(original <= detectedBackground.rgb * 1.02)) {
                backdrop = detectedBackground.rgb; bright = dot(backdrop, float3(.2126, .7152, .0722));
            }
            if (darkNeighbor && bright > .45 && (high-low<.65 || ((redEdge && blueEdge || subpixelEdge) && bright>.85))) {
                float base = kind==4 ? KAKAO_DARK_DATE/255. : kind==2 ? KAKAO_DARK_CARD/255. : Inside(v.uv, excludeRect) ? KAKAO_DARK_INPUT / 255. :
                    detectedBackground.w > 0 && distance(backdrop, detectedBackground.rgb) < .015 ? KAKAO_DARK_BACKGROUND / 255. : MobileShade(bright);
                // ClearType의 반대 색 가장자리에 동일한 면적 가중치 적용
                float3 weights = redEdge && blueEdge ? float3(1./3, 1./3, 1./3) : float3(.2126, .7152, .0722);
                float coverage = saturate((1 - dot(original / max(backdrop, .001), weights)) / max(.01, 1 - darkest / bright));
                float text = kind==2 ? lerp(KAKAO_DARK_TEXT/255.,KAKAO_DARK_CARD/255.,darkest) : MobileShade(darkest);
                shade = lerp(base, text, coverage); neutral = 1;
            }
        }
        return float4(lerp(original, shade.xxx, neutral) * captured.a, captured.a);
    }
    if (!Inside(v.uv, applyRect) || Inside(v.uv, excludeRect)) return float4(original, 1);
    float high = max(original.r, max(original.g, original.b));
    float low = min(original.r, min(original.g, original.b));
    float neutral = 1 - smoothstep(0.08, 0.25, high - low);
    float luminance = dot(original, float3(0.2126, 0.7152, 0.0722));
    float shade = lerp(0.91, 0.125, luminance);
    return float4(lerp(original, shade.xxx, neutral), 1);
}
