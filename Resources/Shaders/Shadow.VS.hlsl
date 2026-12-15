#include "Object3d.hlsli"

cbuffer Transform : register(b0)
{
    float4x4 wvp;
    float4x4 world;
};

void main(float4 position : POSITION, float2 uv : TEXCOORD,
    out float4 clipPosition : SV_Position, out float2 texcoord : TEXCOORD)
{
    clipPosition = mul(mul(position, world), lightViewProjection);
    texcoord = uv;
}
