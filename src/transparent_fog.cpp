#include "transparent_fog.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr float kFitNdcColumns[] = {-0.8f, -0.4f, 0.0f, 0.4f, 0.8f};
constexpr float kFitNdcRows[] = {-0.6f, 0.0f, 0.6f};
constexpr int kFitRays = static_cast<int>(std::size(kFitNdcColumns) * std::size(kFitNdcRows));
constexpr float kCentreWeightFalloff = 1.5f;
constexpr int kFitDepthSteps = 25;
constexpr int kProfileSteps = 32;
constexpr float kMaxFitRise = 0.26f;
constexpr float kThinNearFogTransmittance = 0.9f;
constexpr float kFogFreeTransmittance = 0.995f;
constexpr float kExtendedFitTransmittance = 0.5f;
constexpr double kMinFogSlope = -1.0e-6;
constexpr float kClampedTransmittance = 0.02f;
constexpr float kMinFogOpacity = 1.0e-4f;
constexpr float kMinFogRange = 1.0e-3f;
constexpr float kOwnFogDepthPerRadius = 2.0f;
constexpr float kTaylorOpticalDepth = 1.0e-3f;
constexpr float kHighlightKnee = 0.8f;
constexpr float kMinHighlightSpan = 1.0e-4f;
constexpr float kDisplayGamma = 2.2f;
constexpr float kMinPhaseDenominator = 1.0e-6f;
constexpr float kDistanceCurveBias = 1.0e-6f;
constexpr double kMinLineDeterminant = 1.0e-12;
constexpr float kChannelLevels = 255.0f;
constexpr int kQuadratureSamples = 2;
constexpr float kFirstQuadratureFraction = 0.2113248654f;
constexpr float kQuadratureFractionSpacing = 0.5773502692f;
constexpr float kQuadratureWeight = 0.5f;
constexpr float kMinLightDistanceSquared = 1.0e-6f;
constexpr float kMinLightFalloffDenominator = 1.0f;
constexpr float kLightBoundaryFadeRate = 4.0f;
constexpr float kMinLightRadius = 1.0e-3f;
constexpr int kMaxPieceCuts = 2 + 2 * kFogLayers + 2 * static_cast<int>(kMaxLocalPointLights);

struct FitRay
{
    float world[3];
    float distancePerViewDepth;
    float weight;
};

struct DepthSample
{
    float transmittance;
    float inScatter[3];
};

using RaySamples = DepthSample[kFitDepthSteps + 1];

struct TransmittanceProfile
{
    float stepDepth;
    float transmittance[kProfileSteps + 1];
};

struct WeightedLine
{
    double weight = 0.0;
    double x = 0.0;
    double y = 0.0;
    double xx = 0.0;
    double xy = 0.0;

    void Add(double px, double py, double w)
    {
        weight += w;
        x += w * px;
        y += w * py;
        xx += w * px * px;
        xy += w * px * py;
    }

    bool Solve(double& slope, double& intercept) const
    {
        const double determinant = weight * xx - x * x;
        if (weight <= 0.0 || std::fabs(determinant) < kMinLineDeterminant)
            return false;
        slope = (weight * xy - x * y) / determinant;
        intercept = (y - slope * x) / weight;
        return true;
    }
};

