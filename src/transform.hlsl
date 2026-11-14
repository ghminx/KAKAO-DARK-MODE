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
        if (kind == 3) {
            if (detectedBackground.w > 0 && distance(original, detectedBackground.rgb) < .015)
                return float4((KAKAO_DARK_BACKGROUND / 255.).xxx * captured.a, captured.a);
            // 색 바탕과 혼합된 실제 경계만 분리하여 어두운 바탕에 재합성
            if (detectedBackground.w > 0 && max(detectedBackground.r, max(detectedBackground.g, detectedBackground.b)) -
                min(detectedBackground.r, min(detectedBackground.g, detectedBackground.b)) > .07) {
                for (uint axis = 0; axis < 8; ++axis) {
                    uint side = axis & 3; int radius = int((axis >> 2) + 1);
                    int2 delta = (side == 0 ? int2(-1, 0) : side == 1 ? int2(1, 0) : side == 2 ? int2(0, -1) : int2(0, 1)) * radius;
                    int2 limit = int2(1 / pixel) - 1;
                    float4 outside = image.Load(int3(clamp(coordinate + delta, 0, limit), 0));
                    float4 inside = image.Load(int3(clamp(coordinate - delta, 0, limit), 0));
                    float3 difference = inside.rgb - detectedBackground.rgb;
                    float lengthSquared = dot(difference, difference);
                    if (outside.a > .99 && inside.a > .99 && distance(outside.rgb, detectedBackground.rgb) < .01 && lengthSquared > .01) {
                        float coverage = dot(original - detectedBackground.rgb, difference) / lengthSquared;
                        if (coverage > .02 && coverage < .98 && distance(original, lerp(detectedBackground.rgb, inside.rgb, coverage)) < .006)
                            return float4(lerp((KAKAO_DARK_BACKGROUND / 255.).xxx, inside.rgb, coverage) * captured.a, captured.a);
                    }
                }
            }
            float high = max(original.r, max(original.g, original.b)), low = min(original.r, min(original.g, original.b));
            if (high - low < .03 && low > .85) {
                int2 step = int2(ceil(1 / pixel / mediaSize));
                for (uint axis = 0; axis < 8; ++axis) {
                    uint side = axis & 3, radius = (axis >> 2) + 1;
                    int2 delta = (side == 0 ? int2(-step.x, 0) : side == 1 ? int2(step.x, 0) : side == 2 ? int2(0, -step.y) : int2(0, step.y)) * radius;
                    int2 p = clamp(coordinate + delta, 0, int2(1 / pixel) - 1);
                    uint neighborKind = media.Load(int3(min(uint2((p + .5) * pixel * mediaSize), mediaSize - 1), 0));
                    float4 neighbor = image.Load(int3(p, 0));
                    if (!neighborKind && neighbor.a > .99 && distance(original, neighbor.rgb) < .015)
                        return float4(MobileShade(dot(original, float3(.2126, .7152, .0722))).xxx * captured.a, captured.a);
                }
            }
            return captured;
        }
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
        if (luminance > .0001 && luminance < .98 && high - low < .65) {
            bool darkNeighbor = false, redEdge = false, blueEdge = false; float bright = 0, darkest = 1; float3 backdrop = 0;
            int2 limit = max(int2(1 / max(pixel, .000001)) - 1, 0);
            for (int y = -1; y <= 1; ++y) for (int x = -3; x <= 3; ++x) {
                float4 sample = image.Load(int3(clamp(coordinate + int2(x, y), 0, limit), 0));
                if (sample.a < .99) continue;
                float top = max(sample.r, max(sample.g, sample.b)), bottom = min(sample.r, min(sample.g, sample.b));
                float light = dot(sample.rgb, float3(.2126, .7152, .0722));
                darkest = min(darkest, light);
                redEdge = redEdge || sample.r - sample.b > .05;
                blueEdge = blueEdge || sample.b - sample.r > .05;
                if (top < .4 || (top - bottom < .04 && light < .75)) darkNeighbor = true;
                bool knownBackdrop = detectedBackground.w > 0 && distance(sample.rgb, detectedBackground.rgb) < .015;
                if (((top - bottom < .025 && bottom > .85) || knownBackdrop) && light > bright) { bright = light; backdrop = sample.rgb; }
            }
            darkNeighbor = darkNeighbor || (redEdge && blueEdge);
            if (bright <= .45 && darkNeighbor && detectedBackground.w > 0 && all(original <= detectedBackground.rgb * 1.02)) {
                backdrop = detectedBackground.rgb; bright = dot(backdrop, float3(.2126, .7152, .0722));
            }
            if (darkNeighbor && bright > .45) {
                float base = Inside(v.uv, excludeRect) ? KAKAO_DARK_INPUT / 255. :
                    detectedBackground.w > 0 && distance(backdrop, detectedBackground.rgb) < .015 ? KAKAO_DARK_BACKGROUND / 255. : MobileShade(bright);
                float coverage = saturate((1 - dot(original / max(backdrop, .001), float3(.2126, .7152, .0722))) / max(.01, 1 - darkest / bright));
                shade = lerp(base, MobileShade(darkest), coverage); neutral = 1;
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
