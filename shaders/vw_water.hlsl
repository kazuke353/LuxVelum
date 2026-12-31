#include "vf_common.hlsli"
#include "vw_constants.hlsli"
#include "vw_surface.hlsli"
#include "vw_optics.hlsli"
#include "vw_reflection.hlsli"

static const float kDebugNormal = 1;
static const float kDebugFoamCoverage = 2;
static const float kDebugTransmittance = 3;
static const float kDebugReflection = 4;
static const float kDebugLiquidClass = 5;
static const float kDebugRipples = 6;
static const float kFirstRegionIndex = 8;
static const float3 kRegionHues = float3(0.618, 0.381, 0.237);
static const float kDebugFlowGain = 8;
static const float kDebugRippleHeightGain = 4;
static const float kDebugRippleWindowShade = 0.25;

float3 ClassColour(float waterClass)
{
    float3 primaries = saturate(1 - abs(waterClass - float3(1, 2, 3)));
    float3 generic = primaries + saturate(1 - abs(waterClass - 4)) * float3(1, 1, 0);
    return waterClass > kFirstRegionIndex - 0.5 ? frac(waterClass * kRegionHues) : generic;
}

float3 RippleColour(RippleSample ripples)
{
    float height = 0.5 + 0.5 * clamp(ripples.height * kDebugRippleHeightGain, -1, 1);
    return (height * lerp(1 - kDebugRippleWindowShade, 1, ripples.coverage)).xxx;
}

float3 FlowColour(WaterPixel w, WaterFlow flow)
{
    float2 direction = normalize(w.position.xy - flow.firstTap + float2(0, 1e-6));
    return saturate(flow.speed * kDebugFlowGain) * float3(0.5 + 0.5 * direction, 0.25);
}

float3 DebugColour(WaterPixel w, WaterFlow flow, float3 N, float4 foamAlbedo, float3 transmittance, float3 reflected,
                   RippleSample ripples)
{
    float view = WaterDebugView();
    if (view < kDebugNormal + 0.5)
        return N * 0.5 + 0.5;
    if (view < kDebugFoamCoverage + 0.5)
        return foamAlbedo.aaa;
    if (view < kDebugTransmittance + 0.5)
        return transmittance;
    if (view < kDebugReflection + 0.5)
        return LinearToGamma(reflected);
    if (view < kDebugLiquidClass + 0.5)
        return ClassColour(WaterClassIndex());
    if (view < kDebugRipples + 0.5)
        return RippleColour(ripples);
    return FlowColour(w, flow);
}

float4 main(float2 pixelIndex : VPOS) : COLOR0
{
    float2 pixel = pixelIndex + 0.5;
    WaterPixel w = ReconstructWaterPixel(pixel);
    RippleSample ripples = SampleRipples(w);
    WaterFlow flow = FlowAt(w);
    WaveState waves = SampleWaves(w, flow, ripples.slope);
    float4 foamAlbedo = FoamAlbedo(w, flow, waves);

    float3 N = normalize(float3(-waves.moments.xy, 1));
    float3 V = w.toCamera;
    float3 L = ToLight();
    float NoV = clamp(dot(N, V), kMinCosine, 1);
    float variance = SlopeVariance(waves.moments);
    float envRoughness = EnvironmentRoughness(foamAlbedo.a, variance);
    float sunRoughness = PerceptualRoughness(lerp(SunRoughnessParameter(), kFoamRoughness, foamAlbedo.a), variance);

    Refraction refraction = RefractScene(w, waves.moments.xy);
    float3 transmittance = Transmittance(refraction.pathDepth);
    float3 inscatter = InScattering(V, NoV, CrestTilt(waves.moments), waves.foam.y, w.waterZ, transmittance);
    float3 foam = FoamLight(N, waves.foam.x) * foamAlbedo.rgb;
    float3 surface = lerp(transmittance * refraction.scene, foam, foamAlbedo.a);

    float3 R = ReflectedDirection(V, ReflectionRayNormal(waves.moments.xy));
    float2 hitUv;
    float4 screenReflection = TraceScreenReflection(w, pixel, R, hitUv);
    float3 sky = 0;
    [branch] if (screenReflection.a < 1)
        sky = FoggedSkyReflection(w, R, SkyColour(R.z));
    [branch] if (screenReflection.a > 0)
        screenReflection.rgb = FoggedScreenReflection(w, R, screenReflection.rgb, hitUv);
    float3 reflected = lerp(sky, screenReflection.rgb, screenReflection.a);
    float3 environment = reflected * EnvironmentBrdf(envRoughness, NoV) * ReflectionStrength();
    float3 H = normalize(V + L);
    float surfaceAttenuation = 1 - FresnelSchlick(dot(H, V)) * SunVisibility();
    float3 sunSpecular = SunVisibility() * (1 - GlintShadowAt(w.cameraDistance)) * GlintColour() * SpecularStrength() *
                         SunGlint(sunRoughness, N, V, L) * GlintFogTransmittance(w, L);
    float3 colour = surfaceAttenuation * surface + inscatter + SoftGlint(sunSpecular) + environment;

    [branch] if (WaterDebugView() > 0.5)
        return float4(DebugColour(w, flow, N, foamAlbedo, transmittance, reflected, ripples), 1);
    float3 encoded = LinearToGamma(HueKeepingLimit(colour));
    [branch] if (StockFogApplies())
        encoded = lerp(StockFogColour(), encoded, StockFogVisibility(w.waterZ));
    encoded = lerp(refraction.copied, encoded, saturate(kShoreFadePerYard * refraction.pathDepth));
    return float4(encoded, 1);
}
