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
        if (kind == 1) return captured;
        if (kind == 2) {
            float high = max(original.r, max(original.g, original.b)), low = min(original.r, min(original.g, original.b));
            if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015 &&
                max(detectedBackground.r, max(detectedBackground.g, detectedBackground.b)) - min(detectedBackground.r, min(detectedBackground.g, detectedBackground.b)) > .07)
                return float4((KAKAO_DARK_BACKGROUND / 255.).xxx * captured.a, captured.a);
            float light = dot(original, float3(.2126, .7152, .0722));
            float shade = lerp(KAKAO_DARK_TEXT / 255., KAKAO_DARK_CARD / 255., light);
            return float4(lerp(original, shade.xxx, 1 - smoothstep(.08, .25, high - low)) * captured.a, captured.a);
        }
        if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015) {
            float background = Inside(v.uv, excludeRect) ? KAKAO_DARK_INPUT / 255. : KAKAO_DARK_BACKGROUND / 255.;
            return float4(background.xxx * captured.a, captured.a);
        }
        float high = max(original.r, max(original.g, original.b));
        float low = min(original.r, min(original.g, original.b));
        float neutral = 1 - smoothstep(0.08, 0.25, high - low);
        float luminance = dot(original, float3(0.2126, 0.7152, 0.0722));
        float shade = MobileShade(luminance);
        if (Inside(v.uv, excludeRect)) shade = max(shade, KAKAO_DARK_INPUT / 255.);
        if (luminance > .02 && luminance < .98) {
            bool darkNeighbor = false; float bright = 0;
            int2 limit = max(int2(1 / max(pixel, .000001)) - 1, 0);
            for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
                float4 sample = image.Load(int3(clamp(coordinate + int2(x, y), 0, limit), 0));
                if (sample.a < .99) continue;
                float top = max(sample.r, max(sample.g, sample.b)), bottom = min(sample.r, min(sample.g, sample.b));
                darkNeighbor = darkNeighbor || top < .12;
                if (top - bottom < .025 && bottom > .85) bright = max(bright, dot(sample.rgb, float3(.2126, .7152, .0722)));
            }
            if (darkNeighbor && bright > .85) {
                float base = Inside(v.uv, excludeRect) ? KAKAO_DARK_INPUT / 255. : MobileShade(bright);
                shade = lerp(base, KAKAO_DARK_TEXT / 255., saturate(1 - luminance / bright)); neutral = 1;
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