float Dot3(const float* a, const float* b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void Normalize3(float* v)
{
    const float length = std::sqrt(Dot3(v, v));
    if (length <= 0.0f)
        return;
    for (int i = 0; i < 3; ++i)
        v[i] /= length;
}

float SampleDepth(int step, float stepDepth)
{
    return static_cast<float>(step) * stepDepth;
}

float SmoothStep(float edge0, float edge1, float x)
{
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float PhaseHG(float g, float cosAngle)
{
    const float r = (1.0f - g) / std::sqrt(std::max(1.0f + g * g - 2.0f * g * cosAngle, kMinPhaseDenominator));
    return r * r * r;
}

float LayerPhase(const FogLayer& layer, float cosAngle, float haloShadow)
{
    const float hg = PhaseUnderHaloShadow(PhaseHG(layer.g, cosAngle), layer.g, haloShadow);
    return hg + (1.0f - hg) * layer.isotropic;
}

float DistanceCurve(const FogLayer& layer, float distance, float range)
{
    const float t = std::clamp(std::max(distance - layer.start, 0.0f) / range, 0.0f, 1.0f);
    return 1.0f + layer.strength * std::pow(t + kDistanceCurveBias, layer.exponent);
}

float HeightProfile(const FogLayer& layer, float height)
{
    return std::min(std::exp((layer.upperHeight - height) * layer.upperFalloff), 1.0f) *
           std::min(std::exp((height - layer.lowerHeight) * layer.lowerFalloff), 1.0f);
}

struct RayLight
{
    float cosToLight;
    float lightAboveHorizon;
    float cameraHeight;
    float rise;
    float range;
    float haloShadow;
    float haloOccluderDistance;
};

struct FitPointLights
{
    const LocalPointLight* lights = nullptr;
    uint32_t count = 0;
    float phase = 0.0f;
    float gain = 1.0f;
    float relative[kMaxLocalPointLights][3] = {};
};

const FitPointLights kNoPointLights{};
constexpr float kHostedLightDistance = 3.0f;

struct LightChord
{
    uint32_t light;
    float start;
    float end;
};

struct RayPointLights
{
    const FitPointLights* points;
    const float* direction;
    LightChord chords[kMaxLocalPointLights];
    int chordCount;
};

struct LayerPortion
{
    float start;
    float end;
    float density;
};

struct StepLayers
{
    LayerPortion portions[kFogLayers];
    int count = 0;
};

void AccumulateLayer(const FogLayer& layer, const RayLight& ray, float stepStart, float stepEnd, float* radiance,
                     float& opticalDepth, StepLayers& stepLayers)
{
    const float layerStart = std::max(stepStart, layer.start);
    const float layerLength = std::max(std::min(stepEnd, layer.endDistance) - layerStart, 0.0f);
    if (layerLength <= 0.0f || layer.density <= 0.0f)
        return;
    const float shadow = layer.shadowed * (1.0f - ray.lightAboveHorizon);
    const float shadowDensity = 1.0f + (layer.shadowDensity - 1.0f) * shadow;
    const float sampleDistance = layerStart + layerLength * 0.5f;
    const float layerOpticalDepth = layer.density * layerLength * DistanceCurve(layer, sampleDistance, ray.range) *
                                    HeightProfile(layer, ray.cameraHeight + ray.rise * sampleDistance) *
                                    shadowDensity;
    stepLayers.portions[stepLayers.count++] = {layerStart, layerStart + layerLength, layerOpticalDepth / layerLength};
    const float haloShadow = sampleDistance < ray.haloOccluderDistance ? ray.haloShadow : 0.0f;
    const float directPhase = (1.0f - shadow) * LayerPhase(layer, ray.cosToLight, haloShadow);
    for (int c = 0; c < 3; ++c)
    {
        const float emissive = layer.emissive[c] + (layer.shadowEmissive[c] - layer.emissive[c]) * shadow;
        radiance[c] += (layer.diffuse[c] * directPhase + emissive) * layerOpticalDepth;
    }
    opticalDepth += layerOpticalDepth;
}

float StepOpacity(float opticalDepth)
{
    return opticalDepth < kTaylorOpticalDepth
               ? opticalDepth * (1.0f - 0.5f * opticalDepth + opticalDepth * opticalDepth / 6.0f)
               : 1.0f - std::exp(-opticalDepth);
}

FitPointLights UploadedPointLights(const FogParams& fog, const FrameInputs& in, const StockFogFitLight& light)
{
    FitPointLights points;
    points.lights = in.localLights.pointLights;
    points.count = std::min({light.uploadedPointLights, in.localLights.pointLightCount, kMaxLocalPointLights});
    points.phase = light.pointLightPhase;
    points.gain = fog.localLightGain;
    for (uint32_t i = 0; i < points.count; ++i)
        for (int axis = 0; axis < 3; ++axis)
            points.relative[i][axis] = points.lights[i].position[axis] - in.camPos[axis];
    return points;
}

FitPointLights WithoutHostedLights(const FitPointLights& points, const float* world, LocalPointLight* kept)
{
    FitPointLights out = points;
    out.lights = kept;
    out.count = 0;
    for (uint32_t i = 0; i < points.count; ++i)
    {
        float offset[3];
        for (int axis = 0; axis < 3; ++axis)
            offset[axis] = points.lights[i].position[axis] - world[axis];
        if (Dot3(offset, offset) < kHostedLightDistance * kHostedLightDistance)
            continue;
        kept[out.count] = points.lights[i];
        for (int axis = 0; axis < 3; ++axis)
            out.relative[out.count][axis] = points.relative[i][axis];
        ++out.count;
    }
    return out;
}

RayPointLights PointLightsAlong(const FitPointLights& points, const float* direction)
{
    RayPointLights lit = {&points, direction, {}, 0};
    for (uint32_t i = 0; i < points.count; ++i)
    {
        const float* relative = points.relative[i];
        const float radius = points.lights[i].cutoff;
        const float projected = Dot3(relative, direction);
        const float perpendicularSquared = std::max(Dot3(relative, relative) - projected * projected, 0.0f);
        const float discriminant = radius * radius - perpendicularSquared;
        if (discriminant <= 0.0f)
            continue;
        const float halfChord = std::sqrt(discriminant);
        lit.chords[lit.chordCount++] = {i, projected - halfChord, projected + halfChord};
    }
    return lit;
}

float PointLightScattering(const RayPointLights& lit, uint32_t index, float distance)
{
    const LocalPointLight& light = lit.points->lights[index];
    float toLight[3];
    for (int axis = 0; axis < 3; ++axis)
        toLight[axis] = lit.points->relative[index][axis] - lit.direction[axis] * distance;
    const float distanceSquared = std::max(Dot3(toLight, toLight), kMinLightDistanceSquared);
    const float lightDistance = std::sqrt(distanceSquared);
    const float* attenuation = light.attenuation;
    const float falloff =
        1.0f / std::max(attenuation[0] + attenuation[1] * lightDistance + attenuation[2] * distanceSquared,
                        kMinLightFalloffDenominator);
    const float boundaryFade = std::clamp(
        (light.cutoff - lightDistance) * kLightBoundaryFadeRate / std::max(light.cutoff, kMinLightRadius), 0.0f, 1.0f);
    return falloff * boundaryFade * PhaseHG(lit.points->phase, Dot3(toLight, lit.direction) / lightDistance);
}

float PortionDensity(const StepLayers& stepLayers, float distance)
{
    float density = 0.0f;
    for (int i = 0; i < stepLayers.count; ++i)
        if (distance > stepLayers.portions[i].start && distance < stepLayers.portions[i].end)
            density += stepLayers.portions[i].density;
    return density;
}

bool ChordCovers(const LightChord& chord, float distance)
{
    return distance > chord.start && distance < chord.end;
}

bool ChordsMeetStep(const RayPointLights& lit, float stepStart, float stepEnd)
{
    for (int i = 0; i < lit.chordCount; ++i)
        if (lit.chords[i].start < stepEnd && lit.chords[i].end > stepStart)
            return true;
    return false;
}

int PieceCuts(const StepLayers& stepLayers, const RayPointLights& lit, float stepStart, float stepEnd, float* cuts)
{
    int count = 0;
    cuts[count++] = stepStart;
    cuts[count++] = stepEnd;
    const auto cutInside = [&](float cut) {
        if (cut > stepStart && cut < stepEnd)
            cuts[count++] = cut;
    };
    for (int i = 0; i < stepLayers.count; ++i)
    {
        cutInside(stepLayers.portions[i].start);
        cutInside(stepLayers.portions[i].end);
    }
    for (int i = 0; i < lit.chordCount; ++i)
    {
        cutInside(lit.chords[i].start);
        cutInside(lit.chords[i].end);
    }
    std::sort(cuts, cuts + count);
    return count;
}

float QuadratureFraction(int sample)
{
    return kFirstQuadratureFraction + static_cast<float>(sample) * kQuadratureFractionSpacing;
}

void AccumulatePointLightPiece(const StepLayers& stepLayers, const RayPointLights& lit, float from, float to,
                               float* radiance)
{
    const float length = to - from;
    const float middle = from + 0.5f * length;
    const float weightedDensity =
        kQuadratureWeight * length * PortionDensity(stepLayers, middle) * lit.points->gain;
    if (weightedDensity <= 0.0f)
        return;
    for (int i = 0; i < lit.chordCount; ++i)
    {
        if (!ChordCovers(lit.chords[i], middle))
            continue;
        const uint32_t light = lit.chords[i].light;
        float scattering = 0.0f;
        for (int sample = 0; sample < kQuadratureSamples; ++sample)
            scattering += PointLightScattering(lit, light, from + length * QuadratureFraction(sample));
        const float* colour = lit.points->lights[light].uploadedColor;
        for (int c = 0; c < 3; ++c)
            radiance[c] += colour[c] * weightedDensity * scattering;
    }
}

void AccumulatePointLights(const StepLayers& stepLayers, const RayPointLights& lit, float stepStart, float stepEnd,
                           float* radiance)
{
    if (stepLayers.count == 0 || !ChordsMeetStep(lit, stepStart, stepEnd))
        return;
    float cuts[kMaxPieceCuts];
    const int cutCount = PieceCuts(stepLayers, lit, stepStart, stepEnd, cuts);
    for (int piece = 0; piece + 1 < cutCount; ++piece)
        if (cuts[piece + 1] > cuts[piece])
            AccumulatePointLightPiece(stepLayers, lit, cuts[piece], cuts[piece + 1], radiance);
}

void IntegrateRay(const FogParams& fog, const FitPointLights& points, const FitRay& fitRay, const FrameInputs& in,
                  float stepDepth, int steps, DepthSample* samples)
{
    const RayLight ray = {Dot3(in.toLight, fitRay.world), fog.lightAboveHorizon, in.camPos[2],
                          std::clamp(fitRay.world[2], -kMaxFitRise, kMaxFitRise), fog.maxDistance, fog.haloShadow,
                          fog.haloOccluderDistance};
    const RayPointLights lit = PointLightsAlong(points, fitRay.world);
    float transmittance = 1.0f;
    float inScatter[3] = {};
    samples[0] = {1.0f, {0.0f, 0.0f, 0.0f}};
    for (int step = 0; step < steps; ++step)
    {
        const float stepStart = SampleDepth(step, stepDepth) * fitRay.distancePerViewDepth;
        const float stepEnd = SampleDepth(step + 1, stepDepth) * fitRay.distancePerViewDepth;
        float radiance[3] = {};
        float opticalDepth = 0.0f;
        StepLayers stepLayers;
        for (const FogLayer& layer : fog.layers)
            AccumulateLayer(layer, ray, stepStart, stepEnd, radiance, opticalDepth, stepLayers);
        AccumulatePointLights(stepLayers, lit, stepStart, stepEnd, radiance);
        if (opticalDepth > 0.0f)
        {
            const float opacity = StepOpacity(opticalDepth);
            for (int c = 0; c < 3; ++c)
                inScatter[c] += transmittance * radiance[c] * (opacity / opticalDepth);
            transmittance *= 1.0f - opacity;
        }
        samples[step + 1] = {transmittance, {inScatter[0], inScatter[1], inScatter[2]}};
    }
}

int BuildFitRays(const FrameInputs& in, FitRay* rays)
{
    float viewToWorld[16];
    if (!Invert4x4(in.cameraRelativeView, viewToWorld))
        return 0;
    const float* proj = in.glProjection;
    int count = 0;
    for (float row : kFitNdcRows)
        for (float column : kFitNdcColumns)
        {
            float view[3] = {(column - proj[8]) / proj[0], (row - proj[9]) / proj[5], 1.0f};
            const float distancePerViewDepth = std::sqrt(Dot3(view, view));
            Normalize3(view);
            FitRay& ray = rays[count++];
            TransformDirection(view, viewToWorld, ray.world);
            Normalize3(ray.world);
            ray.distancePerViewDepth = distancePerViewDepth;
            ray.weight = std::exp(-kCentreWeightFalloff * (column * column + row * row));
        }
    return count;
}

void IntegrateRays(const FogParams& fog, const FitPointLights& points, const FitRay* rays, int rayCount,
                   const FrameInputs& in, float stepDepth, RaySamples* samples)
{
    for (int r = 0; r < rayCount; ++r)
        IntegrateRay(fog, points, rays[r], in, stepDepth, kFitDepthSteps, samples[r]);
}

bool Clamped(double slope, double intercept, float depth, float transmittance)
{
    return slope * depth + intercept <= 0.0 && transmittance < kClampedTransmittance;
}

bool FitTransmittanceLine(const FitRay* rays, const RaySamples* samples, int rayCount, float stepDepth,
                          double& slope, double& intercept)
{
    WeightedLine all;
    for (int r = 0; r < rayCount; ++r)
        for (int step = 0; step <= kFitDepthSteps; ++step)
            all.Add(SampleDepth(step, stepDepth), samples[r][step].transmittance, rays[r].weight);
    if (!all.Solve(slope, intercept))
        return false;
    WeightedLine unclamped;
    for (int r = 0; r < rayCount; ++r)
        for (int step = 0; step <= kFitDepthSteps; ++step)
        {
            const float depth = SampleDepth(step, stepDepth);
            if (!Clamped(slope, intercept, depth, samples[r][step].transmittance))
                unclamped.Add(depth, samples[r][step].transmittance, rays[r].weight);
        }
    double refinedSlope = 0.0;
    double refinedIntercept = 0.0;
    if (unclamped.Solve(refinedSlope, refinedIntercept))
    {
        slope = refinedSlope;
        intercept = refinedIntercept;
    }
    return true;
}

float WindowEndTransmittance(const FitRay* rays, const RaySamples* samples, int rayCount)
{
    float weighted = 0.0f;
    float weights = 0.0f;
    for (int r = 0; r < rayCount; ++r)
    {
        weighted += rays[r].weight * samples[r][kFitDepthSteps].transmittance;
        weights += rays[r].weight;
    }
    return weights > 0.0f ? weighted / weights : 1.0f;
}

const FitRay& ViewAxisRay(const FitRay* rays, int rayCount)
{
    return *std::max_element(rays, rays + rayCount,
                             [](const FitRay& a, const FitRay& b) { return a.weight < b.weight; });
}

TransmittanceProfile ProfileToTheFarClip(const FogParams& fog, const FitRay& ray, const FrameInputs& in)
{
    TransmittanceProfile profile = {};
    profile.stepDepth = std::max(kStockFogFitDepth, fog.farClip) / kProfileSteps;
    DepthSample samples[kProfileSteps + 1];
    IntegrateRay(fog, kNoPointLights, ray, in, profile.stepDepth, kProfileSteps, samples);
    for (int step = 0; step <= kProfileSteps; ++step)
        profile.transmittance[step] = samples[step].transmittance;
    return profile;
}

float DepthWhereTransmittanceFalls(const TransmittanceProfile& profile, float level)
{
    for (int step = 1; step <= kProfileSteps; ++step)
    {
        const float before = profile.transmittance[step - 1];
        const float after = profile.transmittance[step];
        if (after > level)
            continue;
        const float along = before > after ? (before - level) / (before - after) : 0.0f;
        return SampleDepth(step - 1, profile.stepDepth) + along * profile.stepDepth;
    }
    return SampleDepth(kProfileSteps, profile.stepDepth);
}

float ExtendedWindowDepth(const TransmittanceProfile& profile, float nearTransmittance)
{
    const float reach = SmoothStep(kThinNearFogTransmittance, kFogFreeTransmittance, nearTransmittance);
    const float extended =
        std::max(DepthWhereTransmittanceFalls(profile, kExtendedFitTransmittance), kStockFogFitDepth);
    return kStockFogFitDepth + reach * (extended - kStockFogFitDepth);
}

float RollOffAbove(float colour, float knee)
{
    const float span = std::max(1.0f - knee, kMinHighlightSpan);
    if (colour <= knee)
        return colour;
    return knee + span * (1.0f - std::exp(-(colour - knee) / span));
}

float RollOffHighlight(float colour)
{
    return RollOffAbove(colour, kHighlightKnee);
}

float BeforeClientGlow(float onScreen, float glow)
{
    return 2.0f * onScreen / (1.0f + std::sqrt(1.0f + 4.0f * glow * onScreen));
}

uint32_t PackedChannel(float value, int shift)
{
    return static_cast<uint32_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * kChannelLevels)) << shift;
}

