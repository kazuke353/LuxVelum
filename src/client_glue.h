#pragma once

#include "client_code.h"

#include <cstdint>

constexpr uintptr_t kGameInitialised = 0x00BD0792;
constexpr uintptr_t kInitializeGameTestsInitialised = 0x00528019;
constexpr uintptr_t kInitializeGameSetsInitialised = 0x00528027;
constexpr uintptr_t kDestroyGameClearsInitialised = 0x00528C4B;
constexpr uintptr_t kLoadingScreenLayer = 0x00B2FED4;
constexpr uintptr_t kLoadingScreenShownGetter = 0x00407E90;
constexpr uintptr_t kLoadingScreenLayerRegistered = 0x0040AA5C;
constexpr uintptr_t kLoadingScreenLayerCleared = 0x00409566;

namespace engine
{
bool GlueScreensReadable(const ClientCodeView& code);
bool OnLoginOrLoadingScreens();
}
