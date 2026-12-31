static const float kSkyLowerBandElevation = 0.06;
static const float kSkyUpperBandElevation = 0.15;
static const float kSkyMiddleElevation = 0.35;
static const float kSkyTopElevation = 0.8;
static const float kSkyHitDepthFraction = 0.99;

float3 ReflectedDirection(float3 V, float3 N)
{
    float3 r = reflect(-V, N);
    return float3(r.xy, abs(r.z));
}

float3 ReflectionRayNormal(float2 slope)
{
    return normalize(float3(-slope * ReflectionWaviness(), 1));
}

float3 SkyColour(float elevation)
{
    float3 colour = lerp(cSkyHorizon.rgb, cSkyLowerBand.rgb, smoothstep(0, kSkyLowerBandElevation, elevation));
    colour = lerp(colour, cSkyUpperBand.rgb, smoothstep(kSkyLowerBandElevation, kSkyUpperBandElevation, elevation));
    colour = lerp(colour, cSkyMiddle.rgb, smoothstep(kSkyUpperBandElevation, kSkyMiddleElevation, elevation));
    return lerp(colour, cSkyTop.rgb, smoothstep(kSkyMiddleElevation, kSkyTopElevation, elevation));
}

#if SSR_STEPS > 0
static const int kReflectionSteps = SSR_STEPS;
static const int kReflectionRefinements = 4;
static const float kMinReflectionViewZ = 1e-3;
static const float kMinInverseViewZ = 1e-8;
static const float kMinScreenStep = 1e-6;
static const float kReflectionThicknessYards = 1.5;
static const float kReflectionRelativeThickness = 0.05;
static const float kNoReflectionHit = 2;
static const float kAwayFromCameraFadeEnd = 0.1;
static const float kEdgeFadeWidth = 0.15;
static const float kOccluderBeyondWaterFraction = 0.9;
static const float kThinOccluderTexels = 3;

struct ReflectionRay
{
    float2 startPixel;
    float2 vanishingPixel;
    float startInverseZ;
};

float3 WorldToViewDirection(float3 direction)
{
    return float3(dot(direction, cViewToWorld[0].xyz), dot(direction, cViewToWorld[1].xyz),
                  dot(direction, cViewToWorld[2].xyz));
}

float2 ViewDirectionToPixel(float3 viewDirection)
{
    return NdcToPixel(viewDirection.xy / viewDirection.z * ViewToNdcScale() + ViewToNdcOffset());
}

float RayViewZ(ReflectionRay ray, float s)
{
    return 1 / max(ray.startInverseZ * (1 - s), kMinInverseViewZ);
}

float2 RayUv(ReflectionRay ray, float s)
{
    return CopyUv(lerp(ray.startPixel, ray.vanishingPixel, s));
}

float AxisExtent(float start, float rise, float low, float high)
{
    return rise < 0 ? (low - start) / rise : (high - start) / max(rise, kMinScreenStep);
}

float OnScreenExtent(ReflectionRay ray)
{
    float2 rise = ray.vanishingPixel - ray.startPixel;
    float2 low = ViewportOrigin();
    float2 high = low + ViewportSize();
    float horizontal = AxisExtent(ray.startPixel.x, rise.x, low.x, high.x);
    float vertical = AxisExtent(ray.startPixel.y, rise.y, low.y, high.y);
    return saturate(min(horizontal, vertical));
}

float ScreenEdgeFade(float2 uv)
{
    float2 edgeDistance = min(uv, 1 - uv);
    return smoothstep(0, kEdgeFadeWidth, min(edgeDistance.x, edgeDistance.y));
}

float NearestReflectedViewZ(WaterPixel w)
{
    return kOccluderBeyondWaterFraction * w.waterZ;
}

bool ThinOccluderAt(float2 uv, float hitZ)
{
    float behind = hitZ + max(kReflectionThicknessYards, hitZ * kReflectionRelativeThickness);
    float2 step = kThinOccluderTexels / ViewportSize();
    float left = CopiedViewDepth(sSceneDepth, uv - float2(step.x, 0));
    float right = CopiedViewDepth(sSceneDepth, uv + float2(step.x, 0));
    float up = CopiedViewDepth(sSceneDepth, uv - float2(0, step.y));
    float down = CopiedViewDepth(sSceneDepth, uv + float2(0, step.y));
    return min(left, right) > behind || min(up, down) > behind;
}

bool RayBehindReflectableScene(ReflectionRay ray, float s, float nearestReflectedZ)
{
    float2 uv = RayUv(ray, s);
    float sceneZ = CopiedViewDepth(sSceneDepth, uv);
    bool behind = RayViewZ(ray, s) > sceneZ && sceneZ > nearestReflectedZ;
    [branch] if (behind)
        behind = !ThinOccluderAt(uv, sceneZ);
    return behind;
}

