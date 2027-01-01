#include "skinning.hlsli"
struct Output
{
    float4 position : SV_Position;
    float3 normal : TEXCOORD0;
};

Output main(float3 p : ATTRIB0, float3 n : ATTRIB1,
            uint4 indices : ATTRIB3, float4 weights : ATTRIB4)
{
    Output result;
    float3 local;
    skin_human(p, n, indices, weights, local, result.normal);
    result.position = float4(local, 1);
    return result;
}
