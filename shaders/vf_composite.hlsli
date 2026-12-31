#if SAMPLES_AUTHORED_NOISE
#define SUN_SHADOW 0
#endif
#if LOCAL_LIGHTS
#define SUN_SHADOW_RAMP 0
#endif
#include "vf_integrate.hlsli"

float4 cComposite : register(c96);
float4 cGodRayColour : register(c97);
float4 cSun : register(c98);
float4 cCharacterBox : register(c100);
float4 cCharacterFocus : register(c101);
float4 cCharacterHeights : register(c102);

sampler2D sFog : register(s1);
sampler2D sGodRays : register(s2);
sampler2D sSceneBeforeFog : register(s3);
sampler2D sCurrentMarch : register(s4);

static const float kHighlightKnee = 0.8;
static const float kSunMarkerRadius = 6;
static const float4 kSunMarkerColour = float4(1, 0, 0, 1);
static const float kDebugRadiance = 1;
static const float kDebugTransmittance = 2;
static const float kDebugLinearDepth = 3;
static const float kDebugFullResolutionMarch = 4;
static const float3 kOwnCharacterColour = float3(1, 0, 1);
static const float3 kOpenSkyColour = float3(0.25, 0.45, 0.9);
static const float3 kOccluderColour = float3(0.12, 0.12, 0.12);
static const float3 kCharacterBoxColour = float3(0, 1, 0);
static const float kCharacterBoxLineWidth = 2;
static const float kCentreCoverage = 0.5;
static const float kNeighbourCoverage = 0.125;
static const float kCharacterEdgeReach = 1;
static const float4 kFullResolutionMarchColour = float4(1, 0, 1, 1);
static bool gMarchedAtFullResolution = false;
static const float kSameSurfaceAbsoluteDepth = 0.5;
static const float kSameSurfaceRelativeDepth = 0.02;
static const float kTapPlaneRelativeDepth = 0.005;
static const float kWholeBilinearWeight = 0.999;
static const float kMaxDisplayedMarchCurvature = 2.0 / 255;
static const int kSurroundingTaps = 16;
static const float kNearestTapRelativeDepth = 0.25;

float Exposure()
{
    return cComposite.x;
}

float GodRayStrength()
{
    return cComposite.y;
}

float DebugView()
{
    return cComposite.z;
}

bool DebugViewEnabled()
{
    return DebugView() > 0.5;
}

bool DebugViewAtMost(float view)
{
    return DebugView() < view + 0.5;
}

float BlendMode()
{
    return cComposite.w;
}

bool BlendsInLinearLight()
{
    return BlendMode() > 0.5 && BlendMode() < 2.5;
}

bool BlendsOverSceneCopy()
{
    return (BlendMode() > 0.5 && BlendMode() < 1.5) || BlendMode() > 2.5;
}

float2 SunPixel()
{
    return cSun.xy;
}

bool SunMarkerEnabled()
{
    return cSun.z > 0;
}

float ClientGlowToCompensate()
{
    return cSun.w;
}

float3 GammaToLinear(float3 colour)
{
    return pow(colour, 2.2);
}

float3 LinearToGamma(float3 colour)
{
    return pow(colour, 1 / 2.2);
}

float3 RollOffHighlights(float3 colour, float3 knee)
{
    float3 span = max(1 - knee, 1e-4);
    return colour <= knee ? colour : knee + span * (1 - exp(-(colour - knee) / span));
}

float3 BeforeClientGlow(float3 onScreen, float glow)
{
    return 2 * onScreen / (1 + sqrt(1 + 4 * glow * onScreen));
}

bool SameDepthClass(float depth, float tapDepth)
{
    return IsSky(depth) == IsSky(tapDepth) && BeyondFarClip(depth) == BeyondFarClip(tapDepth);
}

struct BilinearTaps
{
    float2 baseTexel;
    float2 fraction;
    float4 currentMarch;
    float depth;
    float sameClassWeight;
    float farthestViewZ;
};