uint32_t PackedFogColour(const double* scattered, double opacity, bool linear, const StockFogFitLight& light)
{
    float colour[3] = {};
    for (int c = 0; c < 3; ++c)
    {
        const float unpremultiplied =
            opacity > 0.0 ? static_cast<float>(light.exposure * scattered[c] / opacity) : 0.0f;
        colour[c] = RollOffHighlight(std::max(unpremultiplied, 0.0f));
        if (linear)
            colour[c] = BeforeClientGlow(std::pow(colour[c], 1.0f / kDisplayGamma), light.glowToCompensate);
    }
    return kLightingFogColourAlpha | PackedChannel(colour[0], 16) | PackedChannel(colour[1], 8) |
           PackedChannel(colour[2], 0);
}

struct GammaBlend
{
    float opacity;
    uint32_t colour;
};

float LinearBlendOnScreen(float scene, float transmittance, float exposedScatter)
{
    const float linear = scene * transmittance + exposedScatter;
    return std::pow(RollOffAbove(linear, std::max(kHighlightKnee, scene)), 1.0f / kDisplayGamma);
}

GammaBlend GammaBlendOfLinearFog(const DepthSample& atObject, const StockFogFitLight& light)
{
    float overBlack[3];
    float overWhite[3];
    float opacity = 0.0f;
    for (int c = 0; c < 3; ++c)
    {
        const float exposed = std::max(light.exposure * atObject.inScatter[c], 0.0f);
        overBlack[c] = LinearBlendOnScreen(0.0f, atObject.transmittance, exposed);
        overWhite[c] = LinearBlendOnScreen(1.0f, atObject.transmittance, exposed);
        opacity += (1.0f - overWhite[c] + overBlack[c]) / 3.0f;
    }
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    float colour[3];
    for (int c = 0; c < 3; ++c)
        colour[c] = BeforeClientGlow(std::min(overBlack[c] / std::max(opacity, kMinFogOpacity), 1.0f),
                                     light.glowToCompensate);
    return {opacity, kLightingFogColourAlpha | PackedChannel(colour[0], 16) | PackedChannel(colour[1], 8) |
                         PackedChannel(colour[2], 0)};
}

