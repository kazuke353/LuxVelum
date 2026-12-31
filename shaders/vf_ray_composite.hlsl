#include "vf_composite.hlsli"

float4 main(float2 pixelIndex : VPOS) : COLOR0
{
    float2 pixel = pixelIndex + 0.5;
    float2 viewportUv = (pixel - ViewportOrigin()) / ViewportSize();
    float3 scene = tex2Dlod(sSceneBeforeFog, float4(viewportUv, 0, 0)).rgb;
    float depth = SampleDepth(sDepth, pixel);
    float3 godRays = GodRaysFadedOverTheCharacterEdge(viewportUv, pixel, depth);
    return float4(DitheredForDisplay(BlendGodRays(scene, godRays), pixel), 1);
}