BilinearTaps GatherBilinearTaps(float2 pixel, float depth, float viewZ)
{
    float2 lowResCoord = FullPixelToLowResTexel(pixel);
    BilinearTaps taps;
    taps.baseTexel = floor(lowResCoord);
    taps.fraction = lowResCoord - taps.baseTexel;
    taps.currentMarch = 0;
    taps.depth = 0;
    taps.sameClassWeight = 0;
    taps.farthestViewZ = viewZ;
    [loop] for (int j = 0; j < 4; j++)
    {
        float2 tapOffset = float2(frac(j * 0.5) * 2, floor(j * 0.5));
        float2 tapTexel = clamp(taps.baseTexel + tapOffset, 0, LowResSize() - 1);
        float tapDepth = SampleDepth(sDepth, LowResTexelToFullPixel(tapTexel));
        float2 bilinearWeight = lerp(1 - taps.fraction, taps.fraction, tapOffset);
        float weight = bilinearWeight.x * bilinearWeight.y;
        taps.currentMarch += tex2Dlod(sCurrentMarch, float4(LowResTexelToUv(tapTexel), 0, 0)) * weight;
        taps.depth += tapDepth * weight;
        taps.sameClassWeight += SameDepthClass(depth, tapDepth) ? weight : 0;
        taps.farthestViewZ = max(taps.farthestViewZ, weight > 0 ? LinearDepth(tapDepth) : viewZ);
    }
    return taps;
}

bool PixelOnTapPlane(BilinearTaps taps, float viewZ)
{
    return taps.sameClassWeight > kWholeBilinearWeight && taps.farthestViewZ < HorizonBlendStart() &&
           abs(LinearDepth(taps.depth) - viewZ) <= viewZ * kTapPlaneRelativeDepth;
}

bool RayMeetsLocalLight(float2 pixel, float viewZ)
{
    float3 viewRay = ViewRayAtUnitDepth(pixel);
    float distancePerViewZ = length(viewRay);
    float3 viewDirection = viewRay / distancePerViewZ;
    float rayLength = viewZ * distancePerViewZ;
    bool meets = false;
    [loop] for (int index = 0; index < LocalLightCount(); ++index)
    {
        float2 chord = LoadLocalLight(index, viewDirection).chord;
        meets = meets || (chord.y > 0 && chord.x < rayLength);
    }
    return meets;
}

float4 DisplayedCurrentMarch(float2 lowResTexel)
{
    float2 uv = LowResTexelToUv(clamp(lowResTexel, 0, LowResSize() - 1));
    float4 fog = tex2Dlod(sCurrentMarch, float4(uv, 0, 0));
    fog.rgb *= Exposure();
    fog.rgb = BlendsInLinearLight() ? sqrt(max(fog.rgb, 0)) : fog.rgb;
    return fog;
}

float4 DisplayedMarchCurvature(float2 firstTexel, float2 axis)
{
    float4 before = DisplayedCurrentMarch(firstTexel - axis);
    float4 first = DisplayedCurrentMarch(firstTexel);
    float4 second = DisplayedCurrentMarch(firstTexel + axis);
    float4 after = DisplayedCurrentMarch(firstTexel + 2 * axis);
    return max(abs(before - 2 * first + second), abs(first - 2 * second + after));
}

bool MarchLinearBetweenTaps(BilinearTaps taps)
{
    float4 curvature = 0;
    [loop] for (int k = 0; k < 4; k++)
    {
        float2 axis = k < 2 ? float2(0, 1) : float2(1, 0);
        float2 across = 1 - axis;
        bool secondLine = k == 1 || k == 3;
        bool interpolated = dot(taps.fraction, axis) > 0 && (!secondLine || dot(taps.fraction, across) > 0);
        float2 firstTexel = taps.baseTexel + (secondLine ? across : float2(0, 0));
        [branch] if (interpolated)
            curvature = max(curvature, DisplayedMarchCurvature(firstTexel, axis));
    }
    return max(max(curvature.r, curvature.g), max(curvature.b, curvature.a)) <= kMaxDisplayedMarchCurvature;
}

bool TapsReproduceMarch(BilinearTaps taps, float viewZ)
{
    [branch] if (!PixelOnTapPlane(taps, viewZ))
        return false;
    return MarchLinearBetweenTaps(taps);
}

bool LitCompositeUnderNoise()
{
    return kMarchesLocalLights && AnyLayerNoise();
}

