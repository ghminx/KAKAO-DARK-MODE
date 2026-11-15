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
    if ((id.y+1.)/gridSize.y <= region.y || id.y/float(gridSize.y) >= region.w) { flags[id.xy] = 0; return; }
    uint foreground = 0, white = 0, dark = 0, color = 0, links = 0, gray = 0, tinted = 0, yellow = 0;
    uint lastContentRow=min(uint(max(floor(region.w*contentSize.y+.5)-1,0)),contentSize.y-1);
    uint2 center=min(uint2((id.xy+.5)*contentSize/gridSize),contentSize-1);
    center.y=min(center.y,lastContentRow);
    float3 first = source.Load(int3(center, 0)).rgb;
    float variation = 0;
    for (uint y = 0; y < 2; ++y) for (uint x = 0; x < 2; ++x) {
        uint2 p = min(uint2((id.xy + float2(.25 + .5 * x, .25 + .5 * y)) * contentSize / gridSize), contentSize - 1);
        p.y=min(p.y,lastContentRow);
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
        links += rgb.b > .85 && rgb.g > .3 && rgb.r < .3 && rgb.b - rgb.r > .45;
        gray += high - low < .08 && high < .75;
        yellow += rgb.r>.85 && rgb.g>.7 && rgb.b<.15;
        float3 ratio = rgb / max(background.rgb, .001);
        tinted += background.w > 0 && min(ratio.r,min(ratio.g,ratio.b)) > .7 && max(ratio.r,max(ratio.g,ratio.b)) < .98 &&
            max(ratio.r,max(ratio.g,ratio.b))-min(ratio.r,min(ratio.g,ratio.b)) < .025;
    }
    // 셀 중앙의 실제 배경 틈을 유지하여 인접한 첨부 카드의 연결 방지
    if (region.x > .5 && distance(first, background.rgb) < .04) foreground = 0;
    if (region.x < .5 && max(first.r, max(first.g, first.b)) - min(first.r, min(first.g, first.b)) < .03 && variation < .06) {
        foreground = 0;
        for (int axis = 0; axis < 4; ++axis) {
            int2 delta = axis == 0 ? int2(-1, 0) : axis == 1 ? int2(1, 0) : axis == 2 ? int2(0, -1) : int2(0, 1);
            uint2 next = uint2(clamp(int2(id.xy) + delta, 0, int2(gridSize) - 1));
            float4 neighbor = source.Load(int3(min(uint2((next + .5) * contentSize / gridSize), contentSize - 1), 0));
            foreground |= neighbor.a > .99 && distance(neighbor.rgb, first) > .1;
        }
    }
    if (region.x > .5 && uv.y > region.w - .03 && white >= 3) {
        bool separator = true;
        for (uint x = 0; x < 3; ++x) {
            float3 value = source.Load(int3(uint2((.04 + .46 * x) * contentSize.x, center.y), 0)).rgb;
            separator = separator && min(value.r,min(value.g,value.b)) > .9 && max(value.r,max(value.g,value.b))-min(value.r,min(value.g,value.b)) < .05;
        }
        if (separator) foreground = 0;
    }
    bool clipped=region.x>.5 && region.z>0 && (abs(uv.y-region.z)<1.5/gridSize.y || abs(uv.y-region.w)<1.5/gridSize.y);
    bool separator=false;
    // 흰 전경 셀 안의 실제 배경선을 조회하여 작은 카드 간격의 연결 방지
    if(foreground && white && region.x>.5 && id.y+1<gridSize.y){
        uint start=uint((id.y+.5)*contentSize.y/gridSize.y);
        uint end=min(uint((id.y+1.5)*contentSize.y/gridSize.y),lastContentRow);
        for(uint row=start;row<=end;++row){
            bool backgroundLine=true;
            for(uint column=0;column<3;++column){
                uint x=min(uint((id.x+.25+.25*column)*contentSize.x/gridSize.x),contentSize.x-1);
                float4 value=source.Load(int3(uint2(x,row),0));
                backgroundLine=backgroundLine && value.a>.99 && distance(value.rgb,background.rgb)<.025;
            }
            separator=separator||backgroundLine;
        }
    }
    flags[id.xy] = (foreground ? 1 : 0) | (white >= 3 ? 2 : 0) | (dark ? 4 : 0) | (color ? 8 : 0) | (dark >= 3 && variation < .06 ? 16 : 0) | (links ? 32 : 0) | (gray ? 64 : 0) | (clipped?128:0) | (tinted>=3?256:0) | (variation>.16?512:0) | (yellow>=3?1024:0) | (separator?2048:0);
}
