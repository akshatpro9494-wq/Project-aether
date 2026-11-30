[[vk::binding(0, 0)]]
Sampler2D gHdrScene;

struct VSOutput
{
    float4 clipPos : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
VSOutput vs_main(uint vertexId : SV_VertexID)
{
    VSOutput outv;
    float2 pos = float2((vertexId << 1) & 2, vertexId & 2);
    outv.uv = pos;
    outv.clipPos = float4(pos * 2.0 - 1.0, 0.0, 1.0);
    return outv;
}

float3 aces_filmic(float3 x)
{
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

[shader("fragment")]
float4 fs_main(VSOutput input) : SV_Target0
{
    float3 hdr = gHdrScene.Sample(input.uv).rgb;

    // Subtle vignette
    float2 centered = input.uv - 0.5;
    float vig = saturate(1.0 - dot(centered, centered) * 0.45);
    float3 mapped = aces_filmic(hdr * vig);
    return float4(mapped, 1.0);
}
