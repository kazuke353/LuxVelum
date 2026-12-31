#pragma once

inline float WaterGlintStrength(float waterSpecular, float waterMoonGlint, bool lightIsMoon)
{
    return lightIsMoon ? waterSpecular * waterMoonGlint : waterSpecular;
}

constexpr float kSunDiscAlpha = 0.02f;

inline float WaterGlintDiscAlpha(float waterGlintWidth)
{
    return kSunDiscAlpha * waterGlintWidth;
}

constexpr float kLuminanceWeights[3] = {0.2126f, 0.7152f, 0.0722f};
constexpr float kMinGlintLuminance = 1.0e-6f;

inline float LinearLuminance(const float* rgb)
{
    return kLuminanceWeights[0] * rgb[0] + kLuminanceWeights[1] * rgb[1] + kLuminanceWeights[2] * rgb[2];
}

inline void WaterGlintColour(const float* direct, const float* disc, bool lightIsMoon, float moonLightScale,
                             float* glint)
{
    const float discLuminance = LinearLuminance(disc);
    const float scale = lightIsMoon ? moonLightScale : 1.0f;
    const float toDirect =
        discLuminance > kMinGlintLuminance ? scale * LinearLuminance(direct) / discLuminance : 0.0f;
    for (int c = 0; c < 3; ++c)
        glint[c] = disc[c] * toDirect;
}
