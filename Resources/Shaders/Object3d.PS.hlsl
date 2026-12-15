#include "object3d.hlsli"

struct Material
{
    float4 color;
    int32_t enableLighting;
    float4x4 uvTransform;
    float32_t shininess; // 光沢度
    float32_t3 specularColor; // 物体の鏡面反射色
    int32_t useBlinnPhong; // 1:Blinn-Phong、0:Phong
};

struct DirectionalLight
{
    float4 color;
    float3 direction;
    float intensity;
};

struct PointLight
{
    float4 color;
    float3 position;
    float intensity;
    float radius;
    float decay;
    float2 padding;
};

struct SpotLight
{
    float4 color;
    float3 position;
    float intensity;
    float3 direction;
    float distance;
    float decay;
    float cosAngle;
    float cosFalloffStart;
    float padding;
};

ConstantBuffer<Material> gMaterial : register(b0);

ConstantBuffer<DirectionalLight> gDirectionalLight : register(b1);

// カメラのワールド位置（C++側のCameraForGPUと並びを合わせる）
struct Camera
{
    float32_t3 worldPosition;
};
ConstantBuffer<Camera> gCamera : register(b2);
ConstantBuffer<PointLight> gPointLight : register(b3);
ConstantBuffer<SpotLight> gSpotLight : register(b4);

Texture2D<float4> gTexture : register(t0);
SamplerState gSampler : register(s0);
Texture2D<float> shadowMap : register(t1);
SamplerComparisonState shadowSampler : register(s1);

float DirectionalVisibility(float3 worldPosition, float ndotl)
{
    if (shadowStrength <= 0.0f || ndotl <= 0.0f) { return 1.0f; }
    float3 projected = mul(float4(worldPosition, 1.0f), lightViewProjection).xyz;
    float2 uv = projected.xy * float2(0.5f, -0.5f) + 0.5f;
    if (any(uv < 0) || any(uv > 1) || projected.z <= 0 || projected.z >= 1) { return 1.0f; }

    float depth = projected.z - shadowTexelSize * (0.18f + 0.7f * (1.0f - ndotl));
    float visibility = 0;
    // The comparison sampler already interpolates neighboring depth tests.
    [branch] if (shadowFilterSamples == 1) {
        visibility = shadowMap.SampleCmpLevelZero(shadowSampler, uv, depth);
    } else if (shadowFilterSamples == 4) {
        [unroll] for (int y = -1; y <= 1; y += 2) {
            [unroll] for (int x = -1; x <= 1; x += 2) {
                float2 offset = float2(x, y) * (0.75f * filterStep);
                visibility += shadowMap.SampleCmpLevelZero(shadowSampler, uv + offset, depth);
            }
        }
        visibility *= 0.25f;
    } else {
        [unroll] for (int y = -1; y <= 1; ++y) {
            [unroll] for (int x = -1; x <= 1; ++x) {
                visibility += shadowMap.SampleCmpLevelZero(shadowSampler, uv + float2(x, y) * filterStep, depth);
            }
        }
        visibility /= 9.0f;
    }
    float2 edge = min(uv, 1.0f - uv);
    float fade = smoothstep(0.0f, 0.04f, min(edge.x, edge.y));
    return lerp(1.0f, visibility, saturate(shadowStrength) * fade);
}


struct PixelShaderOutput
{
    float4 color : SV_TARGET0;
};