float4 ScreenReflectionAt(ReflectionRay ray, float s, float weight, out float2 hitUv)
{
    hitUv = RayUv(ray, s);
    return float4(GammaToLinear(tex2Dlod(sSceneColour, float4(hitUv, 0, 0)).rgb), weight * ScreenEdgeFade(hitUv));
}

float4 TraceScreenReflection(WaterPixel w, float2 pixel, float3 R, out float2 hitUv)
{
    hitUv = 0;
    float3 viewDirection = WorldToViewDirection(R);
    [branch] if (viewDirection.z < kMinReflectionViewZ)
        return 0;
    ReflectionRay ray;
    ray.startPixel = pixel;
    ray.vanishingPixel = ViewDirectionToPixel(viewDirection);
    ray.startInverseZ = 1 / w.waterZ;
    float extent = OnScreenExtent(ray);
    float nearestReflectedZ = NearestReflectedViewZ(w);
    float previous = 0;
    float front = 0;
    float behind = kNoReflectionHit;
    float hidden = kNoReflectionHit;
    float lastReflectable = kNoReflectionHit;
    [loop] for (int step = 1; step <= kReflectionSteps; ++step)
    {
        [branch] if (behind == kNoReflectionHit)
        {
            float s = extent * step / kReflectionSteps;
            float2 uv = RayUv(ray, s);
            float sceneZ = CopiedViewDepth(sSceneDepth, uv);
            float thickness = max(kReflectionThicknessYards, sceneZ * kReflectionRelativeThickness);
            bool reflectable = sceneZ > nearestReflectedZ;
            bool beyond = RayViewZ(ray, s) > sceneZ && reflectable;
            [branch] if (beyond)
                beyond = !ThinOccluderAt(uv, sceneZ);
            bool crossed = beyond && RayViewZ(ray, previous) < sceneZ + thickness;
            hidden = beyond && hidden == kNoReflectionHit ? s : hidden;
            lastReflectable = reflectable ? s : lastReflectable;
            front = crossed ? previous : front;
            behind = crossed ? s : behind;
            previous = s;
        }
    }
    float weight = smoothstep(kMinReflectionViewZ, kAwayFromCameraFadeEnd, viewDirection.z);
    [branch] if (behind == kNoReflectionHit)
    {
        [branch] if (hidden == kNoReflectionHit && lastReflectable == kNoReflectionHit)
            return 0;
        return ScreenReflectionAt(ray, hidden == kNoReflectionHit ? lastReflectable : hidden, weight, hitUv);
    }
    [loop] for (int refinement = 0; refinement < kReflectionRefinements; ++refinement)
    {
        float middle = 0.5 * (front + behind);
        bool middleBehind = RayBehindReflectableScene(ray, middle, nearestReflectedZ);
        front = middleBehind ? front : middle;
        behind = middleBehind ? middle : behind;
    }
    return ScreenReflectionAt(ray, behind, weight, hitUv);
}
#else
float4 TraceScreenReflection(WaterPixel w, float2 pixel, float3 R, out float2 hitUv)
{
    hitUv = 0;
    return 0;
}
#endif

static const int kReflectionFogLayers = 4;
static const int kReflectionFogLayerRegisters = 5;
static const float kMinPhaseDistance = 1e-6;
static const float kMinProfileHeightSpan = 1e-3;
static const float kMinExponentSpan = 1e-2;
static const float kMinPathLength = 1e-3;

struct ReflectedPath
{
    float from;
    float to;
    float startHeight;
    float heightPerYard;
    float skyRise;
    float cosToLight;
};

float ReflectionFogCurveIntegral(float4 curve, float distance)
{
    float travelled = max(distance - curve.x, 0);
    float range = ReflectionFogCurveRange();
    float ramp = saturate(travelled / range);
    float exponent = curve.w + 1;
    return travelled + curve.z * (range * pow(ramp, exponent) / exponent + max(travelled - range, 0));
}

float LogHeightProfile(float4 height, float worldHeight)
{
    return min((height.x - worldHeight) * height.y, 0) + min((worldHeight - height.z) * height.w, 0);
}

float MeanExpAlongRamp(float2 fromLogAndExp, float2 toLogAndExp)
{
    float logSpan = toLogAndExp.x - fromLogAndExp.x;
    return abs(logSpan) < kMinExponentSpan ? fromLogAndExp.y * (1 + 0.5 * logSpan)
                                           : (toLogAndExp.y - fromLogAndExp.y) / logSpan;
}

float2 HeightProfileLogAndExp(float4 height, float worldHeight)
{
    float logProfile = LogHeightProfile(height, worldHeight);
    return float2(logProfile, exp(logProfile));
}