bool LightOnRayNeedsFullResolution(float2 pixel, float viewZ)
{
    [branch] if (!kMarchesLocalLights || LitCompositeUnderNoise())
        return false;
    return RayMeetsLocalLight(pixel, viewZ);
}

float4 FilteredFogBetweenTaps(BilinearTaps taps)
{
    float4 fog = 0;
    [loop] for (int j = 0; j < 4; j++)
    {
        float2 tapOffset = float2(frac(j * 0.5) * 2, floor(j * 0.5));
        float2 tapTexel = clamp(taps.baseTexel + tapOffset, 0, LowResSize() - 1);
        float2 bilinearWeight = lerp(1 - taps.fraction, taps.fraction, tapOffset);
        fog += tex2Dlod(sFog, float4(LowResTexelToUv(tapTexel), 0, 0)) * bilinearWeight.x * bilinearWeight.y;
    }
    return fog;
}

bool SameSurfaceTap(float depth, float viewZ, float tapDepth, float tapViewZ)
{
    return SameDepthClass(depth, tapDepth) &&
           abs(tapViewZ - viewZ) <= max(kSameSurfaceAbsoluteDepth, viewZ * kSameSurfaceRelativeDepth);
}

bool InnerBilinearTap(float2 offset)
{
    return all(offset >= 1) && all(offset <= 2);
}

float4 SameSurfaceFogAroundFootprint(float2 pixel, float depth, float viewZ)
{
    float2 lowResCoord = FullPixelToLowResTexel(pixel);
    float2 firstTexel = floor(lowResCoord) - 1;
    float4 weightedFog = 0;
    float weightSum = 0;
    float2 nearestDepthTexel = 0;
    float nearestRelativeDepth = kNearestTapRelativeDepth;
    [loop] for (int j = 0; j < kSurroundingTaps; j++)
    {
        float2 offset = float2(frac(j * 0.25) * 4, floor(j * 0.25));
        float2 tapTexel = clamp(firstTexel + offset, 0, LowResSize() - 1);
        float tapDepth = SampleDepth(sDepth, LowResTexelToFullPixel(tapTexel));
        float tapViewZ = LinearDepth(tapDepth);
        float2 toTap = tapTexel - lowResCoord;
        float relativeDepth = abs(tapViewZ - viewZ) / max(viewZ, 1e-3);
        bool sameClass = SameDepthClass(depth, tapDepth);
        float weight = !InnerBilinearTap(offset) && SameSurfaceTap(depth, viewZ, tapDepth, tapViewZ)
            ? 1 / ((1e-3 + relativeDepth) * (1 + dot(toTap, toTap)))
            : 0;
        [branch] if (weight > 0)
            weightedFog += tex2Dlod(sFog, float4(LowResTexelToUv(tapTexel), 0, 0)) * weight;
        weightSum += weight;
        [flatten] if (sameClass && relativeDepth < nearestRelativeDepth)
        {
            nearestRelativeDepth = relativeDepth;
            nearestDepthTexel = tapTexel;
        }
    }
    [branch] if (weightSum > 1e-6)
        return weightedFog / weightSum;
    [branch] if (nearestRelativeDepth < kNearestTapRelativeDepth)
        return tex2Dlod(sFog, float4(LowResTexelToUv(nearestDepthTexel), 0, 0));
    return -1;
}

float4 FogWithoutMatchingTap(float2 pixel, float depth, float viewZ)
{
    [branch] if (!LightOnRayNeedsFullResolution(pixel, viewZ))
    {
        BilinearTaps taps = GatherBilinearTaps(pixel, depth, viewZ);
        [branch] if (LitCompositeUnderNoise())
        {
            [branch] if (PixelOnTapPlane(taps, viewZ))
                return FilteredFogBetweenTaps(taps);
        }
        else
        {
            [branch] if (TapsReproduceMarch(taps, viewZ))
                return taps.currentMarch;
        }
    }
    float4 surroundingFog = kMarchesLocalLights ? SameSurfaceFogAroundFootprint(pixel, depth, viewZ) : -1;
    [branch] if (surroundingFog.a >= 0)
        return surroundingFog;
    gMarchedAtFullResolution = true;
    return IntegrateFogAtDepth(pixel, depth, 0.5);
}

