struct InstanceGpuData
{
    float4x4 model;
    float4 color;
    float4 basePosAndPhase;
};

[[vk::binding(0, 0)]]
RWStructuredBuffer<InstanceGpuData> gInstances;

struct FieldPushConstants
{
    float time;
    float amplitude;
    uint instanceCount;
    uint _pad;
};

[[vk::push_constant]]
ConstantBuffer<FieldPushConstants> pc;

[shader("compute")]
[numthreads(64, 1, 1)]
void cs_main(uint3 tid : SV_DispatchThreadID)
{
    uint idx = tid.x;
    if (idx >= pc.instanceCount)
        return;

    InstanceGpuData inst = gInstances[idx];
    float phase = inst.basePosAndPhase.w;
    float wave = sin(pc.time * 2.2 + phase + inst.basePosAndPhase.x * 0.45 + inst.basePosAndPhase.z * 0.45);

    // Modulate Y offset and emissive accent in GPU buffer consumed by geometry pass
    inst.model[1][3] = inst.basePosAndPhase.y + wave * pc.amplitude;

    float heat = 0.5 + 0.5 * wave;
    float3 cool = float3(0.16, 0.58, 0.96);
    float3 warm = float3(0.95, 0.48, 0.18);
    inst.color.rgb = lerp(cool, warm, heat);
    inst.color.a = 1.0;

    gInstances[idx] = inst;
}