uint32_t FittedFogColour(const FitRay* rays, const RaySamples* samples, int rayCount, bool linear,
                         const StockFogFitLight& light)
{
    double scattered[3] = {};
    double opacity = 0.0;
    for (int r = 0; r < rayCount; ++r)
        for (int step = 1; step <= kFitDepthSteps; ++step)
        {
            const DepthSample& sample = samples[r][step];
            const float sampleOpacity = 1.0f - sample.transmittance;
            if (sampleOpacity <= kMinFogOpacity)
                continue;
            for (int c = 0; c < 3; ++c)
                scattered[c] += rays[r].weight * sample.inScatter[c];
            opacity += rays[r].weight * sampleOpacity;
        }
    return PackedFogColour(scattered, opacity, linear, light);
}

float Distance3(const float* a, const float* b)
{
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(Dot3(d, d));
}
}

StockFogFit FitStockFog(const FogParams& drawn, const FrameInputs& in, const StockFogFitLight& light)
{
    const FogParams fog = WithMeanNoise(drawn);
    FitRay rays[kFitRays];
    const int rayCount = BuildFitRays(in, rays);
    if (rayCount == 0)
        return {};
    const FitPointLights points = UploadedPointLights(fog, in, light);
    RaySamples samples[kFitRays];
    float stepDepth = kStockFogFitDepth / kFitDepthSteps;
    IntegrateRays(fog, points, rays, rayCount, in, stepDepth, samples);
    const float nearTransmittance = WindowEndTransmittance(rays, samples, rayCount);
    if (nearTransmittance > kThinNearFogTransmittance)
    {
        const TransmittanceProfile profile = ProfileToTheFarClip(fog, ViewAxisRay(rays, rayCount), in);
        if (profile.transmittance[kProfileSteps] > kFogFreeTransmittance)
            return {};
        stepDepth = ExtendedWindowDepth(profile, nearTransmittance) / kFitDepthSteps;
        IntegrateRays(fog, points, rays, rayCount, in, stepDepth, samples);
    }
    double slope = 0.0;
    double intercept = 0.0;
    if (!FitTransmittanceLine(rays, samples, rayCount, stepDepth, slope, intercept) || slope > kMinFogSlope)
        return {};
    StockFogFit fit;
    fit.fogs = true;
    fit.start = static_cast<float>((1.0 - intercept) / slope);
    fit.end = static_cast<float>(-intercept / slope);
    fit.colour = FittedFogColour(rays, samples, rayCount, fog.linear, light);
    fit.scene = {true, fog, in, light};
    return fit;
}