PixelShaderOutput main(VertexShaderOutput input)
{
    PixelShaderOutput output;

    // 物体表面からカメラ（視点）への方向。鏡面反射などで使う
    float32_t3 toEye = normalize(gCamera.worldPosition - input.worldPosition);

    float4 transformedUV = mul(float4(input.texcoord, 0.0f, 1.0f), gMaterial.uvTransform);

    float4 textureColor = gTexture.Sample(gSampler, transformedUV.xy);

    if (gMaterial.enableLighting != 0)
    {
        float32_t3 normal = normalize(input.normal);
        float3 lightDir = gDirectionalLight.direction / max(length(gDirectionalLight.direction), 0.0001f);
        float ndotl = saturate(dot(normal, -lightDir));
        float visibility = DirectionalVisibility(input.worldPosition, ndotl);
        float3 albedo = gMaterial.color.rgb * textureColor.rgb;
        float3 ambient = albedo * lerp(float3(0.045, 0.04, 0.035), float3(0.16, 0.18, 0.21), normal.y * 0.5 + 0.5);
        float3 diffuse = albedo * gDirectionalLight.color.rgb * ndotl * gDirectionalLight.intensity;
        float specularPow;
        if (gMaterial.useBlinnPhong != 0)
        {
            // Blinn-Phong。ライトへの方向とカメラへの方向の中間(HalfVector)と、法線の内積で求める
            float32_t3 halfVector = normalize(-lightDir + toEye);
            float NdotH = dot(normal, halfVector);
            specularPow = pow(saturate(NdotH), gMaterial.shininess);
        }
        else
        {
            // Phong。入射光の反射ベクトルと、カメラへの方向の内積で求める
            float32_t3 reflectLight = reflect(lightDir, normal);
            float RdotE = dot(reflectLight, toEye);
            specularPow = pow(saturate(RdotE), gMaterial.shininess);
        }
        // 物体の鏡面反射色はMaterialで設定する
        float32_t3 specular = gDirectionalLight.color.rgb * gDirectionalLight.intensity * specularPow * gMaterial.specularColor;

        output.color.rgb = ambient + visibility * (diffuse + specular * ndotl);

        // 光が届かない領域では距離減衰と鏡面反射を計算しない。
        float3 pointLightDirection = input.worldPosition - gPointLight.position;
        float pointLightRadius = max(gPointLight.radius, 0.0001f);
        [branch] if (gPointLight.intensity > 0 && dot(pointLightDirection, pointLightDirection) < pointLightRadius * pointLightRadius)
        {
            float pointLightDistance = length(pointLightDirection);
            pointLightDirection /= max(pointLightDistance, 0.0001f);
            float32_t3 toPointLight = -pointLightDirection;
            float pointNdotL = saturate(dot(normal, toPointLight));
            float pointAttenuation = pow(
                saturate(1.0f - pointLightDistance / pointLightRadius),
                max(gPointLight.decay, 0.0001f));
            float32_t3 pointDiffuse = albedo
                * gPointLight.color.rgb * gPointLight.intensity * pointNdotL * pointAttenuation;

            // PointLightの鏡面反射。DirectionalLightと同じPhong方式を使う。
            float pointSpecularPow;
            if (gMaterial.useBlinnPhong != 0)
            {
                float32_t3 pointHalfVector = normalize(toPointLight + toEye);
                pointSpecularPow = pow(saturate(dot(normal, pointHalfVector)), gMaterial.shininess);
            }
            else
            {
                float32_t3 pointReflectLight = reflect(pointLightDirection, normal);
                pointSpecularPow = pow(saturate(dot(pointReflectLight, toEye)), gMaterial.shininess);
            }
            float32_t3 pointSpecular = gPointLight.color.rgb * gPointLight.intensity
                * pointAttenuation * pointSpecularPow * gMaterial.specularColor;
            output.color.rgb += pointDiffuse + pointSpecular;
        }

        float3 spotLightDirectionOnSurface = input.worldPosition - gSpotLight.position;
        float spotRadius = max(gSpotLight.distance, 0.0001f);
        [branch] if (gSpotLight.intensity > 0 && dot(spotLightDirectionOnSurface, spotLightDirectionOnSurface) < spotRadius * spotRadius)
        {
            float spotLightDistance = length(spotLightDirectionOnSurface);
            spotLightDirectionOnSurface /= max(spotLightDistance, 0.0001f);
            float spotCosAngle = dot(spotLightDirectionOnSurface, normalize(gSpotLight.direction));
            float spotConeCos = clamp(gSpotLight.cosAngle, -0.9999f, 0.9999f);
            // Falloff開始角はコーン境界より内側に置き、分母が0にならないようにする。
            float spotFalloffStartCos = clamp(gSpotLight.cosFalloffStart, spotConeCos + 0.0001f, 1.0f);
            float spotFalloffFactor = saturate(
                (spotCosAngle - spotConeCos) / max(spotFalloffStartCos - spotConeCos, 0.0001f));
            [branch] if (spotFalloffFactor > 0)
            {
                float spotDistanceAttenuation = pow(
                    saturate(1.0f - spotLightDistance / spotRadius),
                    max(gSpotLight.decay, 0.0001f));
                float spotAttenuation = spotDistanceAttenuation * spotFalloffFactor;
                float32_t3 toSpotLight = -spotLightDirectionOnSurface;
                float spotNdotL = saturate(dot(normal, toSpotLight));
                float32_t3 spotDiffuse = albedo
                    * gSpotLight.color.rgb * gSpotLight.intensity * spotNdotL * spotAttenuation;

                float spotSpecularPow;
                if (gMaterial.useBlinnPhong != 0)
                {
                    float32_t3 spotHalfVector = normalize(toSpotLight + toEye);
                    spotSpecularPow = pow(saturate(dot(normal, spotHalfVector)), gMaterial.shininess);
                }
                else
                {
                    float32_t3 spotReflectLight = reflect(spotLightDirectionOnSurface, normal);
                    spotSpecularPow = pow(saturate(dot(spotReflectLight, toEye)), gMaterial.shininess);
                }
                float32_t3 spotSpecular = gSpotLight.color.rgb * gSpotLight.intensity
                    * spotAttenuation * spotSpecularPow * gMaterial.specularColor;
                output.color.rgb += spotDiffuse + spotSpecular;
            }
        }
        // アルファは今まで通り
        output.color.a = gMaterial.color.a * textureColor.a;
    }
    else
    {
        output.color = gMaterial.color * textureColor;
    }

    if (output.color.a == 0.0f)
    {
        discard;
    }
    return output;
}
