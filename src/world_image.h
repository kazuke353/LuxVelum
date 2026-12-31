#pragma once

constexpr float kNeutralWorldBrightness = 0.5f;
constexpr float kNeutralWorldContrast = 0.5f;
constexpr float kNeutralWorldGamma = 1.0f;
constexpr float kMinWorldGamma = 0.3f;
constexpr float kMaxWorldGamma = 2.8f;
constexpr float kWorldBrightnessReach = 0.5f;
constexpr float kWorldContrastOctaves = 2.0f;
constexpr float kWorldContrastPivot = 0.5f;

struct WorldImageAdjustment
{
    float contrast = 1.0f;
    float brightness = 0.0f;
    float inverseGamma = 1.0f;
};

WorldImageAdjustment WorldImageFromSettings(float brightness, float contrast, float gamma);
bool IsNeutral(const WorldImageAdjustment& adjustment);
float ContrastedWorldChannel(float value, float contrast);
float AdjustedWorldChannel(float value, const WorldImageAdjustment& adjustment);
