#pragma once

#include <algorithm>

#include "config.h"
#include "water_types.h"

inline float WaterFoamStrength(const Config& cfg, WaterClass waterClass)
{
    return std::max(waterClass == WaterClass::Ocean ? cfg.waterFoam : cfg.waterRiverFoam, 0.0f);
}
