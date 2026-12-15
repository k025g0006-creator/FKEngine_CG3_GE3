cbuffer Material : register(b0)
{
    float4 color;
    int enableLighting;
    float4x4 uvTransform;
};
Texture2D<float4> baseTexture : register(t0);
SamplerState baseSampler : register(s0);

void main(float4 clipPosition : SV_Position, float2 texcoord : TEXCOORD)
{
    float2 uv = mul(float4(texcoord, 0, 1), uvTransform).xy;
    if (color.a * baseTexture.Sample(baseSampler, uv).a == 0.0f) { discard; }
}