bool PlacementMatchesCamera(const float* world, float cameraDistanceSquared, const float* camPos)
{
    const float distance = Distance3(world, camPos);
    const float squared = distance * distance;
    return std::isfinite(squared) && std::isfinite(cameraDistanceSquared) &&
           std::fabs(squared - cameraDistanceSquared) <=
               std::max(kObjectPlacementMinTolerance, kObjectPlacementTolerance * squared);
}

static uint32_t MixedColour(uint32_t from, uint32_t to, float share)
{
    uint32_t mixed = kLightingFogColourAlpha;
    for (int shift : {16, 8, 0})
    {
        const float a = static_cast<float>((from >> shift) & 0xFFu);
        const float b = static_cast<float>((to >> shift) & 0xFFu);
        mixed |= static_cast<uint32_t>(std::lround(a + (b - a) * share)) << shift;
    }
    return mixed;
}

static float ShareOfItsOwnFog(float viewDepth, float radius)
{
    return radius > 0.0f ? SmoothStep(radius, kOwnFogDepthPerRadius * radius, viewDepth) : 1.0f;
}

static void LeanTowardTheScreenLine(const StockFogFit& screen, float ownShare, ObjectFog& fog)
{
    if (ownShare >= 1.0f)
        return;
    const float screenSlope = 1.0f / std::max(screen.end - screen.start, kMinFogRange);
    const float ownSlope = fog.fogs ? 1.0f / std::max(fog.end - fog.start, kMinFogRange) : 0.0f;
    const float ownIntercept = fog.fogs ? fog.end * ownSlope : 1.0f;
    const float slope = screenSlope + (ownSlope - screenSlope) * ownShare;
    const float intercept = screen.end * screenSlope + (ownIntercept - screen.end * screenSlope) * ownShare;
    if (!(slope > 0.0f))
        return;
    fog.colour = fog.fogs ? MixedColour(screen.colour, fog.colour, ownShare) : screen.colour;
    fog.start = (intercept - 1.0f) / slope;
    fog.end = intercept / slope;
    fog.fogs = true;
}

