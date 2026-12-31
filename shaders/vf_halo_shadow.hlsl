#include "vf_common.hlsli"

static const int kHaloTaps = 32;
static const float kHaloTapRadiusPerHeight = 0.04;
static const float kGoldenAngle = 2.39996323;

float4 cCelestial : register(c9);

sampler2D sDepth : register(s0);
sampler2D sPreviousShadow : register(s1);

float2 CelestialPixel()
{
    return cCelestial.xy;
}

float ObservationWeight()
{
    return cCelestial.z;
}

float2 HaloTapOffset(int tap)
{
    float angle = tap * kGoldenAngle;
    return sqrt((tap + 0.5) / kHaloTaps) * float2(cos(angle), sin(angle));
}

float2 ObservedShadow(float2 centre)
{
    float radius = kHaloTapRadiusPerHeight * ViewportSize().y;
    float hidden = 0;
    float farthestViewZ = 0;
    [unroll] for (int tap = 0; tap < kHaloTaps; tap++)
    {
        float2 pixel = clamp(centre + HaloTapOffset(tap) * radius, ViewportOrigin(),
                             ViewportOrigin() + ViewportSize() - 1);
        float depth = SampleDepth(sDepth, pixel);
        float world = IsSky(depth) ? 0 : 1;
        hidden += world;
        farthestViewZ = max(farthestViewZ, world * LinearDepth(depth));
    }
    return float2(hidden / kHaloTaps, farthestViewZ * length(ViewRayAtUnitDepth(centre)));
}

float4 main() : COLOR0
{
    float2 previous = tex2Dlod(sPreviousShadow, float4(0.5, 0.5, 0, 0)).xy;
    float2 centre = CelestialPixel();
    [branch] if (OutsideViewport(centre))
        return float4(previous.x * (1 - ObservationWeight()), previous.y, 0, 1);
    float2 observed = ObservedShadow(centre);
    float share = lerp(previous.x, observed.x, ObservationWeight());
    float followed = previous.y > 0 ? lerp(previous.y, observed.y, ObservationWeight()) : observed.y;
    return float4(share, observed.x > 0 ? followed : previous.y, 0, 1);
}
