#pragma once

#include <cstddef>

namespace forever_look_checks
{
constexpr uintptr_t kGlowEffectVtableValue = 0x00A941C8;
constexpr uintptr_t kGlowFirstPassVtableValue = 0x00A94274;
constexpr uintptr_t kGlowGauss4PassVtableValue = 0x00A9425C;
constexpr uintptr_t kGlowCompositePassVtableValue = 0x00A94294;
constexpr uintptr_t kDeathEffectVtableValue = 0x00A418D8;
constexpr uintptr_t kWrongVtableValue = 0x00A94000;
constexpr uint32_t kPassListCapacity = 4;
constexpr uint32_t kGlowPasses = 3;
constexpr uint32_t kTooFewPasses = 2;
constexpr uintptr_t kGlowPassVtableValues[kGlowPasses] = {kGlowFirstPassVtableValue, kGlowGauss4PassVtableValue,
                                                          kGlowCompositePassVtableValue};
constexpr int kCompositePass = 2;
constexpr int kClearViewList = 0;
constexpr int kUnderwaterList = 1;
constexpr uint8_t kClientUnderwaterBlur = 0x54;
constexpr uint8_t kDrunkBlur = 0x90;
constexpr int kPassLists = 2;
constexpr int kColourAlpha = 3;
constexpr uint8_t kBlurByte = 40;
constexpr uint8_t kOtherPassAlpha = 200;
constexpr uint8_t kClientGlowByte = 102;
constexpr uint8_t kWrappedClientGlowByte = 24;
constexpr uint8_t kUntouchedGlowByte = 90;
constexpr float kGlowByteScale = 255.0f;
constexpr float kFullCoverage = 1.0f;
constexpr float kThreeQuarterCoverage = 0.75f;
constexpr float kHalfCoverage = 0.5f;
constexpr int kMaxGuardRanges = 64;
constexpr size_t kCallDisplacementOffset = 1;
constexpr size_t kCallDisplacementSize = 4;
constexpr uintptr_t kCallRel32Bytes = 5;
constexpr int kCodes = 256;
constexpr int kLastCode = kCodes - 1;
constexpr int kBlueCodeStride = 37;
constexpr UINT kStripeSampleRow = 300;
constexpr float kUnormConversionTolerance = 0.6f;
constexpr float kMaxDitheredMeanError = 0.2f;
constexpr UINT kStripeBlockRows = 32;
constexpr UINT kStandInBlock = 32;
constexpr float kDeliveredGlowTolerance = 1e-6f;
constexpr float kClampedDayNightGlow = 1.0f;
constexpr float kPrimedGlowCompensation = 0.5f;
constexpr float kHalfStrength = 0.5f;
constexpr float kSyntheticCurveGamma = 0.8f;
constexpr D3DVIEWPORT9 kGradedSubRect = {100, 50, 800, 400, 0.0f, 0.94f};
constexpr const char* kNoGradedLightReason = "no Classic light around the camera carries a grading curve";
constexpr const char* kGradingFaultLine =
    "exception 0xE0564647 in colour grading; it is off for this session, the fog continues";

struct FakeGlowPass
{
    uintptr_t vtable;
    unsigned char state[0x2C];
    uint8_t colour[4];
};

struct FakePassList
{
    uint32_t capacity;
    uint32_t count;
    uintptr_t data;
};

struct FakeGlowEffect
{
    uintptr_t vtable;
    uintptr_t enableCVar;
    FakePassList clearView;
    uint32_t unknown14;
    uint32_t unknown18;
    FakePassList underwater;
    uint32_t unknown28;
    uint32_t underwaterFlag;
};

struct StandInBand
{
    UINT top;
    UINT bottom;
    int code;

    UINT SampleRow() const { return (top + bottom) / 2; }
};

constexpr StandInBand kStandInGlow = {620, 680, 128};
constexpr StandInBand kStandInWorldName = {540, 600, 96};

static_assert(offsetof(FakeGlowPass, colour) == 0x30, "the composite pass colour is at +0x30");
static_assert(offsetof(FakePassList, count) == 4 && offsetof(FakePassList, data) == 8, "pass list layout");
static_assert(offsetof(FakeGlowEffect, clearView) == 0x08 && offsetof(FakeGlowEffect, underwater) == 0x1C,
              "the glow effect's pass lists are at +0x08 and +0x1C");

class FakeGlowGraph
{
public:
    explicit FakeGlowGraph(uint8_t clientByte)
    {
        for (int list = 0; list < kPassLists; ++list)
            for (uint32_t pass = 0; pass < kGlowPasses; ++pass)
            {
                FakeGlowPass& p = m_passes[list][pass];
                const bool composite = pass == kCompositePass;
                p.vtable = kGlowPassVtableValues[pass];
                p.colour[0] = p.colour[1] = p.colour[2] = kBlurByte;
                p.colour[kColourAlpha] = composite ? clientByte : kOtherPassAlpha;
                m_passPointers[list][pass] = reinterpret_cast<uintptr_t>(&p);
            }
        m_glow.vtable = kGlowEffectVtableValue;
        m_glow.clearView = {kPassListCapacity, kGlowPasses, reinterpret_cast<uintptr_t>(m_passPointers[0])};
        m_glow.underwater = {kPassListCapacity, kGlowPasses, reinterpret_cast<uintptr_t>(m_passPointers[1])};
        m_death.vtable = kDeathEffectVtableValue;
    }
    FakeGlowGraph(const FakeGlowGraph&) = delete;
    FakeGlowGraph& operator=(const FakeGlowGraph&) = delete;

    uint8_t GlowByte(int list) const { return m_passes[list][kCompositePass].colour[kColourAlpha]; }
    void SetGlowByte(int list, uint8_t value) { m_passes[list][kCompositePass].colour[kColourAlpha] = value; }
    bool BothLists(uint8_t value) const
    {
        return GlowByte(kClearViewList) == value && GlowByte(kUnderwaterList) == value;
    }

    bool OtherColoursUntouched() const
    {
        for (int list = 0; list < kPassLists; ++list)
            for (uint32_t pass = 0; pass < kGlowPasses; ++pass)
            {
                const uint8_t* colour = m_passes[list][pass].colour;
                if (colour[0] != kBlurByte || colour[1] != kBlurByte || colour[2] != kBlurByte)
                    return false;
                if (pass != kCompositePass && colour[kColourAlpha] != kOtherPassAlpha)
                    return false;
            }
        return true;
    }

    engine::ScreenEffects GlowCurrent() const
    {
        engine::ScreenEffects effects;
        effects.current = reinterpret_cast<uintptr_t>(&m_glow);
        effects.glow = effects.current;
        effects.death = reinterpret_cast<uintptr_t>(&m_death);
        return effects;
    }

    engine::ScreenEffects DeathCurrent() const
    {
        engine::ScreenEffects effects = GlowCurrent();
        effects.current = effects.death;
        return effects;
    }

    FakeGlowEffect& Glow() { return m_glow; }
    FakeGlowPass& Composite(int list) { return m_passes[list][kCompositePass]; }
    void DropComposite(int list) { m_passPointers[list][kCompositePass] = 0; }

private:
    FakeGlowPass m_passes[kPassLists][kGlowPasses] = {};
    uintptr_t m_passPointers[kPassLists][kGlowPasses] = {};
    FakeGlowEffect m_glow = {};
    FakeGlowEffect m_death = {};
};

void IdentityCurve(float* curve)
{
    for (int i = 0; i < kGradingCurveEntries; ++i)
        curve[i] = static_cast<float>(i) / (kGradingCurveEntries - 1);
}

void SyntheticCurve(float* curve)
{
    for (int i = 0; i < kGradingCurveEntries; ++i)
        curve[i] = std::pow(static_cast<float>(i) / (kGradingCurveEntries - 1), kSyntheticCurveGamma);
}

ForeverLook LookAt(float coverage, const float* curve)
{
    ForeverLook look;
    look.valid = true;
    look.coverage = coverage;
    look.hasGradingCurve = true;
    std::memcpy(look.gradingCurve, curve, sizeof(look.gradingCurve));
    return look;
}

ForeverLookFrame GlowFrame(const FakeGlowGraph& graph, float coverage)
{
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    ForeverLookFrame frame;
    frame.effects = graph.GlowCurrent();
    frame.look = LookAt(coverage, identity);
    return frame;
}

void UseNoForeverLook()
{
    const ForeverLookFrame none = {};
    vf_test_use_forever_look_frame(&none);
}

struct GlowRun
{
    uint8_t duringFrame[kPassLists] = {};
    uint8_t afterFrame[kPassLists] = {};
    bool delivered = false;
    float deliveredAmount = -1.0f;