bool FitObjectFog(const StockFogFit& fit, const ObjectBounds& bounds, ObjectFog& out)
{
    out = {};
    const ObjectFogScene& scene = fit.scene;
    if (!fit.fogs || !scene.valid)
        return false;
    float relative[3];
    for (int axis = 0; axis < 3; ++axis)
        relative[axis] = bounds.centre[axis] - scene.in.camPos[axis];
    float view[3];
    TransformDirection(relative, scene.in.cameraRelativeView, view);
    const float distance = std::sqrt(Dot3(relative, relative));
    if (!(view[2] >= kObjectFogMinViewDepth) || !std::isfinite(distance))
        return false;
    FitRay ray = {};
    for (int axis = 0; axis < 3; ++axis)
        ray.world[axis] = relative[axis] / distance;
    ray.distancePerViewDepth = distance / view[2];
    ray.weight = 1.0f;
    LocalPointLight kept[kMaxLocalPointLights];
    const FitPointLights points =
        WithoutHostedLights(UploadedPointLights(scene.fog, scene.in, scene.light), bounds.origin, kept);
    DepthSample samples[kFitDepthSteps + 1];
    IntegrateRay(scene.fog, points, ray, scene.in, view[2] / kFitDepthSteps, kFitDepthSteps, samples);
    const DepthSample& atObject = samples[kFitDepthSteps];
    out.viewDepth = view[2];
    out.transmittance = atObject.transmittance;
    const float ownShare = ShareOfItsOwnFog(view[2], bounds.radius);
    const float opacity = 1.0f - atObject.transmittance;
    if (opacity <= kMinFogOpacity)
    {
        LeanTowardTheScreenLine(fit, ownShare, out);
        return true;
    }
    const double scattered[3] = {atObject.inScatter[0], atObject.inScatter[1], atObject.inScatter[2]};
    for (int c = 0; c < 3; ++c)
        out.scatterPerOpacity[c] = atObject.inScatter[c] / opacity;
    const GammaBlend blend = scene.fog.linear
                                 ? GammaBlendOfLinearFog(atObject, scene.light)
                                 : GammaBlend{opacity, PackedFogColour(scattered, opacity, false, scene.light)};
    out.fogs = blend.opacity > kMinFogOpacity;
    out.start = 0.0f;
    out.end = view[2] / std::max(blend.opacity, kMinFogOpacity);
    out.colour = blend.colour;
    out.displayOpacity = blend.opacity;
    LeanTowardTheScreenLine(fit, ownShare, out);
    return true;
}

