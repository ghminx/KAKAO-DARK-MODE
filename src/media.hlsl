Texture2D<float4> source : register(t0);
RWTexture2D<uint> flags : register(u0);
cbuffer Layout : register(b0) {
    uint2 contentSize;
    uint2 gridSize;
    float4 background;
    float4 region;
};
[numthreads(8, 8, 1)]
void CS(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= gridSize)) return;
    float2 uv = (id.xy + .5) / gridSize;
    if (uv.y < region.y || uv.y >= region.w) { flags[id.xy] = 0; return; }
    uint foreground = 0, white = 0, dark = 0, color = 0;
    float3 first = source.Load(int3(min(uint2((id.xy + .5) * contentSize / gridSize), contentSize - 1), 0)).rgb;
    float variation = 0;
    for (uint y = 0; y < 2; ++y) for (uint x = 0; x < 2; ++x) {
        uint2 p = min(uint2((id.xy + float2(.25 + .5 * x, .25 + .5 * y)) * contentSize / gridSize), contentSize - 1);
        float4 pixel = source.Load(int3(p, 0));
        if (pixel.a < .99) continue;
        float3 rgb = pixel.rgb;
        variation = max(variation, distance(rgb, first));
        float high = max(rgb.r, max(rgb.g, rgb.b)), low = min(rgb.r, min(rgb.g, rgb.b));
        bool nonBackground = distance(rgb, background.rgb) > .07;
        foreground += nonBackground;
        white += low > .88;
        dark += high < .35;
        color += nonBackground && high - low > .22;
    }
    if (region.x < .5 && max(first.r, max(first.g, first.b)) - min(first.r, min(first.g, first.b)) < .03 && variation < .06) {
        foreground = 0;
        for (int axis = 0; axis < 4; ++axis) {
            int2 delta = axis == 0 ? int2(-1, 0) : axis == 1 ? int2(1, 0) : axis == 2 ? int2(0, -1) : int2(0, 1);
            uint2 next = uint2(clamp(int2(id.xy) + delta, 0, int2(gridSize) - 1));
            float4 neighbor = source.Load(int3(min(uint2((next + .5) * contentSize / gridSize), contentSize - 1), 0));
            foreground |= neighbor.a > .99 && distance(neighbor.rgb, first) > .1;
        }
    }
    flags[id.xy] = (foreground ? 1 : 0) | (white >= 3 ? 2 : 0) | (dark ? 4 : 0) | (color ? 8 : 0) | (dark >= 3 && variation < .06 ? 16 : 0);
}
