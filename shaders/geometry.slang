struct InstanceGpuData
{
    float4x4 model;
    float4 color;
    float4 basePosAndPhase;
};

[[vk::binding(0, 0)]]
StructuredBuffer<InstanceGpuData> gInstances;

struct ScenePushConstants
{
    float4x4 viewProj;
    float4 lightDir;
};

[[vk::push_constant]]
ConstantBuffer<ScenePushConstants> pc;

struct VSInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    uint instanceId : SV_InstanceID;
};

struct VSOutput
{
    float4 clipPos : SV_Position;
    float3 worldNormal : NORMAL;
    float4 color : COLOR0;
};

[shader("vertex")]
VSOutput vs_main(VSInput input)
{
    InstanceGpuData inst = gInstances[input.instanceId];
    float4 worldPos = mul(inst.model, float4(input.position, 1.0));
    float3 worldNormal = normalize(mul((float3x3)inst.model, input.normal));

    VSOutput outv;
    outv.clipPos = mul(pc.viewProj, worldPos);
    outv.worldNormal = worldNormal;
    outv.color = inst.color;
    return outv;
}

[shader("fragment")]
float4 fs_main(VSOutput input) : SV_Target0
{
    float3 N = normalize(input.worldNormal);
    float3 L = normalize(-pc.lightDir.xyz);
    float ndotl = max(dot(N, L), 0.0);

    float3 sky = float3(0.14, 0.22, 0.36);
    float3 ground = float3(0.04, 0.04, 0.06);
    float3 hemi = lerp(ground, sky, N.y * 0.5 + 0.5);

    float3 hdr = input.color.rgb * (ndotl * 2.2 + 0.15) + hemi * 0.45;
    return float4(hdr, 1.0);
}