float MeanHeightProfile(float4 height, float lowHeight, float highHeight)
{
    float heightSpan = highHeight - lowHeight;
    float firstKink = clamp(min(height.x, height.z), lowHeight, highHeight);
    float secondKink = clamp(max(height.x, height.z), lowHeight, highHeight);
    float2 atLow = HeightProfileLogAndExp(height, lowHeight);
    float2 atFirstKink = HeightProfileLogAndExp(height, firstKink);
    float2 atSecondKink = HeightProfileLogAndExp(height, secondKink);
    float2 atHigh = HeightProfileLogAndExp(height, highHeight);
    float integral = (firstKink - lowHeight) * MeanExpAlongRamp(atLow, atFirstKink) +
                     (secondKink - firstKink) * MeanExpAlongRamp(atFirstKink, atSecondKink) +
                     (highHeight - secondKink) * MeanExpAlongRamp(atSecondKink, atHigh);
    return heightSpan < kMinProfileHeightSpan ? atLow.y : integral / heightSpan;
}

float ReflectionFogPhase(float4 scattering, float cosToLight)
{
    float g = scattering.x;
    float r = (1 - g) / sqrt(max(1 + g * g - 2 * g * cosToLight, kMinPhaseDistance));
    return lerp(r * r * r, 1, scattering.y);
}

float PathHeight(ReflectedPath path, float distance)
{
    return path.startHeight + path.heightPerYard * (distance - path.from);
}

float4 ReflectedPathFog(ReflectedPath path)
{
    float3 inscatter = 0;
    float opticalDepth = 0;
    [unroll] for (int j = 0; j < kReflectionFogLayers; ++j)
    {
        float4 curve = cReflectionFogLayers[j * kReflectionFogLayerRegisters];
        float4 height = cReflectionFogLayers[j * kReflectionFogLayerRegisters + 1];
        float3 emissive = cReflectionFogLayers[j * kReflectionFogLayerRegisters + 2].rgb;
        float3 diffuse = cReflectionFogLayers[j * kReflectionFogLayerRegisters + 3].rgb;
        float4 scattering = cReflectionFogLayers[j * kReflectionFogLayerRegisters + 4];
        float start = max(path.from, curve.x);
        float end = min(path.to, scattering.z);
        [branch] if (curve.y <= 0 || end <= start)
            continue;
        float span = ReflectionFogCurveIntegral(curve, end) - ReflectionFogCurveIntegral(curve, start);
        float startHeight = PathHeight(path, start);
        float endHeight = PathHeight(path, end);
        float profile = MeanHeightProfile(height, min(startHeight, endHeight), max(startHeight, endHeight));
        float layerDepth = curve.y * span * profile * exp(-path.skyRise * scattering.w);
        inscatter += (diffuse * ReflectionFogPhase(scattering, path.cosToLight) + emissive) * layerDepth;
        opticalDepth += layerDepth;
    }
    float transmittance = exp(-opticalDepth);
    return float4(opticalDepth > 0 ? inscatter / opticalDepth * (1 - transmittance) : 0, transmittance);
}

ReflectedPath SkyReflectionPath(WaterPixel w, float3 R)
{
    ReflectedPath path;
    path.from = w.cameraDistance;
    path.to = max(ReflectionFogSkyEnd(), w.cameraDistance);
    path.startHeight = w.position.z;
    path.heightPerYard = max(R.z, 0);
    path.skyRise = path.heightPerYard;
    path.cosToLight = dot(R, ToLight());
    return path;
}

ReflectedPath SurfaceReflectionPath(WaterPixel w, float3 R, float2 hitUv, float hitZ)
{
    float2 hitPixel = ViewportOrigin() + hitUv * ViewportSize();
    float3 hit = CameraPositionWorld() + ViewToWorldDirection(ViewRayAtUnitDepth(hitPixel)) * hitZ;
    float pathLength = distance(hit, w.position);
    ReflectedPath path;
    path.from = w.cameraDistance;
    path.to = w.cameraDistance + pathLength;
    path.startHeight = w.position.z;
    path.heightPerYard = (hit.z - w.position.z) / max(pathLength, kMinPathLength);
    path.skyRise = 0;
    path.cosToLight = dot(R, ToLight());
    return path;
}

float3 FoggedSkyReflection(WaterPixel w, float3 R, float3 sky)
{
    [branch] if (!ReflectionFogActive())
        return sky;
    float4 fog = ReflectedPathFog(SkyReflectionPath(w, R));
    return sky * fog.a + fog.rgb;
}

float GlintFogTransmittance(WaterPixel w, float3 L)
{
    [branch] if (!ReflectionFogActive())
        return 1;
    return ReflectedPathFog(SkyReflectionPath(w, L)).a;
}

float3 FoggedScreenReflection(WaterPixel w, float3 R, float3 colour, float2 hitUv)
{
    [branch] if (!ReflectionFogActive())
        return colour;
    float hitZ = CopiedViewDepth(sSceneDepth, hitUv);
    ReflectedPath path = SkyReflectionPath(w, R);
    [flatten] if (hitZ < kSkyHitDepthFraction * MaxFogDistance())
        path = SurfaceReflectionPath(w, R, hitUv, hitZ);
    float4 fog = ReflectedPathFog(path);
    return colour * fog.a + fog.rgb;
}
