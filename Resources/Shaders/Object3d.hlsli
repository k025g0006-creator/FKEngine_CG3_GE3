cbuffer ShadowData : register(b5)
{
    float4x4 lightViewProjection;
    float shadowStrength;
    float filterStep;
    float shadowTexelSize;
    uint shadowFilterSamples;
};

struct VertexShaderOutput
{
    float4 position : SV_Position;
    float2 texcoord : TEXCOORD0;
    float3 normal : NORMAL0;
    float3 worldPosition : POSITION0;
};
