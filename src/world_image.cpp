#include "world_image.h"

#include <algorithm>
#include <cmath>

WorldImageAdjustment WorldImageFromSettings(float brightness, float contrast, float gamma)
{
    WorldImageAdjustment adjustment;
    adjustment.contrast = std::exp2((contrast - kNeutralWorldContrast) * kWorldContrastOctaves);
    adjustment.brightness = (brightness - kNeutralWorldBrightness) * kWorldBrightnessReach;
    adjustment.inverseGamma = 1.0f / std::clamp(gamma, kMinWorldGamma, kMaxWorldGamma);
    return adjustment;
}

bool IsNeutral(const WorldImageAdjustment& adjustment)
{
    return adjustment.contrast == 1.0f && adjustment.brightness == 0.0f && adjustment.inverseGamma == 1.0f;
}

float ContrastedWorldChannel(float value, float contrast)
{
    const float shade = std::clamp(value, 0.0f, 1.0f);
    if (shade < kWorldContrastPivot)
        return kWorldContrastPivot * std::pow(shade / kWorldContrastPivot, contrast);
    return 1.0f - (1.0f - kWorldContrastPivot) * std::pow((1.0f - shade) / (1.0f - kWorldContrastPivot), contrast);
}

float AdjustedWorldChannel(float value, const WorldImageAdjustment& adjustment)
{
    const float contrasted = ContrastedWorldChannel(value, adjustment.contrast);
    const float brightened = std::clamp(contrasted + adjustment.brightness, 0.0f, 1.0f);
    return std::pow(brightened, adjustment.inverseGamma);
}
