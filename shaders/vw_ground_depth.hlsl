float4 cGroundCopy : register(c0);

sampler2D sDepth : register(s0);

float4 main(float2 copyTexel : VPOS) : COLOR0
{
    float2 pixel = cGroundCopy.xy + copyTexel + 0.5;
    return tex2Dlod(sDepth, float4(pixel * cGroundCopy.zw, 0, 0)).r;
}
