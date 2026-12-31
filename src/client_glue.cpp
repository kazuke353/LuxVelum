#include "client_glue.h"

#include <windows.h>

namespace
{
const ClientCodeGuard kInitializeGameTests = {
    "game initialisation test", kInitializeGameTestsInitialised, 6, {0x38, 0x1D, 0x92, 0x07, 0xBD, 0x00}};
const ClientCodeGuard kInitializeGameSets = {
    "game initialisation set", kInitializeGameSetsInitialised, 7, {0xC6, 0x05, 0x92, 0x07, 0xBD, 0x00, 0x01}};
const ClientCodeGuard kDestroyGameClears = {
    "game destruction clear", kDestroyGameClearsInitialised, 6, {0x88, 0x1D, 0x92, 0x07, 0xBD, 0x00}};
const ClientCodeGuard kLoadingScreenShownTest = {
    "loading screen shown test",
    kLoadingScreenShownGetter,
    12,
    {0x33, 0xC0, 0x39, 0x05, 0xD4, 0xFE, 0xB2, 0x00, 0x0F, 0x95, 0xC0, 0xC3}};
const ClientCodeGuard kLoadingScreenRegistration = {
    "loading screen layer registration", kLoadingScreenLayerRegistered, 5, {0x68, 0xD4, 0xFE, 0xB2, 0x00}};
const ClientCodeGuard kLoadingScreenRemoval = {
    "loading screen layer removal", kLoadingScreenLayerCleared, 6, {0x89, 0x3D, 0xD4, 0xFE, 0xB2, 0x00}};

bool GameInitialised()
{
    return *reinterpret_cast<const volatile uint8_t*>(kGameInitialised) != 0;
}

bool LoadingScreenShown()
{
    return *reinterpret_cast<const volatile uint32_t*>(kLoadingScreenLayer) != 0;
}
}

namespace engine
{
bool GlueScreensReadable(const ClientCodeView& code)
{
    return ClientGuardMatches(code, kInitializeGameTests) && ClientGuardMatches(code, kInitializeGameSets) &&
           ClientGuardMatches(code, kDestroyGameClears) && ClientGuardMatches(code, kLoadingScreenShownTest) &&
           ClientGuardMatches(code, kLoadingScreenRegistration) && ClientGuardMatches(code, kLoadingScreenRemoval);
}

bool OnLoginOrLoadingScreens()
{
    __try
    {
        return !GameInitialised() || LoadingScreenShown();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}
}
