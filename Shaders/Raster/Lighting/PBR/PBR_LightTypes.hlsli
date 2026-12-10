#ifndef SASAMI_PBR_LIGHT_TYPES_HLSLI
#define SASAMI_PBR_LIGHT_TYPES_HLSLI

struct PointLight
{
    float4 posRange;
    float4 colorIntensity;
    // x: shadowIndex -- index into u_pointLightVP / u_pointShadowAtlasRect.
    //    Negative means this light casts no shadow.
    // y: sphere light radius (0 = punctual; EvalPointLight). z: IES slot (0 = none). w unused.
    float4 params;
};

struct SpotLight
{
    float4 posRange;
    float4 dirCosInner;
    float4 colorIntensity;
    // x: cosOuter
    // y: shadowIndex -- index into u_spotLightVP / u_spotShadowAtlasRect.
    //    Negative means this light casts no shadow.
    // z: sphere light radius (0 = punctual; EvalSpotLight). w: 8 * IES slot + yaw (0 = none; EvalSpotLight).
    float4 params;
};

// LTC area light (PBR_AreaLight.hlsli; C++ AreaLightGPU in LightSystemShadow.cpp).
struct AreaLight
{
    float4 centerShape;    // xyz centre, w 0 one-sided rect / 1 two-sided rect / 2 tube
    float4 axisX;          // xyz rect half width (emitting side cross(axisX, axisY)) or tube half length; w tube radius
    float4 axisY;          // xyz rect half height; w unused
    float4 colorIntensity; // rgb colour (linear), w radiance scale
};

#endif // SASAMI_PBR_LIGHT_TYPES_HLSLI
