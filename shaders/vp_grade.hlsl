#include "vf_pixel_noise.hlsli"

float4 cGradedViewport : register(c0);
float4 cGrading : register(c1);
float4 cWorldImage : register(c2);

sampler2D sSceneBeforeGrading : register(s0);
sampler2D sGradingCurve : register(s1);

static const float kCurveEntries = 32;
static const float kContrastPivot = 0.5;

float2 ViewportOrigin()
{
    return cGradedViewport.xy;
}

float2 InverseViewportSize()
{
    return cGradedViewport.zw;
}

float GradingStrength()
{
    return cGrading.x;
}

float WorldContrast()
{
    return cWorldImage.x;
}

float WorldBrightness()
{
    return cWorldImage.y;
}

float WorldInverseGamma()
{
    return cWorldImage.z;
}

float CurveEntry(float index)
{
    return tex2Dlod(sGradingCurve, float4((index + 0.5) / kCurveEntries, 0.5, 0, 0)).r;
}

float GradedChannel(float value)
{
    float position = saturate(value) * (kCurveEntries - 1);
    float lower = floor(position);
    float upper = min(lower + 1, kCurveEntries - 1);
    return lerp(CurveEntry(lower), CurveEntry(upper), position - lower);
}

float3 Graded(float3 colour)
{
    return float3(GradedChannel(colour.r), GradedChannel(colour.g), GradedChannel(colour.b));
}

float3 ContrastedAroundThePivot(float3 colour)
{
    float3 shade = saturate(colour);
    float3 darker = kContrastPivot * pow(shade / kContrastPivot, WorldContrast());
    float3 lighter = 1 - (1 - kContrastPivot) * pow((1 - shade) / (1 - kContrastPivot), WorldContrast());
    return shade < kContrastPivot ? darker : lighter;
}

float3 AdjustedForTheWorldImage(float3 colour)
{
    float3 contrasted = ContrastedAroundThePivot(colour);
    float3 brightened = saturate(contrasted + WorldBrightness());
    return pow(brightened, WorldInverseGamma());
}

float4 main(float2 pixelIndex : VPOS) : COLOR0
{
    float2 pixel = pixelIndex + 0.5;
    float2 viewportUv = (pixel - ViewportOrigin()) * InverseViewportSize();
    float3 scene = tex2Dlod(sSceneBeforeGrading, float4(viewportUv, 0, 0)).rgb;
    float3 graded = lerp(scene, Graded(scene), GradingStrength());
    return float4(DitheredForDisplay(AdjustedForTheWorldImage(graded), pixel), 1);
}
