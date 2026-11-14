Texture2D image : register(t0);
SamplerState pointSampler : register(s0);
cbuffer Settings : register(b0) {
    uint mode; uint showBounds; float2 pixel;
    float4 applyRect;
    float4 excludeRect;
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
float4 PS(Vertex v) : SV_TARGET {
    float3 original = image.Sample(pointSampler, v.uv).rgb;
    if (showBounds && Border(v.uv, applyRect)) return float4(0, .9, .7, 1);
    if (showBounds && Border(v.uv, excludeRect)) return float4(1, .6, 0, 1);
    if (mode == 0) return float4(original, 1);
    if (mode == 1) return float4(1 - original, 1);
    if (!Inside(v.uv, applyRect) || Inside(v.uv, excludeRect)) return float4(original, 1);
    float high = max(original.r, max(original.g, original.b));
    float low = min(original.r, min(original.g, original.b));
    float neutral = 1 - smoothstep(0.08, 0.25, high - low);
    float luminance = dot(original, float3(0.2126, 0.7152, 0.0722));
    float shade = lerp(0.91, 0.125, luminance);
    return float4(lerp(original, shade.xxx, neutral), 1);
}