float4 DepthAwareUpsample(float2 pixel, float depth, float viewZ)
{
    float2 lowResCoord = FullPixelToLowResTexel(pixel);
    float2 baseTexel = floor(lowResCoord);
    float2 bilinearFraction = lowResCoord - baseTexel;

    float4 weightedFog = 0;
    float weightSum = 0;
    [loop] for (int j = 0; j < 4; j++)
    {
        float2 tapOffset = float2(frac(j * 0.5) * 2, floor(j * 0.5));
        float2 tapTexel = clamp(baseTexel + tapOffset, 0, LowResSize() - 1);
        float tapDepth = SampleDepth(sDepth, LowResTexelToFullPixel(tapTexel));
        float tapViewZ = LinearDepth(tapDepth);
        float2 bilinearWeight = lerp(1 - bilinearFraction, bilinearFraction, tapOffset);
        float relativeDepthDifference = abs(tapViewZ - viewZ) / max(viewZ, 1e-3);
        float weight = SameSurfaceTap(depth, viewZ, tapDepth, tapViewZ) ?
            bilinearWeight.x * bilinearWeight.y / (1e-3 + relativeDepthDifference) : 0;
        weightedFog += tex2Dlod(sFog, float4(LowResTexelToUv(tapTexel), 0, 0)) * weight;
        weightSum += weight;
    }
    [branch] if (weightSum > 1e-6)
        return weightedFog / weightSum;
    return FogWithoutMatchingTap(pixel, depth, viewZ);
}

bool OnTheCharacterAt(float2 pixel)
{
    float2 clamped = clamp(pixel, ViewportOrigin() + 0.5, ViewportOrigin() + ViewportSize() - 0.5);
    return OnTheOwnCharacter(clamped, SampleDepth(sDepth, clamped), cCharacterBox, cCharacterFocus, cCharacterHeights);
}

float CharacterCoverage(float2 pixel, float depth)
{
    bool centre = OnTheOwnCharacter(pixel, depth, cCharacterBox, cCharacterFocus, cCharacterHeights);
    if (any(pixel < cCharacterBox.xy - kCharacterEdgeReach) || any(pixel > cCharacterBox.zw + kCharacterEdgeReach))
        return centre ? 1 : 0;
    float coverage = centre ? kCentreCoverage : 0;
    coverage += OnTheCharacterAt(pixel + float2(-1, 0)) ? kNeighbourCoverage : 0;
    coverage += OnTheCharacterAt(pixel + float2(1, 0)) ? kNeighbourCoverage : 0;
    coverage += OnTheCharacterAt(pixel + float2(0, -1)) ? kNeighbourCoverage : 0;
    coverage += OnTheCharacterAt(pixel + float2(0, 1)) ? kNeighbourCoverage : 0;
    return coverage;
}

float3 GodRaysAt(float2 viewportUv)
{
    return tex2Dlod(sGodRays, float4(viewportUv, 0, 0)).rgb * cGodRayColour.rgb * GodRayStrength();
}

float3 DisplaySpaceGodRays(float2 viewportUv, float2 pixel, float depth)
{
    float3 godRays = 0;
    [branch] if (GodRayStrength() > 0)
    {
        [branch] if (!OnTheOwnCharacter(pixel, depth, cCharacterBox, cCharacterFocus, cCharacterHeights))
            godRays = GodRaysAt(viewportUv);
    }
    return godRays;
}

float3 GodRaysFadedOverTheCharacterEdge(float2 viewportUv, float2 pixel, float depth)
{
    float3 godRays = 0;
    [branch] if (GodRayStrength() > 0)
    {
        float uncovered = 1 - CharacterCoverage(pixel, depth);
        [branch] if (uncovered > 0)
            godRays = GodRaysAt(viewportUv) * uncovered;
    }
    return godRays;
}

float3 BlendGodRays(float3 colour, float3 godRays)
{
    [branch] if (GodRayStrength() > 0)
    {
        float glow = ClientGlowToCompensate();
        float3 displayed = colour * (1 + glow * colour);
        displayed += max(1 - displayed, 0) * (1 - exp(-max(godRays, 0)));
        colour = BeforeClientGlow(displayed, glow);
    }
    return colour;
}

