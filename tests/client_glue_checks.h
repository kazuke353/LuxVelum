#pragma once

namespace client_glue_checks
{
constexpr unsigned char kGlueCodeFiller = 0xCC;
constexpr size_t kGlueCodeTail = 0x10;

struct GlueStateCode
{
    uintptr_t base = kLoadingScreenShownGetter;
    std::vector<unsigned char> bytes;

    GlueStateCode() : bytes(kDestroyGameClearsInitialised + kGlueCodeTail - kLoadingScreenShownGetter, kGlueCodeFiller)
    {
        Write(kInitializeGameTestsInitialised, {0x38, 0x1D, 0x92, 0x07, 0xBD, 0x00});
        Write(kInitializeGameSetsInitialised, {0xC6, 0x05, 0x92, 0x07, 0xBD, 0x00, 0x01});
        Write(kDestroyGameClearsInitialised, {0x88, 0x1D, 0x92, 0x07, 0xBD, 0x00});
        Write(kLoadingScreenShownGetter, {0x33, 0xC0, 0x39, 0x05, 0xD4, 0xFE, 0xB2, 0x00, 0x0F, 0x95, 0xC0, 0xC3});
        Write(kLoadingScreenLayerRegistered, {0x68, 0xD4, 0xFE, 0xB2, 0x00});
        Write(kLoadingScreenLayerCleared, {0x89, 0x3D, 0xD4, 0xFE, 0xB2, 0x00});
    }
    ClientCodeView View() const { return {base, bytes.data(), bytes.size()}; }
    void Write(uintptr_t address, std::initializer_list<unsigned char> code)
    {
        std::copy(code.begin(), code.end(), bytes.begin() + (address - base));
    }
};

void CheckLoginAndLoadingScreensFollowTheClientState()
{
    const GlueStateCode stock;
    GlueStateCode otherByte;
    otherByte.Write(kInitializeGameSetsInitialised + 2, {0x93});
    GlueStateCode otherClear;
    otherClear.Write(kDestroyGameClearsInitialised, {0x89});
    GlueStateCode otherLayer;
    otherLayer.Write(kLoadingScreenLayerRegistered + 1, {0xD8});
    GlueStateCode otherGetter;
    otherGetter.Write(kLoadingScreenShownGetter + 9, {0x94});
    Check(engine::GlueScreensReadable(stock.View()) && !engine::GlueScreensReadable(otherByte.View()) &&
              !engine::GlueScreensReadable(otherClear.View()) && !engine::GlueScreensReadable(otherLayer.View()) &&
              !engine::GlueScreensReadable(otherGetter.View()),
          "the login, character and loading screens are told by the game initialised byte 0xBD0792 (set at 0x528027, "
          "cleared at 0x528C4B) and the loading screen's draw layer 0xB2FED4 (registered at 0x40AA5C, tested at "
          "0x407E90, cleared at 0x409566); other code at any of them turns the screen pass off");
}
}