    bool WroteBoth(uint8_t value) const
    {
        return duringFrame[kClearViewList] == value && duringFrame[kUnderwaterList] == value;
    }
    bool RestoredBoth(uint8_t value) const
    {
        return afterFrame[kClearViewList] == value && afterFrame[kUnderwaterList] == value;
    }
};

GlowRun RunGlowFrame(FakeGlowGraph& graph, const ForeverLookFrame& frame)
{
    const Config defaults = {};
    vf_test_set_config(&defaults);
    vf_test_use_forever_look_frame(&frame);
    vf_test_forever_look_world_done();
    GlowRun run;
    for (int list = 0; list < kPassLists; ++list)
        run.duringFrame[list] = graph.GlowByte(list);
    run.delivered = vf_test_delivered_glow(&run.deliveredAmount) != 0;
    vf_test_hook_frame_end();
    for (int list = 0; list < kPassLists; ++list)
        run.afterFrame[list] = graph.GlowByte(list);
    return run;
}

void PrintGlowRun(const char* what, const GlowRun& run)
{
    std::printf("     %s: glow bytes %u/%u during the frame, %u/%u after it; delivered %s %.4f\n", what,
                run.duringFrame[0], run.duringFrame[1], run.afterFrame[0], run.afterFrame[1],
                run.delivered ? "yes" : "no", run.deliveredAmount);
}

struct BrokenGraph
{
    const char* what;
    void (*breakGraph)(FakeGlowGraph& graph, ForeverLookFrame& frame);
};

const BrokenGraph kBrokenGraphs[] = {
    {"the death effect is current",
     [](FakeGlowGraph& graph, ForeverLookFrame& frame) { frame.effects = graph.DeathCurrent(); }},
    {"no screen effect is current", [](FakeGlowGraph&, ForeverLookFrame& frame) { frame.effects.current = 0; }},
    {"the glow effect's vtable differs",
     [](FakeGlowGraph& graph, ForeverLookFrame&) { graph.Glow().vtable = kWrongVtableValue; }},
    {"the underwater composite's vtable differs",
     [](FakeGlowGraph& graph, ForeverLookFrame&) { graph.Composite(kUnderwaterList).vtable = kWrongVtableValue; }},
    {"the clear-view list holds two passes",
     [](FakeGlowGraph& graph, ForeverLookFrame&) { graph.Glow().clearView.count = kTooFewPasses; }},
    {"the underwater list has no pass array",
     [](FakeGlowGraph& graph, ForeverLookFrame&) { graph.Glow().underwater.data = 0; }},
    {"the underwater list holds a null composite",
     [](FakeGlowGraph& graph, ForeverLookFrame&) { graph.DropComposite(kUnderwaterList); }},
};

void CheckNoGlowReadWithoutTheGlowComposite()
{
    bool untouched = true;
    for (const BrokenGraph& broken : kBrokenGraphs)
    {
        FakeGlowGraph graph(kClientGlowByte);
        ForeverLookFrame frame = GlowFrame(graph, kFullCoverage);
        broken.breakGraph(graph, frame);
        const GlowRun run = RunGlowFrame(graph, frame);
        const bool left = run.WroteBoth(kClientGlowByte) && run.RestoredBoth(kClientGlowByte) && !run.delivered;
        if (!left)
            PrintGlowRun(broken.what, run);
        untouched = untouched && left;
    }
    Check(untouched,
          "no glow byte is reported while the death effect or no effect is current, or when the glow effect's "
          "vtable, a composite pass vtable, a pass count, a pass array or a composite entry does not match the "
          "client's, and the glow bytes stay the client's");
}

void CheckCompensationTakesTheDeliveredByte()
{
    FakeGlowGraph graph(kWrappedClientGlowByte);
    const GlowRun run = RunGlowFrame(graph, GlowFrame(graph, kFullCoverage));
    PrintGlowRun("a client glow of 1.1 (byte 24)", run);
    Check(run.WroteBoth(kWrappedClientGlowByte) && run.RestoredBoth(kWrappedClientGlowByte) && run.delivered &&
              std::fabs(run.deliveredAmount - kWrappedClientGlowByte / kGlowByteScale) < kDeliveredGlowTolerance,
          "the glow byte is left alone and GlowCompensation takes the delivered byte / 255 (24 "
          "when a client glow of 1.1 wraps), not the clamped DayNight glow 1.0");
}

bool Delivered()
{
    float amount = -1.0f;
    return vf_test_delivered_glow(&amount) != 0;
}

bool BlurIs(FakeGlowGraph& graph, uint8_t value)
{
    for (int list = 0; list < kPassLists; ++list)
        for (int channel = 0; channel < kColourAlpha; ++channel)
            if (graph.Composite(list).colour[channel] != value)
                return false;
    return true;
}

bool BlurAfterAWorld(uint8_t delivered, bool inLiquid, const Config& cfg, uint8_t expected)
{
    FakeGlowGraph graph(kUntouchedGlowByte);
    for (int list = 0; list < kPassLists; ++list)
        std::memset(graph.Composite(list).colour, delivered, kColourAlpha);
    vf_test_set_config(&cfg);
    ForeverLookFrame frame = GlowFrame(graph, kFullCoverage);
    frame.cameraInLiquid = inLiquid;
    vf_test_use_forever_look_frame(&frame);
    vf_test_forever_look_world_done();
    vf_test_hook_frame_end();
    return BlurIs(graph, expected) && graph.BothLists(kUntouchedGlowByte);
}

void CheckTheClientsUnderwaterBlurIsDropped()
{
    const Config modern = {};
    Config keepsBlur;
    keepsBlur.underwaterBlur = true;
    Config clientWater;
    clientWater.underwaterMedium = false;
    Check(BlurAfterAWorld(kClientUnderwaterBlur, true, modern, 0) &&
              BlurAfterAWorld(kClientUnderwaterBlur, false, modern, kClientUnderwaterBlur) &&
              BlurAfterAWorld(kClientUnderwaterBlur, true, keepsBlur, kClientUnderwaterBlur) &&
              BlurAfterAWorld(kClientUnderwaterBlur, true, clientWater, kClientUnderwaterBlur) &&
              BlurAfterAWorld(kDrunkBlur, true, modern, kDrunkBlur),
          "under water the client's own blur is dropped and its glow kept, but not above water, with UnderwaterBlur=1, "
          "with UnderwaterMedium=0 or where a stronger blur such as a drunk character's replaced it");
    const Config defaults = {};
    vf_test_set_config(&defaults);
    UseNoForeverLook();
}

void CheckFrameEndWithoutWorldDone()
{
    FakeGlowGraph graph(kUntouchedGlowByte);
    const Config defaults = {};
    vf_test_set_config(&defaults);
    const ForeverLookFrame frame = GlowFrame(graph, kFullCoverage);
    vf_test_use_forever_look_frame(&frame);
    vf_test_hook_frame_end();
    const bool deliveredWithoutWorldDone = Delivered();
    vf_test_forever_look_world_done();
    const bool deliveredAtWorldDone = Delivered();
    vf_test_hook_frame_end();
    const bool deliveredAfterFrameEnd = Delivered();
    std::printf("     delivered glow: frame end alone %s, at world done %s, after its frame end %s; glow bytes %u/%u\n",
                deliveredWithoutWorldDone ? "yes" : "no", deliveredAtWorldDone ? "yes" : "no",
                deliveredAfterFrameEnd ? "yes" : "no", graph.GlowByte(kClearViewList),
                graph.GlowByte(kUnderwaterList));
    Check(!deliveredWithoutWorldDone && deliveredAtWorldDone && !deliveredAfterFrameEnd &&
              graph.BothLists(kUntouchedGlowByte),
          "the glow byte is reported from the world done to the frame end only, and no glow byte is ever written");
}

struct PatchedRange
{
    uintptr_t address;
    size_t size;
};

bool Overlaps(const engine::CodeRange& guard, const PatchedRange& patched)
{
    return guard.address < patched.address + patched.size && patched.address < guard.address + guard.size;
}

void CheckGuardsCompareOnlyUnpatchedBytes()
{
    engine::CodeRange guards[kMaxGuardRanges] = {};
    const int count = vf_test_forever_look_guards(guards, kMaxGuardRanges);
    const uintptr_t callSites[] = {engine::kWorldRenderSite,    engine::kOpaqueM2PassSite,  engine::kLiquidSurfaceSite,
                                   engine::kWorldTextDrawSite,  engine::kScreenEffectsSite, engine::kWaterPassSite,
                                   engine::kFarClipCVarSetSite, engine::kFarClipMapLoadSite, engine::kM2BatchFogSite,
                                   engine::kGlarePassSite,      engine::kM2UnfoggedBatchSite};
    const uintptr_t pointerSlots[] = {engine::kGetProcAddressSlot, engine::kWaterMaterialRenderSlot,
                                      engine::kWaterNoSpecMaterialRenderSlot};
    std::vector<PatchedRange> patched;
    for (uintptr_t site : callSites)
        patched.push_back({site + kCallDisplacementOffset, kCallDisplacementSize});
    for (uintptr_t slot : pointerSlots)
        patched.push_back({slot, sizeof(uintptr_t)});
    bool disjoint = count > 0 && count <= kMaxGuardRanges;
    bool tailGuarded = false;
    for (int i = 0; i < count && i < kMaxGuardRanges; ++i)
    {
        for (const PatchedRange& p : patched)
            if (Overlaps(guards[i], p))
            {
                std::printf("     guard 0x%08X+%u overlaps the patched bytes at 0x%08X\n",
                            static_cast<unsigned>(guards[i].address), static_cast<unsigned>(guards[i].size),
                            static_cast<unsigned>(p.address));
                disjoint = false;
            }
        tailGuarded = tailGuarded || guards[i].address == engine::kScreenEffectsSite + kCallRel32Bytes;
    }
    std::printf("     %d Forever look guard ranges\n", count);
    Check(disjoint && tailGuarded,
          "the glow-read and grading guards compare only bytes that no hook patches, starting right after the "
          "patched FFX end call, so they still match once the engine hooks are installed");
}

bool ListsOnce(const std::vector<std::string>& lines, const char* line)
{
    return std::count(lines.begin(), lines.end(), std::string(line)) == 1;
}

bool ListsKeyOnce(const std::vector<std::string>& lines, const std::string& key)
{
    const std::string prefix = key + "=";
    return std::count_if(lines.begin(), lines.end(), [&](const std::string& line) {
               return line.compare(0, prefix.size(), prefix) == 0;
           }) == 1;
}

void CheckLookSettings(const std::wstring& outDir, const std::wstring& shippedIni)
{
    ConfigStore shipped;
    shipped.Load(NarrowPath(shippedIni));
    const std::string text = ReadText(shippedIni);
    const std::vector<std::string> lines = water_settings_checks::IniLines(text);
    Check(shipped.Get().colorGrading == 1.0f && Config().colorGrading == 0.0f &&
              ListsOnce(lines, "ColorGrading=1") && text.find("ForeverGlow") == std::string::npos &&
              text.find("; Strength of the modern client's colour curve") != std::string::npos,
          "the shipped INI grades at ColorGrading=1 and documents it, the built-in default keeps grading off, and "
          "the retired ForeverGlow is gone");

    const std::wstring lookIni = FullPath(outDir + L"\\look.ini");
    CopyFileW(shippedIni.c_str(), lookIni.c_str(), FALSE);
    WritePrivateProfileStringW(L"Luxvelum", L"ForeverGlow", L"1", lookIni.c_str());
    WritePrivateProfileStringW(L"Luxvelum", L"ColorGrading", L"2.5", lookIni.c_str());
    ConfigStore store;
    store.Load(NarrowPath(lookIni));
    Check(store.Get().colorGrading == 1.0f, "ColorGrading is clamped to 0..1 when read");

    const Config builtIn;
    Check(IsNeutral(WorldImageFromSettings(builtIn.worldBrightness, builtIn.worldContrast, builtIn.worldGamma)) &&
              ListsKeyOnce(lines, "WorldBrightness") && ListsKeyOnce(lines, "WorldContrast") &&
              ListsKeyOnce(lines, "WorldGamma") && text.find("; Gamma of the 3D view") != std::string::npos,
          "the built-in world image settings leave the image unchanged, and the shipped INI lists and documents them");
    Check(builtIn.screenImageFollowsWorld &&
              IsNeutral(WorldImageFromSettings(builtIn.screenBrightness, builtIn.screenContrast,
                                               builtIn.screenGamma)) &&
              ListsKeyOnce(lines, "ScreenImageFollowsWorld") && ListsKeyOnce(lines, "ScreenBrightness") &&
              ListsKeyOnce(lines, "ScreenContrast") && ListsKeyOnce(lines, "ScreenGamma"),
          "the login and loading screens follow the world by default, their own settings start neutral, and the "
          "shipped INI lists them");
    WritePrivateProfileStringW(L"Luxvelum", L"ScreenGamma", L"0.1", lookIni.c_str());
    WritePrivateProfileStringW(L"Luxvelum", L"WorldBrightness", L"-1", lookIni.c_str());
    WritePrivateProfileStringW(L"Luxvelum", L"WorldContrast", L"3", lookIni.c_str());
    WritePrivateProfileStringW(L"Luxvelum", L"WorldGamma", L"9", lookIni.c_str());
    ConfigStore clamped;
    clamped.Load(NarrowPath(lookIni));
    Check(clamped.Get().worldBrightness == 0.0f && clamped.Get().worldContrast == 1.0f &&
              clamped.Get().worldGamma == kMaxWorldGamma && clamped.Get().screenGamma == kMinWorldGamma,
          "WorldBrightness and WorldContrast are clamped to 0..1, WorldGamma and ScreenGamma to 0.3..2.8 when read");

    Config edited = store.Get();
    edited.colorGrading = 0.35f;
    const std::string changes = SettingChanges(store.Get(), edited);
    store.Apply(edited);
    const bool saved = store.Save();
    ConfigStore reloaded;
    reloaded.Load(NarrowPath(lookIni));
    const std::vector<std::string> savedLines = water_settings_checks::IniLines(ReadText(lookIni));
    std::printf("     the window's change logs \"%s\"\n", changes.c_str());
    Check(saved && changes == "ColorGrading 1 -> 0.35" && reloaded.Get().colorGrading == 0.35f &&
              ListsOnce(savedLines, "ColorGrading=0.35") && SameFogSettings(shipped.Get(), reloaded.Get()),
          "a ColorGrading change is logged, saved and reloaded, leaves the fog history alone, and a player's old "
          "ForeverGlow line changes nothing");
}

void CheckWorldContrastKeepsShadows()
{
    const float contrast = WorldImageFromSettings(kNeutralWorldBrightness, 0.6f, kNeutralWorldGamma).contrast;
    const float nightShade = ContrastedWorldChannel(0.05f, contrast);
    const float pivotSlope =
        (ContrastedWorldChannel(0.501f, contrast) - ContrastedWorldChannel(0.499f, contrast)) / 0.002f;
    std::printf("     WorldContrast=0.6: shade 0.05 -> %.4f, slope at mid grey %.3f (factor %.3f)\n", nightShade,
                pivotSlope, contrast);
    Check(ContrastedWorldChannel(0.0f, contrast) == 0.0f && ContrastedWorldChannel(1.0f, contrast) == 1.0f &&
              nightShade > 0.02f && nightShade < 0.05f && std::fabs(pivotSlope - contrast) < 0.01f,
          "a higher WorldContrast keeps black and white where they are and dark night shades above black, with the "
          "same slope at mid grey");
}

void CheckGlowByteRead()
{
    CheckNoGlowReadWithoutTheGlowComposite();
    CheckCompensationTakesTheDeliveredByte();
    CheckFrameEndWithoutWorldDone();
    CheckTheClientsUnderwaterBlurIsDropped();
    CheckGuardsCompareOnlyUnpatchedBytes();
    UseNoForeverLook();
    Config defaults = {};
    vf_test_set_config(&defaults);
}

int StripeCode(int code, int channel)
{
    if (channel == 0)
        return code;
    if (channel == 1)
        return kLastCode - code;
    return (code * kBlueCodeStride) & kLastCode;
}

D3DCOLOR StripeColour(int code)
{
    return D3DCOLOR_XRGB(StripeCode(code, 0), StripeCode(code, 1), StripeCode(code, 2));
}

UINT StripeWidth(const D3DVIEWPORT9& area)
{
    return area.Width / kCodes;
}

void ClearRect(IDirect3DDevice9* dev, LONG x0, LONG y0, LONG x1, LONG y1, D3DCOLOR colour)
{
    const D3DRECT rect = {x0, y0, x1, y1};
    dev->Clear(1, &rect, D3DCLEAR_TARGET, colour, 1.0f, 0);
}

void FillStripes(IDirect3DDevice9* dev, const D3DVIEWPORT9& area)
{
    const UINT width = StripeWidth(area);
    for (int code = 0; code < kCodes; ++code)
    {
        const LONG x = static_cast<LONG>(area.X + code * width);
        ClearRect(dev, x, static_cast<LONG>(area.Y), x + static_cast<LONG>(width),
                  static_cast<LONG>(area.Y + area.Height), StripeColour(code));
    }
}

void PrepareClearableTarget(IDirect3DDevice9* dev)
{
    IDirect3DSurface9* target = nullptr;
    D3DSURFACE_DESC desc = {};
    dev->GetRenderTarget(0, &target);
    target->GetDesc(&desc);
    target->Release();
    const D3DVIEWPORT9 full = {0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
    dev->SetViewport(&full);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
}

float ReferenceGraded(int code, const float* curve, float strength,
                      const WorldImageAdjustment& image = WorldImageAdjustment())
{
    const float x = code / kGlowByteScale;
    const float position = x * (kGradingCurveEntries - 1);
    const int lower = static_cast<int>(std::floor(position));
    const int upper = std::min(lower + 1, kGradingCurveEntries - 1);
    const float graded = curve[lower] + (curve[upper] - curve[lower]) * (position - lower);
    const float blended = x + (graded - x) * strength;
    return kGlowByteScale * (IsNeutral(image) ? blended : AdjustedWorldChannel(blended, image));
}

int ChannelOf(const unsigned char* bgra, int channel)
{
    return bgra[2 - channel];
}

struct CurveMatch
{
    int compared = 0;
    int nearest = 0;
    float largestError = 0.0f;
    double signedErrorSum = 0.0;
    float largestBlockMeanError = 0.0f;

    void Add(int got, float expected)
    {
        ++compared;
        nearest += got == static_cast<int>(std::lround(expected)) ? 1 : 0;
        const float error = static_cast<float>(got) - expected;
        largestError = std::max(largestError, std::fabs(error));
        signedErrorSum += error;
    }
    void AddBlock(const Image& image, UINT left, UINT top, UINT width, UINT rows, int channel, float expected)
    {
        double sum = 0.0;
        for (UINT y = top; y < top + rows; ++y)
            for (UINT x = left; x < left + width; ++x)
            {
                const int got = ChannelOf(image.At(x, y), channel);
                Add(got, expected);
                sum += got;
            }
        const float mean = static_cast<float>(sum / (width * rows));
        largestBlockMeanError = std::max(largestBlockMeanError, std::fabs(mean - expected));
    }
    float MeanError() const { return compared > 0 ? static_cast<float>(signedErrorSum / compared) : 0.0f; }
    bool WithinDitheredConversion() const
    {
        return compared > 0 && largestError <= kUnormConversionTolerance + display_dither::kDitherHalfSpan &&
               largestBlockMeanError <= kMaxDitheredMeanError && std::fabs(MeanError()) <= kMaxDitheredMeanError;
    }
};

bool StripeBlockWithin(const D3DVIEWPORT9& area, int code, UINT row, const D3DVIEWPORT9& rect)
{
    const UINT width = StripeWidth(area);
    const UINT left = area.X + code * width;
    const UINT top = row - kStripeBlockRows / 2;
    return left >= rect.X && left + width <= rect.X + rect.Width && top >= rect.Y &&
           top + kStripeBlockRows <= rect.Y + rect.Height;
}

void AddStripeBlocks(CurveMatch& match, const Image& image, const D3DVIEWPORT9& area, UINT row, const float* curve,
                     float strength, const D3DVIEWPORT9& within,
                     const WorldImageAdjustment& adjustment = WorldImageAdjustment())
{
    const UINT width = StripeWidth(area);
    for (int code = 0; code < kCodes; ++code)
        if (StripeBlockWithin(area, code, row, within))
            for (int channel = 0; channel < 3; ++channel)
                match.AddBlock(image, area.X + code * width, row - kStripeBlockRows / 2, width, kStripeBlockRows,
                               channel, ReferenceGraded(StripeCode(code, channel), curve, strength, adjustment));
}

CurveMatch CompareStripes(const Image& image, const D3DVIEWPORT9& area, UINT row, const float* curve, float strength,
                          const WorldImageAdjustment& adjustment = WorldImageAdjustment())
{
    CurveMatch match;
    AddStripeBlocks(match, image, area, row, curve, strength, area, adjustment);
    return match;
}

CurveMatch CompareStandIn(const Image& image, const D3DVIEWPORT9& area, const StandInBand& band, const float* curve,
                          float strength)
{
    CurveMatch match;
    for (int channel = 0; channel < 3; ++channel)
        match.AddBlock(image, area.X + (area.Width - kStandInBlock) / 2, band.SampleRow() - kStandInBlock / 2,
                       kStandInBlock, kStandInBlock, channel, ReferenceGraded(band.code, curve, strength));
    return match;
}

void FillStandIn(IDirect3DDevice9* dev, const D3DVIEWPORT9& area, const StandInBand& band)
{
    ClearRect(dev, static_cast<LONG>(area.X), static_cast<LONG>(band.top), static_cast<LONG>(area.X + area.Width),
              static_cast<LONG>(band.bottom), D3DCOLOR_XRGB(band.code, band.code, band.code));
}

void PrintCurveMatch(const char* what, const CurveMatch& m)
{
    std::printf("     %s: %d of %d channel codes round to the nearest, largest error %.3f LSB (the dither's %.3f and "
                "D3D's %.1f allowed), largest block mean error %.3f LSB, mean error %+.3f LSB (%.2f allowed)\n",
                what, m.nearest, m.compared, m.largestError, display_dither::kDitherHalfSpan,
                kUnormConversionTolerance, m.largestBlockMeanError, m.MeanError(), kMaxDitheredMeanError);
}

struct GradedFrame
{
    Image image;
    bool statesKept = false;
    GradingStats before;
    GradingStats after;
    ForeverLookStatus status;

    unsigned Draws() const { return after.grades - before.grades; }
};

struct GradedFrameRequest
{
    D3DVIEWPORT9 filled;
    D3DVIEWPORT9 world;
    ForeverLookFrame frame;
    float colorGrading = 1.0f;
    float worldBrightness = kNeutralWorldBrightness;
    float worldContrast = kNeutralWorldContrast;
    float worldGamma = kNeutralWorldGamma;
    bool worldDone = true;
    bool throughTheWorldDoneHook = false;
    bool standInWorldName = false;
    bool standInGlow = false;
    bool underwaterMedium = false;
};

ForeverLookFrame GradingFrame(float coverage, const float* curve)
{
    ForeverLookFrame frame;
    frame.look = LookAt(coverage, curve);
    return frame;
}

GradedFrameRequest Request(const D3DVIEWPORT9& world, float colorGrading, const float* curve)
{
    GradedFrameRequest request;
    request.filled = world;
    request.world = world;
    request.frame = GradingFrame(kFullCoverage, curve);
    request.colorGrading = colorGrading;
    return request;
}

struct HookedCamera
{
    Vec3 eye;
    Vec3 at;
    float view[16];
    float projection[16];
};

HookedCamera CameraOver(const D3DVIEWPORT9& world)
{
    HookedCamera camera = {Add({0, 0, 9}, kGameLikeWorldOffset), Add({100, 2, 4}, kGameLikeWorldOffset)};
    CameraRelativeLookAt(camera.eye, camera.at, camera.view);
    EngineProjection(static_cast<float>(world.Width) / world.Height, camera.projection);
    return camera;
}

FrameInputs HookedInputs(const HookedCamera& camera, const D3DVIEWPORT9& world)
{
    return MakeInputs(camera.view, camera.projection, camera.eye, camera.at, world);
}

void CaptureWorldViewport(IDirect3DDevice9* dev, const D3DVIEWPORT9& world)
{
    const FrameInputs inputs = HookedInputs(CameraOver(world), world);
    vf_test_use_world_hook_client(&inputs, 1);
    D3DVIEWPORT9 current = {};
    dev->GetViewport(&current);
    dev->SetViewport(&world);
    vf_test_hook_opaque_done();
    dev->SetViewport(&current);
}

void RunWorldDone(bool throughTheHook)
{
    if (throughTheHook)
        vf_test_hook_world_done();
    else
        vf_test_forever_look_world_done();
}

GradedFrame RenderGradedFrame(Harness& h, const GradedFrameRequest& request)
{
    Config cfg = {};
    cfg.colorGrading = request.colorGrading;
    cfg.worldBrightness = request.worldBrightness;
    cfg.worldContrast = request.worldContrast;
    cfg.worldGamma = request.worldGamma;
    cfg.underwaterMedium = request.underwaterMedium;
    vf_test_set_config(&cfg);
    vf_test_use_forever_look_frame(&request.frame);
    GradedFrame result;
    h.BeginFrame();
    PrepareClearableTarget(h.dev);
    FillStripes(h.dev, request.filled);
    CaptureWorldViewport(h.dev, request.world);
    vf_test_grading_stats(&result.before);
    if (request.standInWorldName)
        FillStandIn(h.dev, request.filled, kStandInWorldName);
    if (request.worldDone)
        RunWorldDone(request.throughTheWorldDoneHook);
    if (request.standInGlow)
        FillStandIn(h.dev, request.filled, kStandInGlow);
    h.SetEngineState(request.filled);
    Sentinel s0;
    ReadSentinel(h.dev, s0);
    vf_test_hook_frame_end();
    Sentinel s1;
    ReadSentinel(h.dev, s1);
    result.statesKept = SameSentinel(s0, s1);
    if (!result.statesKept)
        ReportSentinelDifferences(s0, s1);
    ReleaseSentinel(s0);
    ReleaseSentinel(s1);
    result.image = Capture(h.dev);
    h.dev->EndScene();
    vf_test_grading_stats(&result.after);
    vf_test_forever_look_status(&result.status);
    return result;
}

bool StripesUngraded(const Image& image, const D3DVIEWPORT9& area, UINT row)
{
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    return CompareStripes(image, area, row, identity, 0.0f).WithinDitheredConversion();
}

void CheckIdentityAndShippedCurves(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    const GradedFrame identityFrame = RenderGradedFrame(h, Request(world, 1.0f, identity));
    const CurveMatch identityMatch = CompareStripes(identityFrame.image, world, kStripeSampleRow, identity, 1.0f);
    PrintCurveMatch("identity curve", identityMatch);
    Check(identityFrame.Draws() == 1 && identityMatch.nearest == identityMatch.compared,
          "grading with the identity curve returns every 8-bit code of R, G and B unchanged");

    GradedFrameRequest shippedRequest = Request(world, 1.0f, shipped);
    shippedRequest.standInWorldName = true;
    shippedRequest.standInGlow = true;
    const GradedFrame full = RenderGradedFrame(h, shippedRequest);
    const CurveMatch fullMatch = CompareStripes(full.image, world, kStripeSampleRow, shipped, 1.0f);
    PrintCurveMatch("Stormwind noon curve (8286666) at strength 1", fullMatch);
    Check(full.Draws() == 1 && fullMatch.WithinDitheredConversion(),
          "the Stormwind noon curve is applied per channel with the LUT's linear interpolation: its dithered codes "
          "average to the curve over each stripe, and no pixel is off by more than the dither and D3D's float to "
          "8-bit conversion tolerance");
    const CurveMatch standIn = CompareStandIn(full.image, world, kStandInGlow, shipped, 1.0f);
    Check(standIn.WithinDitheredConversion(),
          "grading reads the frame at the frame end: what the glow drew after the world is done is graded");
    const CurveMatch worldName = CompareStandIn(full.image, world, kStandInWorldName, shipped, 1.0f);
    PrintCurveMatch("names drawn in the world view before the world is done", worldName);
    Check(worldName.WithinDitheredConversion() &&
              !CompareStandIn(full.image, world, kStandInWorldName, identity, 0.0f).WithinDitheredConversion(),
          "names the world render draws before the world is done (world text 0x4F9218) are graded with the 3D view");
    Check(full.statesKept,
          "grading restores render, sampler, texture, shader, pixel constants c0 to c2, stream, viewport, scissor, "
          "target and depth state");

    shippedRequest.colorGrading = kHalfStrength;
    const GradedFrame half = RenderGradedFrame(h, shippedRequest);
    const CurveMatch halfMatch = CompareStripes(half.image, world, kStripeSampleRow, shipped, kHalfStrength);
    PrintCurveMatch("Stormwind noon curve at strength 0.5", halfMatch);
    GradedFrameRequest fadedRequest = Request(world, 1.0f, shipped);
    fadedRequest.frame.look.coverage = kThreeQuarterCoverage;
    const GradedFrame faded = RenderGradedFrame(h, fadedRequest);
    const CurveMatch fadedMatch = CompareStripes(faded.image, world, kStripeSampleRow, shipped, kHalfStrength);
    Check(halfMatch.WithinDitheredConversion() && fadedMatch.WithinDitheredConversion(),
          "ColorGrading=0.5 blends halfway to the curve, as ColorGrading=1 does at 0.75 Classic coverage");
}

void CheckUngradedFrames(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    const GradedFrame off = RenderGradedFrame(h, Request(world, 0.0f, shipped));
    Check(off.Draws() == 0 && StripesUngraded(off.image, world, kStripeSampleRow) && !off.after.holdsSceneCopy,
          "ColorGrading=0 with neutral world image settings leaves the frame bit-exact, draws nothing and releases "
          "the grading copy");

    GradedFrameRequest noWorld = Request(world, 1.0f, shipped);
    noWorld.worldDone = false;
    const GradedFrame withoutWorld = RenderGradedFrame(h, noWorld);
    Check(withoutWorld.Draws() == 0 && StripesUngraded(withoutWorld.image, world, kStripeSampleRow),
          "a frame end without a world done this frame grades nothing");

    int deathEffect = 0;
    GradedFrameRequest ghost = Request(world, 1.0f, shipped);
    ghost.frame.effects.death = reinterpret_cast<uintptr_t>(&deathEffect);
    ghost.frame.effects.current = ghost.frame.effects.death;
    const GradedFrame ghostFrame = RenderGradedFrame(h, ghost);
    GradedFrameRequest diving = Request(world, 1.0f, shipped);
    diving.frame.cameraInLiquid = true;
    const GradedFrame divingFrame = RenderGradedFrame(h, diving);
    std::printf("     grading states: ghost \"%s\", under water \"%s\"\n", ghostFrame.status.grading,
                divingFrame.status.grading);
    Check(ghostFrame.Draws() == 0 && StripesUngraded(ghostFrame.image, world, kStripeSampleRow) &&
              std::strcmp(ghostFrame.status.grading, "ghost effect") == 0,
          "the ghost (death) effect's desaturated view is not graded");
    Check(divingFrame.Draws() == 0 && StripesUngraded(divingFrame.image, world, kStripeSampleRow) &&
              std::strcmp(divingFrame.status.grading, "camera under water") == 0,
          "with UnderwaterMedium=0 the view from under water is not graded");
    diving.underwaterMedium = true;
    const GradedFrame waterFrame = RenderGradedFrame(h, diving);
    Check(waterFrame.Draws() == 1, "with UnderwaterMedium=1 the view from under water takes the water's own curve");

    GradedFrameRequest edge = Request(world, 1.0f, shipped);
    edge.frame.look.coverage = kHalfCoverage;
    const GradedFrame edgeFrame = RenderGradedFrame(h, edge);
    Check(edgeFrame.Draws() == 0 && StripesUngraded(edgeFrame.image, world, kStripeSampleRow),
          "at half Classic coverage the grading has faded out and draws nothing");

    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    GradedFrameRequest ungradedLights = Request(world, 1.0f, identity);
    ungradedLights.frame.look.hasGradingCurve = false;
    const GradedFrame ungradedFrame = RenderGradedFrame(h, ungradedLights);
    std::printf("     full coverage by lights without a grading key: \"%s\"\n", ungradedFrame.status.grading);
    Check(ungradedFrame.Draws() == 0 && StripesUngraded(ungradedFrame.image, world, kStripeSampleRow) &&
              std::strcmp(ungradedFrame.status.grading, kNoGradedLightReason) == 0,
          "under full coverage by Classic lights without a grading key the identity curve is not drawn");
}

void CheckCopyOfAFailedGradeReleasedWhenOff(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    const GradedFrame released = RenderGradedFrame(h, Request(world, 0.0f, shipped));
    vf_test_fail_grading_scene_copies(1);
    const GradedFrame failed = RenderGradedFrame(h, Request(world, 1.0f, shipped));
    vf_test_fail_grading_scene_copies(0);
    const GradedFrame off = RenderGradedFrame(h, Request(world, 0.0f, shipped));
    std::printf("     a grade whose copy failed: %u draws, state \"%s\", copy held %d, after ColorGrading=0 %d\n",
                failed.Draws(), failed.status.grading, failed.after.holdsSceneCopy ? 1 : 0,
                off.after.holdsSceneCopy ? 1 : 0);
    Check(!released.after.holdsSceneCopy && failed.Draws() == 0 && failed.after.holdsSceneCopy &&
              !off.after.holdsSceneCopy,
          "ColorGrading=0 releases the grading copy also when every grade since it was made failed to copy the "
          "frame");
}

bool OutsideRect(UINT x, UINT y, const D3DVIEWPORT9& rect)
{
    return x < rect.X || y < rect.Y || x >= rect.X + rect.Width || y >= rect.Y + rect.Height;
}

void CheckGradedSubRect(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    GradedFrameRequest request = Request(world, 1.0f, shipped);
    request.world = kGradedSubRect;
    const GradedFrame graded = RenderGradedFrame(h, request);
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    const UINT width = StripeWidth(world);
    CurveMatch inside;
    bool outsideKept = true;
    for (UINT y = world.Y; y < world.Y + world.Height; y += 7)
        for (int code = 0; code < kCodes; ++code)
        {
            const UINT x = world.X + code * width + width / 2;
            const unsigned char* pixel = graded.image.At(x, y);
            const bool outside = OutsideRect(x, y, kGradedSubRect);
            for (int channel = 0; channel < 3; ++channel)
            {
                const int input = StripeCode(code, channel);
                if (outside)
                    outsideKept = outsideKept && ChannelOf(pixel, channel) == input;
                else
                    inside.Add(ChannelOf(pixel, channel), ReferenceGraded(input, shipped, 1.0f));
            }
        }
    AddStripeBlocks(inside, graded.image, world, kStripeSampleRow, shipped, 1.0f, kGradedSubRect);
    PrintCurveMatch("inside a 800x400 world viewport at 100,50", inside);
    Check(graded.Draws() == 1 && outsideKept && inside.WithinDitheredConversion(),
          "grading covers the saved world viewport only; pixels outside it stay bit-exact");
}

struct WorldImageCase
{
    const char* what;
    float brightness;
    float contrast;
    float gamma;
};

const WorldImageCase kWorldImageCases[] = {
    {"WorldBrightness=0.8", 0.8f, kNeutralWorldContrast, kNeutralWorldGamma},
    {"WorldBrightness=0.2", 0.2f, kNeutralWorldContrast, kNeutralWorldGamma},
    {"WorldContrast=1", kNeutralWorldBrightness, 1.0f, kNeutralWorldGamma},
    {"WorldContrast=0", kNeutralWorldBrightness, 0.0f, kNeutralWorldGamma},
    {"WorldGamma=1.6", kNeutralWorldBrightness, kNeutralWorldContrast, 1.6f},
    {"WorldGamma=0.6", kNeutralWorldBrightness, kNeutralWorldContrast, 0.6f},
};

GradedFrameRequest WorldImageRequest(const D3DVIEWPORT9& world, float colorGrading, const float* curve,
                                     const WorldImageCase& adjustment)
{
    GradedFrameRequest request = Request(world, colorGrading, curve);
    request.worldBrightness = adjustment.brightness;
    request.worldContrast = adjustment.contrast;
    request.worldGamma = adjustment.gamma;
    return request;
}

float MeanStripeCode(const Image& image, const D3DVIEWPORT9& area, UINT row)
{
    const UINT width = StripeWidth(area);
    double sum = 0.0;
    int count = 0;
    for (int code = 0; code < kCodes; ++code)
        for (int channel = 0; channel < 3; ++channel)
        {
            sum += ChannelOf(image.At(area.X + code * width + width / 2, row), channel);
            ++count;
        }
    return static_cast<float>(sum / count);
}

void CheckWorldImageAdjustments(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    for (const WorldImageCase& adjustment : kWorldImageCases)
    {
        const WorldImageAdjustment image =
            WorldImageFromSettings(adjustment.brightness, adjustment.contrast, adjustment.gamma);
        const GradedFrame alone = RenderGradedFrame(h, WorldImageRequest(world, 0.0f, identity, adjustment));
        const CurveMatch aloneMatch = CompareStripes(alone.image, world, kStripeSampleRow, identity, 0.0f, image);
        const GradedFrame graded = RenderGradedFrame(h, WorldImageRequest(world, 1.0f, shipped, adjustment));
        const CurveMatch gradedMatch = CompareStripes(graded.image, world, kStripeSampleRow, shipped, 1.0f, image);
        PrintCurveMatch(adjustment.what, aloneMatch);
        PrintCurveMatch(adjustment.what, gradedMatch);
        Check(alone.Draws() == 1 && aloneMatch.WithinDitheredConversion() && graded.Draws() == 1 &&
                  gradedMatch.WithinDitheredConversion(),
              "the world image setting is applied to every channel code, with ColorGrading=0 and after the "
              "Stormwind noon curve");
    }

    const GradedFrame plain = RenderGradedFrame(h, Request(world, 0.0f, identity));
    const GradedFrame brighter = RenderGradedFrame(h, WorldImageRequest(world, 0.0f, identity, kWorldImageCases[0]));
    const GradedFrame darker = RenderGradedFrame(h, WorldImageRequest(world, 0.0f, identity, kWorldImageCases[1]));
    const GradedFrame lifted = RenderGradedFrame(h, WorldImageRequest(world, 0.0f, identity, kWorldImageCases[4]));
    const float plainMean = MeanStripeCode(plain.image, world, kStripeSampleRow);
    std::printf("     mean stripe code: %.1f as it is, %.1f brighter, %.1f darker, %.1f at gamma 1.6\n", plainMean,
                MeanStripeCode(brighter.image, world, kStripeSampleRow),
                MeanStripeCode(darker.image, world, kStripeSampleRow),
                MeanStripeCode(lifted.image, world, kStripeSampleRow));
    Check(MeanStripeCode(brighter.image, world, kStripeSampleRow) > plainMean &&
              MeanStripeCode(darker.image, world, kStripeSampleRow) < plainMean &&
              MeanStripeCode(lifted.image, world, kStripeSampleRow) > plainMean,
          "higher brightness and gamma lighten the world, lower brightness darkens it");

    GradedFrameRequest subRect = WorldImageRequest(world, 0.0f, identity, kWorldImageCases[0]);
    subRect.world = kGradedSubRect;
    const GradedFrame inSubRect = RenderGradedFrame(h, subRect);
    const UINT width = StripeWidth(world);
    bool outsideKept = true;
    for (UINT y = world.Y; y < world.Y + world.Height; y += 7)
        for (int code = 0; code < kCodes; ++code)
        {
            const UINT x = world.X + code * width + width / 2;
            if (OutsideRect(x, y, kGradedSubRect))
                for (int channel = 0; channel < 3; ++channel)
                    outsideKept = outsideKept &&
                                  ChannelOf(inSubRect.image.At(x, y), channel) == StripeCode(code, channel);
        }
    Check(inSubRect.Draws() == 1 && outsideKept,
          "the world image settings change the world viewport only; the interface outside it stays bit-exact");

    const WorldImageAdjustment brighterImage =
        WorldImageFromSettings(kWorldImageCases[0].brightness, kWorldImageCases[0].contrast, kWorldImageCases[0].gamma);
    GradedFrameRequest ghost = WorldImageRequest(world, 1.0f, shipped, kWorldImageCases[0]);
    int deathEffect = 0;
    ghost.frame.effects.death = reinterpret_cast<uintptr_t>(&deathEffect);
    ghost.frame.effects.current = ghost.frame.effects.death;
    const GradedFrame ghostFrame = RenderGradedFrame(h, ghost);
    GradedFrameRequest diving = WorldImageRequest(world, 1.0f, shipped, kWorldImageCases[0]);
    diving.frame.cameraInLiquid = true;
    const GradedFrame divingFrame = RenderGradedFrame(h, diving);
    const CurveMatch ghostMatch =
        CompareStripes(ghostFrame.image, world, kStripeSampleRow, identity, 0.0f, brighterImage);
    const CurveMatch divingMatch =
        CompareStripes(divingFrame.image, world, kStripeSampleRow, identity, 0.0f, brighterImage);
    std::printf("     curve uploads around the ghost and diving frames: %u, then %u\n", ghostFrame.before.curveUploads,
                divingFrame.after.curveUploads);
    Check(ghostFrame.Draws() == 1 && ghostMatch.WithinDitheredConversion() && divingFrame.Draws() == 1 &&
              divingMatch.WithinDitheredConversion() &&
              divingFrame.after.curveUploads == ghostFrame.before.curveUploads,
          "in the ghost view and under water the world image settings still apply while the colour curve is left "
          "out and its texture is not uploaded again");
    Check(ghostFrame.statesKept && inSubRect.statesKept,
          "the world image pass restores the client's state like the colour grading");
}

struct GlueScreenFrame
{
    Image image;
    D3DVIEWPORT9 viewportAfter = {};
    GradingStats before;
    GradingStats after;

    unsigned Draws() const { return after.grades - before.grades; }
};

GlueScreenFrame PresentGlueScreen(Harness& h, const D3DVIEWPORT9& screen, bool onGlueScreens,
                                  const WorldImageCase& adjustment, const WorldImageCase* screensOwn = nullptr)
{
    Config cfg = {};
    cfg.colorGrading = 1.0f;
    cfg.worldBrightness = adjustment.brightness;
    cfg.worldContrast = adjustment.contrast;
    cfg.worldGamma = adjustment.gamma;
    if (screensOwn)
    {
        cfg.screenImageFollowsWorld = false;
        cfg.screenBrightness = screensOwn->brightness;
        cfg.screenContrast = screensOwn->contrast;
        cfg.screenGamma = screensOwn->gamma;
    }
    vf_test_set_config(&cfg);
    const ForeverLookFrame noWorld;
    vf_test_use_forever_look_frame(&noWorld);
    vf_test_use_glue_screens(onGlueScreens ? 1 : 0);
    GlueScreenFrame result;
    h.BeginFrame();
    PrepareClearableTarget(h.dev);
    FillStripes(h.dev, screen);
    h.dev->SetViewport(&kGradedSubRect);
    h.dev->EndScene();
    vf_test_grading_stats(&result.before);
    vf_test_forever_look_at_present();
    vf_test_grading_stats(&result.after);
    h.dev->GetViewport(&result.viewportAfter);
    result.image = Capture(h.dev);
    vf_test_use_glue_screens(0);
    return result;
}

bool SameViewport(const D3DVIEWPORT9& a, const D3DVIEWPORT9& b)
{
    return a.X == b.X && a.Y == b.Y && a.Width == b.Width && a.Height == b.Height && a.MinZ == b.MinZ &&
           a.MaxZ == b.MaxZ;
}

void CheckGlueScreens(Harness& h, const D3DVIEWPORT9& screen)
{
    float identity[kGradingCurveEntries];
    IdentityCurve(identity);
    const WorldImageCase& brighter = kWorldImageCases[0];
    const WorldImageAdjustment image = WorldImageFromSettings(brighter.brightness, brighter.contrast, brighter.gamma);
    const GlueScreenFrame glue = PresentGlueScreen(h, screen, true, brighter);
    const CurveMatch glueMatch = CompareStripes(glue.image, screen, kStripeSampleRow, identity, 0.0f, image);
    const UINT belowTheSubRect = kGradedSubRect.Y + kGradedSubRect.Height + 20;
    const CurveMatch outsideMatch = CompareStripes(glue.image, screen, belowTheSubRect, identity, 0.0f, image);
    PrintCurveMatch("login screen at WorldBrightness=0.8", glueMatch);
    Check(glue.Draws() == 1 && glueMatch.WithinDitheredConversion() && outsideMatch.WithinDitheredConversion(),
          "on the login, character and loading screens the world image settings change the whole back buffer at "
          "Present, interface included, whatever viewport the client left");
    Check(SameViewport(glue.viewportAfter, kGradedSubRect),
          "the login screen pass gives the client back its viewport");

    const GlueScreenFrame inGame = PresentGlueScreen(h, screen, false, brighter);
    const WorldImageCase neutralImage = {"neutral", kNeutralWorldBrightness, kNeutralWorldContrast,
                                         kNeutralWorldGamma};
    const GlueScreenFrame neutral = PresentGlueScreen(h, screen, true, neutralImage);
    Check(inGame.Draws() == 0 && StripesUngraded(inGame.image, screen, kStripeSampleRow) &&
              StripesUngraded(inGame.image, screen, belowTheSubRect),
          "in the world nothing is drawn at Present: the interface keeps its colours");
    Check(neutral.Draws() == 0 && StripesUngraded(neutral.image, screen, kStripeSampleRow),
          "with neutral world image settings the login, character and loading screens are left bit-exact");

    const WorldImageCase& darker = kWorldImageCases[1];
    const GlueScreenFrame ownScreens = PresentGlueScreen(h, screen, true, darker, &brighter);
    const CurveMatch ownMatch = CompareStripes(ownScreens.image, screen, kStripeSampleRow, identity, 0.0f, image);
    const GlueScreenFrame neutralScreens = PresentGlueScreen(h, screen, true, darker, &neutralImage);
    Check(ownScreens.Draws() == 1 && ownMatch.WithinDitheredConversion() && neutralScreens.Draws() == 0 &&
              StripesUngraded(neutralScreens.image, screen, kStripeSampleRow),
          "with ScreenImageFollowsWorld=0 the login, character and loading screens take the Screen settings, not "
          "the World ones, and are left bit-exact when those are neutral");

    const GradedFrame worldFrame = RenderGradedFrame(h, WorldImageRequest(screen, 0.0f, identity, brighter));
    GradingStats beforePresent;
    vf_test_grading_stats(&beforePresent);
    vf_test_use_glue_screens(1);
    vf_test_forever_look_at_present();
    GradingStats afterPresent;
    vf_test_grading_stats(&afterPresent);
    vf_test_use_glue_screens(0);
    Check(worldFrame.Draws() == 1 && afterPresent.grades == beforePresent.grades,
          "a frame whose world was already graded is not graded again at Present, even with a loading screen still "
          "shown over it");
}

void CheckCurveUploadedOnChange(Harness& h, const D3DVIEWPORT9& world, const float* shipped)
{
    float synthetic[kGradingCurveEntries];
    SyntheticCurve(synthetic);
    const GradedFrame first = RenderGradedFrame(h, Request(world, 1.0f, shipped));
    const GradedFrame same = RenderGradedFrame(h, Request(world, 1.0f, shipped));
    const GradedFrame changed = RenderGradedFrame(h, Request(world, 1.0f, synthetic));
    const GradedFrame back = RenderGradedFrame(h, Request(world, 1.0f, shipped));
    std::printf("     curve uploads: %u, then %u with the same curve, %u with another, %u back to the first\n",
                first.after.curveUploads, same.after.curveUploads, changed.after.curveUploads,
                back.after.curveUploads);
    Check(same.after.curveUploads == first.after.curveUploads &&
              changed.after.curveUploads == first.after.curveUploads + 1 &&
              back.after.curveUploads == first.after.curveUploads + 2,
          "the curve texture is locked only when the blended curve changes");
}

float g_shippedCurve[kGradingCurveEntries] = {};

bool ResolveShippedCurve(const FogData& data)
{
    AuthoredFog noon = {};
    const bool resolved =
        data.Resolve(kEasternKingdoms, authored_fog::kStormwindLightCentre, kNoon, kClearWeather, noon);
    std::memcpy(g_shippedCurve, noon.gradingCurve, sizeof(g_shippedCurve));
    return resolved && Near(g_shippedCurve[authored_fog::kCurveMidInput], authored_fog::kCurve8286666Mid);
}

void CheckGradingAfterAFogException(Harness& h, const D3DVIEWPORT9& world)
{
    GradedFrameRequest request = Request(world, 1.0f, g_shippedCurve);
    request.throughTheWorldDoneHook = true;
    vf_test_simulate_fog_hook_failure(1);
    const GradedFrame first = RenderGradedFrame(h, request);
    const GradedFrame second = RenderGradedFrame(h, request);
    vf_test_simulate_fog_hook_failure(0);
    const CurveMatch match = CompareStripes(second.image, world, kStripeSampleRow, g_shippedCurve, 1.0f);
    PrintCurveMatch("the second hooked frame after a fog exception", match);
    std::printf("     grading after the fog stopped: %u and %u draws, state \"%s\"\n", first.Draws(), second.Draws(),
                second.status.grading);
    Check(first.Draws() == 1 && second.Draws() == 1 && match.WithinDitheredConversion(),
          "after a fog exception the opaque hook still captures the world viewport every frame, so the grading "
          "still draws through the world-done and frame-end hooks");
}

void CheckGradingFaultRestoresTheClient(Harness& h, const D3DVIEWPORT9& world)
{
    const size_t start = water_settings_checks::DllLogSize();
    vf_test_fail_grading_pass(1);
    const GradedFrame faulted = RenderGradedFrame(h, Request(world, 1.0f, g_shippedCurve));
    vf_test_fail_grading_pass(0);
    const size_t faults = water_settings_checks::CountOf(runtime_cost::LogWrittenSince(start), kGradingFaultLine);
    const HRESULT reset = h.dev->Reset(&h.pp);
    std::printf("     exception inside the grading pass at the frame-end hook: %zu fault lines, client state %s, "
                "Reset 0x%08lX\n",
                faults, faulted.statesKept ? "kept" : "changed", static_cast<unsigned long>(reset));
    Check(faults == 1 && faulted.statesKept && faulted.Draws() == 0,
          "an exception inside the colour grading pass, caught by the frame-end hook, still gives the client back "
          "its depth surface, shaders, declaration, stream 0 and render state");
    Check(SUCCEEDED(reset),
          "after an exception inside the colour grading pass the device resets: the grading holds no reference to "
          "the client's render target, depth surface or stream 0");
}

void CheckColourGrading(Harness& h, const D3DVIEWPORT9& world, const FogData& data)
{
    Check(ResolveShippedCurve(data), "the Stormwind noon grading curve (8286666) resolves for the grading checks");
    CheckIdentityAndShippedCurves(h, world, g_shippedCurve);
    CheckUngradedFrames(h, world, g_shippedCurve);
    CheckCopyOfAFailedGradeReleasedWhenOff(h, world, g_shippedCurve);
    CheckGradedSubRect(h, world, g_shippedCurve);
    CheckCurveUploadedOnChange(h, world, g_shippedCurve);
    CheckWorldImageAdjustments(h, world, g_shippedCurve);
    CheckGlueScreens(h, world);
    CheckGradingAfterAFogException(h, world);
    CheckGradingFaultRestoresTheClient(h, world);
    Config defaults = {};
    vf_test_set_config(&defaults);
}

struct GlowHandOff
{
    const char* what;
    uint8_t clientByte;
    bool glowEffectRuns;
    uint8_t compensatedByte;
};

const GlowHandOff kGlowHandOffs[] = {
    {"a client glow of 0.4 (byte 102)", kClientGlowByte, true, kClientGlowByte},
    {"a client glow of 1.1 (byte 24)", kWrappedClientGlowByte, true, kWrappedClientGlowByte},
    {"the ffx CVar off", kWrappedClientGlowByte, false, 0},
};

void PrimeDrawnGlowCompensation(Harness& h, const HookedCamera& camera, const D3DVIEWPORT9& world)
{
    FrameInputs primed = HookedInputs(camera, world);
    primed.clientGlowAmount = kPrimedGlowCompensation;
    const char* skip = "";
    h.BeginFrame();
    h.DrawScene(camera.eye, camera.view, camera.projection, world);
    vf_test_render(&primed, &skip);
    h.dev->EndScene();
}

float FogGlowThroughTheHooks(Harness& h, const Config& fog, const D3DVIEWPORT9& world, const GlowHandOff& handOff)
{
    const HookedCamera camera = CameraOver(world);
    vf_test_set_config(&fog);
    PrimeDrawnGlowCompensation(h, camera, world);
    FakeGlowGraph graph(handOff.clientByte);
    const ForeverLookFrame frame = GlowFrame(graph, kFullCoverage);
    vf_test_use_forever_look_frame(&frame);
    FrameInputs inputs = HookedInputs(camera, world);
    inputs.clientGlowAmount = handOff.glowEffectRuns ? kClampedDayNightGlow : 0.0f;
    vf_test_use_world_hook_client(&inputs, handOff.glowEffectRuns ? 1 : 0);
    h.BeginFrame();
    h.DrawScene(camera.eye, camera.view, camera.projection, world);
    vf_test_hook_opaque_done();
    h.SetEngineState(world);
    vf_test_hook_world_done();
    const float drawn = vf_test_drawn_glow_compensation();
    vf_test_hook_frame_end();
    h.dev->EndScene();
    return drawn;
}

void CheckFogCompensatesTheDeliveredGlow(Harness& h, const Config& fog, const D3DVIEWPORT9& world)
{
    bool compensated = true;
    for (const GlowHandOff& handOff : kGlowHandOffs)
    {
        const float drawn = FogGlowThroughTheHooks(h, fog, world, handOff);
        const float expected = handOff.compensatedByte / kGlowByteScale;
        std::printf("     %s: the fog composite's glow (c98.w) %.4f, expected %.4f\n", handOff.what, drawn, expected);
        compensated = compensated && std::fabs(drawn - expected) < kDeliveredGlowTolerance;
    }
    UseNoForeverLook();
    vf_test_set_config(&fog);
    Check(compensated,
          "through the world-done hook the fog is compensated for the glow byte the composite receives (24/255 "
          "when a client glow of 1.1 wraps, 0 with the ffx CVar off), never for the clamped DayNight glow 1.0");
}

void CheckColourGradingAfterReset(Harness& h, const D3DVIEWPORT9& world, unsigned uploadsBeforeReset)
{
    const GradedFrame graded = RenderGradedFrame(h, Request(world, 1.0f, g_shippedCurve));
    const CurveMatch match = CompareStripes(graded.image, world, kStripeSampleRow, g_shippedCurve, 1.0f);
    PrintCurveMatch("after Reset to 1024x600", match);
    Check(graded.Draws() == 1 && match.WithinDitheredConversion() && graded.before.holdsCurve &&
              graded.after.curveUploads == uploadsBeforeReset,
          "grading draws after Reset with the managed curve texture it kept, without uploading it again");
    Config defaults = {};
    vf_test_set_config(&defaults);
}

unsigned CurveUploads()
{
    GradingStats stats;
    vf_test_grading_stats(&stats);
    return stats.curveUploads;
}

Image GradedSyntheticStripes(Harness& h, const D3DVIEWPORT9& world)
{
    float synthetic[kGradingCurveEntries];
    SyntheticCurve(synthetic);
    const GradedFrame graded = RenderGradedFrame(h, Request(world, 1.0f, synthetic));
    Config defaults = {};
    vf_test_set_config(&defaults);
    return graded.Draws() == 1 && graded.statesKept ? graded.image : Image();
}

CurveMatch CompareSyntheticStripes(const Image& image, const D3DVIEWPORT9& world)
{
    float synthetic[kGradingCurveEntries];
    SyntheticCurve(synthetic);
    return image.w ? CompareStripes(image, world, kStripeSampleRow, synthetic, 1.0f) : CurveMatch();
}
}