void ApplyObjectFog(const ObjectFog& fog, M2BatchFogArgs& args)
{
    args.exponent = kLinearStockFogExponent;
    if (!fog.fogs)
    {
        args.start = kUnfoggedObjectStart;
        args.end = kUnfoggedObjectStart * 2.0f;
        return;
    }
    args.start = fog.start;
    args.end = fog.end;
    if (args.colour && UsesLightingFogColour(*args.colour))
        args.colour = &fog.colour;
}

bool UsesLightingFogColour(uint32_t colour)
{
    return (colour & kFogColourAlphaMask) == kLightingFogColourAlpha;
}

bool UnfoggedBatchFogColour(uint16_t blendMode, uint32_t& colour)
{
    constexpr uint32_t kBlendModeFogColours[kM2BlendModes] = {
        kLightingFogColourAlpha, kLightingFogColourAlpha, kLightingFogColourAlpha, kAdditiveFogColour,
        kAdditiveFogColour,      kModulateFogColour,      kModulate2xFogColour,    kAdditiveFogColour,
    };
    if (blendMode >= kM2BlendModes)
        return false;
    colour = kBlendModeFogColours[blendMode];
    return true;
}

void ApplyStockFogFit(const StockFogFit& fit, M2BatchFogArgs& args)
{
    if (!fit.fogs)
        return;
    args.start = fit.start;
    args.end = fit.end;
    args.exponent = kLinearStockFogExponent;
    if (args.colour && UsesLightingFogColour(*args.colour))
        args.colour = &fit.colour;
}
