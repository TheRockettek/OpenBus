#ifndef OPENBUS_HUMAN_SKINNING
#define OPENBUS_HUMAN_SKINNING

// Bind one buffer per posed actor. The host supplies Palette::data() in
// column-major order, with the inverse bind already included. Positions
// and normals are returned in local model space for the caller's world pass.
cbuffer HumanPose
{
    column_major float4x4 HumanJoints[13];
};

void skin_human(float3 position, float3 normal, uint4 joints, float4 weights,
                out float3 posedPosition, out float3 posedNormal)
{
    float3 p = 0.0;
    float3 n = 0.0;
    [unroll]
    for (uint k = 0; k < 4; ++k)
    {
        p += weights[k] * mul(HumanJoints[joints[k]], float4(position, 1.0)).xyz;
        n += weights[k] * mul(HumanJoints[joints[k]], float4(normal, 0.0)).xyz;
    }
    posedPosition = p;
    float normSquared = dot(n, n);
    posedNormal = normSquared > 1e-24 ? n * rsqrt(normSquared) : normal;
}
#endif
