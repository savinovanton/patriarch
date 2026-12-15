// Offscreen microbenchmark, not a game shader. Orthographic yaw -24, pitch 53.
Texture2DArray tiles : register(t0);
SamplerState linearClamp : register(s0);

struct Input {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 surface : TEXCOORD0;
    float4 cell : TEXCOORD1;
    float4 frame : TEXCOORD2;
};
struct Output {
    float4 pos : SV_POSITION;
    float3 payload : TEXCOORD0;
};

Output card(Input v) {
    Output o;
    o.pos = float4(v.cell.xy + v.cell.zw * v.pos.xy, .5, 1);
    o.payload = float3(v.surface, v.frame.w);
    return o;
}

float4 sampleTile(Output p) : SV_TARGET {
    return tiles.Sample(linearClamp, p.payload);
}

Output model(Input v) {
    Output o;
    float3 p = float3(v.pos.x, -v.pos.y, v.pos.z);
    const float3 right = float3(.91354546, -.40673664, 0);
    const float3 north = float3(-right.y, right.x, 0);
    const float3 up = north * .79863551 + float3(0,0,.60181502);
    float2 uv = float2(dot(p,right),dot(p,up))*v.frame.z + v.frame.xy;
    o.pos = float4(v.cell.xy + uv*v.cell.zw, .5-dot(p,cross(right,up))*.04, 1);
    uint part = (uint)round(v.surface.x);
    float3 color = float3(.46,.35,.24);
    if (part == 1) color = float3(.38,.31,.25);
    if (part == 2) color = float3(.92,.9,.84);
    if (part == 9) color = float3(.69,.58,.32);
    if (part == 10) color = float3(.8,.63,.36);
    if (part == 11) color = float3(.32,.44,.17);
    o.payload = color*v.surface.y*(.72+.54*saturate(dot(v.normal,float3(-.48,.36,.8))));
    return o;
}

float4 shade(Output p) : SV_TARGET {
    return float4(p.payload, 1);
}