float3 FogSceneColour(float3 scene, float4 fog)
{
    [branch] if (!BlendsInLinearLight())
    {
        float3 fogColour = RollOffHighlights(fog.rgb / max(fog.a, 1e-4), kHighlightKnee);
        float3 colour = scene * (1 - fog.a) + fogColour * fog.a;
        return colour;
    }
    scene = GammaToLinear(scene);
    float3 colour = LinearToGamma(RollOffHighlights(scene * (1 - fog.a) + fog.rgb, max(kHighlightKnee, scene)));
    [branch] if (ClientGlowToCompensate() > 0)
        colour = lerp(colour, BeforeClientGlow(colour, ClientGlowToCompensate()), fog.a);
    return colour;
}

float4 BlendOverSceneCopy(float2 pixel, float2 viewportUv, float4 fog, float3 godRays)
{
    float3 scene = tex2Dlod(sSceneBeforeFog, float4(viewportUv, 0, 0)).rgb;
    return float4(DitheredForDisplay(BlendGodRays(FogSceneColour(scene, fog), godRays), pixel), 1);
}

float4 PremultipliedForFixedFunctionBlend(float2 pixel, float4 fog, float3 godRays, bool linearLight)
{
    float opacity = max(fog.a, 1e-4);
    float3 unpremultiplied = RollOffHighlights(fog.rgb / opacity, kHighlightKnee);
    if (linearLight)
        unpremultiplied = LinearToGamma(unpremultiplied);
    return float4(DitheredForDisplay(unpremultiplied * fog.a + godRays, pixel), fog.a);
}

bool OnTheCharacterBoxEdge(float2 pixel)
{
    float2 fromEdges = min(abs(pixel - cCharacterBox.xy), abs(pixel - cCharacterBox.zw));
    return all(pixel >= cCharacterBox.xy) && all(pixel <= cCharacterBox.zw) &&
           min(fromEdges.x, fromEdges.y) < kCharacterBoxLineWidth;
}

float3 GodRayOccluderView(float2 pixel, float depth, float3 godRays)
{
    if (OnTheCharacterBoxEdge(pixel))
        return kCharacterBoxColour;
    if (OnTheOwnCharacter(pixel, depth, cCharacterBox, cCharacterFocus, cCharacterHeights))
        return kOwnCharacterColour;
    return (IsSky(depth) ? kOpenSkyColour : kOccluderColour) + godRays;
}

float4 CompositeAtDepth(float2 pixel, float depth)
{
    float viewZ = LinearDepth(depth);
    float4 fog = DepthAwareUpsample(pixel, depth, viewZ);
    fog.rgb *= Exposure();

    float2 viewportUv = (pixel - ViewportOrigin()) / ViewportSize();
    float3 godRays = DisplaySpaceGodRays(viewportUv, pixel, depth);
    const bool linearLight = BlendsInLinearLight();

    [branch] if (DebugViewEnabled())
    {
        if (DebugViewAtMost(kDebugRadiance))
            return float4((linearLight ? LinearToGamma(saturate(fog.rgb)) : fog.rgb) + godRays, 1);
        if (DebugViewAtMost(kDebugTransmittance))
            return float4(1 - fog.aaa, 1);
        if (DebugViewAtMost(kDebugLinearDepth))
            return float4(saturate(viewZ / MaxFogDistance()).xxx, 1);
        if (DebugViewAtMost(kDebugFullResolutionMarch))
            return gMarchedAtFullResolution ? kFullResolutionMarchColour : float4(1 - fog.aaa, 1);
        return float4(GodRayOccluderView(pixel, depth, godRays), 1);
    }
    [branch] if (SunMarkerEnabled() && distance(pixel, SunPixel()) < kSunMarkerRadius)
        return kSunMarkerColour;

    [branch] if (BlendsOverSceneCopy())
        return BlendOverSceneCopy(pixel, viewportUv, fog, godRays);
    return PremultipliedForFixedFunctionBlend(pixel, fog, godRays, linearLight);
}
