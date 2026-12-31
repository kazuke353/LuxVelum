float4 cDepthTexel : register(c0);

sampler2D sDepth : register(s0);

float4 main(float2 texel : VPOS) : COLOR0
{
    return tex2Dlod(sDepth, float4((texel + 0.5) * cDepthTexel.xy, 0, 0)).r;
}
