#include "vf_common.hlsli"
#include "vw_constants.hlsli"
#include "vw_surface.hlsli"
#include "vw_optics.hlsli"
#include "vw_reflection.hlsli"

static const float kWaterIndexOfRefraction = 1.333;
static const float kDeepColumn = 1000;
static const float kMinSurfaceRise = 0.02;
static const float kSurfaceDepthTolerance = 0.98;
static const float kUnderSurfaceWaviness = 0.4;
static const float kMaxSunPhase = 6;
static const float kKeptAboveSurface = 3;
static const float kMinSunRise = 0.05;
static const float kGrazingUndersideShade = 0.25;
static const float kUndersideShadeRise = 0.5;
static const int kZoneFogSteps = 6;
static const float kOpaqueWater = 1e-3;

float UnderwaterLight()
{
    return cGlintShadow.z;
}

float DepthBelowSurface()
{
    return cGlintShadow.w;
}

float UnderwaterSun()
{
    return cRippleFade.w;
}

float3 SunInWater()
{
    float3 L = ToLight();
    float2 across = L.xy / kWaterIndexOfRefraction;
    return float3(across, sqrt(saturate(1 - dot(across, across))));
}

float3 SunThroughDepth(float3 sunInWater)
{
    return exp(-AbsorptionPerYard() * DepthBelowSurface() / max(sunInWater.z, kMinSunRise));
}

float3 MediumColour(float3 V)
{
    return lerp(TroughScatteringColour(), CrestScatteringColour(), saturate(V.z * 0.5 + 0.5));
}

float SunPhase(float3 V, float3 sunInWater)
{
    float g = ScatteringAnisotropy();
    float cosTheta = dot(V, sunInWater);
    return min((1 - g * g) / pow(max(1 + g * g - 2 * g * cosTheta, kMinPhaseDenominator), 1.5), kMaxSunPhase);
}

float3 MediumLight(float3 V)
{
    float3 sunInWater = SunInWater();
    float3 sun = SunVisibility() * SunTransmission() * SunColour() * SunThroughDepth(sunInWater);
    float3 direct = SunPhase(V, sunInWater) * sun * UnderwaterSun();
    return (IsotropicLight() + direct) * UnderwaterLight();
}

float3 MediumRadiance(float3 V)
{
    return MediumColour(V) * MediumLight(V);
}

float4 ZoneFogAlong(float3 V, float startHeight, float distance)
{
    ReflectedPath path;
    path.heightPerYard = V.z;
    path.skyRise = 0;
    path.cosToLight = dot(V, ToLight());
    float3 radiance = 0;
    float transmittance = 1;
    [loop] for (int s = 0; s < kZoneFogSteps; ++s)
    {
        [branch] if (transmittance < kOpaqueWater)
            break;
        float2 fraction = float2(s, s + 1) / kZoneFogSteps;
        path.from = distance * fraction.x * fraction.x;
        path.to = distance * fraction.y * fraction.y;
        path.startHeight = startHeight + V.z * path.from;
        float4 fog = ReflectedPathFog(path);
        radiance += transmittance * fog.rgb;
        transmittance *= fog.a;
    }
    return float4(radiance, transmittance);
}

float3 ThroughWater(float3 behind, float3 V, float distance)
{
    [branch] if (ReflectionFogActive())
    {
        float4 fog = ZoneFogAlong(V, CameraPositionWorld().z, min(distance, ReflectionFogSkyEnd()));
        return behind * fog.a + fog.rgb;
    }
    float3 transmittance = exp(-AbsorptionPerYard() * distance);
    return behind * transmittance + (1 - transmittance) * MediumRadiance(V);
}

float3 DeepWaterRadiance(float3 V, float startHeight)
{
    [branch] if (ReflectionFogActive())
        return ZoneFogAlong(V, startHeight, ReflectionFogSkyEnd()).rgb;
    return MediumRadiance(V);
}

WaterPixel SurfaceAbove(float2 pixel, float3 worldRay, float surfaceViewZ)
{
    WaterPixel w;
    w.uv = CopyUv(pixel);
    w.waterZ = surfaceViewZ;
    w.sceneZ = surfaceViewZ;
    w.groundZ = surfaceViewZ;
    w.position = CameraPositionWorld() + worldRay * surfaceViewZ;
    w.toCamera = normalize(-worldRay);
    w.cameraDistance = surfaceViewZ * length(worldRay);
    w.columnDepth = kDeepColumn;
    float3 rayStepX = ViewToWorldDirection(ViewRayAtUnitDepth(pixel + float2(1, 0))) - worldRay;
    float3 rayStepY = ViewToWorldDirection(ViewRayAtUnitDepth(pixel + float2(0, 1))) - worldRay;
    w.footprintX = PlaneFootprint(worldRay, rayStepX, surfaceViewZ);
    w.footprintY = PlaneFootprint(worldRay, rayStepY, surfaceViewZ);
    return w;
}

float UndersideShade(float cosIncident)
{
    return lerp(kGrazingUndersideShade, 1, smoothstep(0, kUndersideShadeRise, cosIncident));
}

float3 SceneAt(float2 uv)
{
    float viewZ = CopiedViewDepth(sSceneDepth, uv);
    float3 copied = tex2Dlod(sSceneColour, float4(uv, 0, 0)).rgb;
    return GammaToLinear(WithoutStockFog(copied, viewZ));
}

float3 SurfaceFromBelow(float2 pixel, float3 worldRay, float3 V, float surfaceViewZ)
{
    WaterPixel w = SurfaceAbove(pixel, worldRay, surfaceViewZ);
    WaveState waves = SampleWaves(w, FlowAt(w), float2(0, 0));
    float3 N = normalize(float3(-waves.moments.xy * kUnderSurfaceWaviness, 1));
    float3 reflected = DeepWaterRadiance(reflect(V, -N), w.position.z);
    return reflected * UndersideShade(saturate(dot(V, N)));
}

float4 main(float2 pixelIndex : VPOS) : COLOR0
{
    float2 pixel = pixelIndex + 0.5;
    float2 uv = CopyUv(pixel);
    float viewZ = CopiedViewDepth(sSceneDepth, uv);
    float3 worldRay = ViewToWorldDirection(ViewRayAtUnitDepth(pixel));
    float3 V = normalize(worldRay);
    float rayLength = length(worldRay);
    float surfaceViewZ = DepthBelowSurface() / max(worldRay.z, kMinSurfaceRise);
    bool throughSurface = DepthBelowSurface() > 0 && V.z > kMinSurfaceRise &&
                          viewZ >= surfaceViewZ * kSurfaceDepthTolerance;
    bool nearSurface = throughSurface && (viewZ - surfaceViewZ) * rayLength < kKeptAboveSurface;
    float3 colour;
    if (nearSurface)
        colour = ThroughWater(SceneAt(uv), V, surfaceViewZ * rayLength);
    else if (throughSurface)
        colour = ThroughWater(SurfaceFromBelow(pixel, worldRay, V, surfaceViewZ), V, surfaceViewZ * rayLength);
    else
        colour = ThroughWater(SceneAt(uv), V, viewZ * rayLength);
    return float4(DitheredForDisplay(LinearToGamma(colour), pixel), 1);
}
