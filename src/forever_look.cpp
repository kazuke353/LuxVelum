#include "forever_look.h"

#include "client_glue.h"
#include "config.h"
#include "d3d9_wrap.h"
#include "fog_model.h"
#include "log.h"
#include "luxvelum_switch.h"
#include "status_log.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
constexpr float kGlowByteScale = 255.0f;
constexpr unsigned kDebugSummaryFrames = 600;
constexpr int kNoClassicLightMap = -1;
constexpr const char* kGradingOff = "off";
constexpr const char* kSwitchedOff = "Luxvelum is switched off";
constexpr const char* kGhostEffect = "ghost effect";
constexpr const char* kCameraUnderWater = "camera under water";
constexpr const char* kNoWorldViewport = "no world viewport";
constexpr const char* kNoClassicLight = "no Classic light covers the camera";
constexpr const char* kNoGradedClassicLight = "no Classic light around the camera carries a grading curve";
constexpr const char* kStoppedAfterException = "stopped after an exception, see Luxvelum.log";

struct GlowFrame
{
    bool delivered = false;
    uint8_t deliveredByte = 0;
};

enum class GradingState
{
    NoWorld,
    Off,
    Idle,
    Skipped,
    Ready,
};

struct GradingFrame
{
    GradingState state = GradingState::NoWorld;
    const char* reason = "";
    D3DVIEWPORT9 viewport = {};
    float curve[kGradingCurveEntries] = {};
    GradingPass pass;
};

struct ForeverLookClient
{
    FogDevice* (*device)();
    ForeverLookFrame (*frame)(const Config& cfg);
};

struct FrameRead
{
    bool attempted = false;
    bool read = false;
    ForeverLookFrame frame;
};

bool LookNeeded(const Config& cfg)
{
    return cfg.colorGrading > 0.0f;
}

ForeverLook ResolveForeverLook(const Config& cfg, bool underWater)
{
    ForeverLook look;
    engine::ClassicLightInputs light;
    if (!GlobalFogData().Loaded() || !engine::ReadClassicLightInputs(light))
        return look;
    light.lightParams.underWater = underWater;
    AuthoredFog fog = {};
    const int lightMap = UsesFogData(cfg, PlaceOf(light.mapId, light.camPos)) ? light.mapId : kNoClassicLightMap;
    GlobalFogData().Resolve(lightMap, light.camPos, light.dayFraction, light.lightParams, fog);
    look.valid = std::isfinite(fog.coverage);
    look.coverage = fog.coverage;
    look.hasGradingCurve = fog.hasGradingCurve;
    std::memcpy(look.gradingCurve, fog.gradingCurve, sizeof(look.gradingCurve));
    return look;
}

ForeverLookFrame GameForeverLookFrame(const Config& cfg)
{
    ForeverLookFrame frame;
    frame.effects = engine::ReadScreenEffects();
    frame.cameraInLiquid = engine::CameraInLiquid();
    if (LookNeeded(cfg))
        frame.look = ResolveForeverLook(cfg, frame.cameraInLiquid && cfg.underwaterMedium);
    return frame;
}

ForeverLookFrame g_testFrame;

ForeverLookFrame TestForeverLookFrame(const Config&)
{
    return g_testFrame;
}

FogDevice* NoFogDevice()
{
    return nullptr;
}

ForeverLookClient g_client = {&NoFogDevice, &GameForeverLookFrame};
bool g_glowAvailable = false;
bool g_gradingAvailable = false;
bool g_glowFailed = false;
bool g_gradingFailed = false;
GlowFrame g_glow;
GradingFrame g_grading;
FrameRead g_frameRead;
FogDevice* g_gradingDevice = nullptr;
bool g_testOnGlueScreens = false;
bool g_worldGradedSincePresent = false;
bool g_underwaterBlurDropLogged = false;
ForeverLookStatus g_status;
StatusLog g_gradingLog;
unsigned g_frames = 0;

int ForeverLookFilter(unsigned code, const char* where)
{
    VF_LOG_ERROR("exception 0x%08X in %s; it is off for this session, the fog continues", code, where);
    return EXCEPTION_EXECUTE_HANDLER;
}

void ReadDeliveredGlow(const ForeverLookFrame& frame)
{
    g_glow = GlowFrame();
    engine::GlowCompositePasses passes;
    if (!g_glowAvailable || g_glowFailed || !engine::FindGlowCompositePasses(frame.effects, passes))
        return;
    g_glow.delivered = engine::ReadGlowByte(passes.pass[0], g_glow.deliveredByte);
}

bool DropsUnderwaterBlur(const ForeverLookFrame& frame, const Config& cfg)
{
    return frame.cameraInLiquid && cfg.underwaterMedium && !cfg.underwaterBlur;
}

void DropTheClientsUnderwaterBlur(const ForeverLookFrame& frame)
{
    engine::GlowCompositePasses passes;
    if (!g_glowAvailable || g_glowFailed || !DropsUnderwaterBlur(frame, GlobalConfig().Get()) ||
        !engine::FindGlowCompositePasses(frame.effects, passes))
        return;
    bool dropped = false;
    for (uintptr_t pass : passes.pass)
        dropped = engine::DropUnderwaterBlur(pass) || dropped;
    if (dropped && !g_underwaterBlurDropLogged)
        VF_LOG_INFO("under water: the client's screen blur is left out (UnderwaterBlur=0)");
    g_underwaterBlurDropLogged = g_underwaterBlurDropLogged || dropped;
}

void RecordGlowStatus()
{
    g_status.glowDelivered = g_glow.delivered;
    g_status.deliveredGlowByte = g_glow.deliveredByte;
}

GradingFrame NotGraded(GradingState state, const char* reason)
{
    GradingFrame grading;
    grading.state = state;
    grading.reason = reason;
    return grading;
}

WorldImageAdjustment WorldImage(const Config& cfg)
{
    return WorldImageFromSettings(cfg.worldBrightness, cfg.worldContrast, cfg.worldGamma);
}

WorldImageAdjustment ScreenImage(const Config& cfg)
{
    if (cfg.screenImageFollowsWorld)
        return WorldImage(cfg);
    return WorldImageFromSettings(cfg.screenBrightness, cfg.screenContrast, cfg.screenGamma);
}

bool GradingPassWanted(const Config& cfg)
{
    return cfg.colorGrading > 0.0f || !IsNeutral(WorldImage(cfg));
}

GradingFrame CurveGrading(const ForeverLookFrame& frame, const Config& cfg, bool worldViewportRead)
{
    if (cfg.colorGrading <= 0.0f)
        return NotGraded(GradingState::Off, kGradingOff);
    if (frame.effects.death && frame.effects.current == frame.effects.death)
        return NotGraded(GradingState::Idle, kGhostEffect);
    if (frame.cameraInLiquid && !cfg.underwaterMedium)
        return NotGraded(GradingState::Idle, kCameraUnderWater);
    if (!worldViewportRead)
        return NotGraded(GradingState::Skipped, kNoWorldViewport);
    if (!frame.look.valid)
        return NotGraded(GradingState::Skipped, "no Classic light data or camera inputs");
    const float strength = cfg.colorGrading * ForeverLookWeight(frame.look.coverage);
    if (!(strength > 0.0f))
        return NotGraded(GradingState::Idle, kNoClassicLight);
    if (!frame.look.hasGradingCurve)
        return NotGraded(GradingState::Idle, kNoGradedClassicLight);
    GradingFrame grading = NotGraded(GradingState::Ready, "");
    std::memcpy(grading.curve, frame.look.gradingCurve, sizeof(grading.curve));
    grading.pass.curveStrength = strength;
    return grading;
}

GradingFrame PrepareGrading(const ForeverLookFrame& frame, const Config& cfg)
{
    if (!GradingPassWanted(cfg))
        return NotGraded(GradingState::Off, kGradingOff);
    if (!g_gradingAvailable)
        return NotGraded(GradingState::Skipped, "unavailable in this client");
    if (g_gradingFailed)
        return NotGraded(GradingState::Skipped, kStoppedAfterException);
    D3DVIEWPORT9 world = {};
    const bool worldViewportRead = engine::OpaqueViewport(world);
    GradingFrame grading = CurveGrading(frame, cfg, worldViewportRead);
    const WorldImageAdjustment image = WorldImage(cfg);
    if (IsNeutral(image) && grading.state != GradingState::Ready)
        return grading;
    if (!worldViewportRead)
        return NotGraded(GradingState::Skipped, kNoWorldViewport);
    if (grading.state != GradingState::Ready)
        grading = NotGraded(GradingState::Ready, "");
    grading.viewport = world;
    grading.pass.image = image;
    return grading;
}

void RecordGrading(GradingState state, const char* reason, float strength)
{
    g_status.graded = state == GradingState::Ready;
    g_status.gradingStrength = g_status.graded ? strength : 0.0f;
    g_status.grading = reason;
    if (state == GradingState::Ready)
    {
        g_gradingLog.Drawn();
        return;
    }
    if (state == GradingState::Idle)
    {
        const StatusLogLine line = g_gradingLog.Idle(reason);
        if (line.write)
            LogWrite(line.level, "colour grading idle: %s%s", reason,
                     line.level == LogLevel::Info ? " (repeats are logged at LogLevel 2)" : "");
        return;
    }
    const StatusLogLine line = g_gradingLog.Skip(reason);
    if (line.write)
        LogWrite(line.level, "colour grading skipped: %s", reason);
}

void ReleaseGradingWhenOff()
{
    FogDevice* device = g_gradingDevice;
    g_gradingDevice = nullptr;
    if (device && device == g_client.device())
        ReleaseGrading(device);
}

void GradeWorldFrame()
{
    const GradingFrame grading = g_grading;
    g_grading = GradingFrame();
    if (!GradingPassWanted(GlobalConfig().Get()) || LuxvelumSwitchedOff())
    {
        ReleaseGradingWhenOff();
        g_status.graded = false;
        g_status.grading = LuxvelumSwitchedOff() ? kSwitchedOff : kGradingOff;
        return;
    }
    if (grading.state == GradingState::NoWorld)
        return;
    if (grading.state != GradingState::Ready)
    {
        RecordGrading(grading.state, grading.reason, 0.0f);
        return;
    }
    FogDevice* device = g_client.device();
    if (device)
        g_gradingDevice = device;
    const char* skip = "";
    if (GradeWorld(device, grading.viewport, grading.curve, grading.pass, &skip))
    {
        g_worldGradedSincePresent = true;
        RecordGrading(GradingState::Ready, "", grading.pass.curveStrength);
    }
    else
        RecordGrading(GradingState::Skipped, skip && *skip ? skip : "the grading pass could not draw", 0.0f);
}

bool NeverOnGlueScreens()
{
    return false;
}

bool TestOnGlueScreens()
{
    return g_testOnGlueScreens;
}

struct GlueScreenGrading
{
    bool (*onGlueScreens)() = &NeverOnGlueScreens;
    bool graded = false;
    const char* skip = "";
};

GlueScreenGrading g_glueScreens;

bool GlueScreenGradingWanted(const Config& cfg)
{
    return g_gradingAvailable && !g_gradingFailed && !LuxvelumSwitchFlippedOff() && !IsNeutral(ScreenImage(cfg));
}

void NoteGlueScreenGrading(bool graded, const char* skip)
{
    if (graded && !g_glueScreens.graded)
        VF_LOG_INFO("world image applied to the login, character and loading screens, interface included");
    else if (!graded && g_glueScreens.graded && !*skip)
        VF_LOG_INFO("world image no longer applied to the login, character and loading screens");
    if (*skip && std::strcmp(skip, g_glueScreens.skip) != 0)
        VF_LOG_ERROR("world image on the login, character and loading screens skipped: %s", skip);
    g_glueScreens.graded = graded;
    g_glueScreens.skip = skip;
}

void GradeGlueScreen(FogDevice* device)
{
    const Config& cfg = GlobalConfig().Get();
    const bool worldGraded = g_worldGradedSincePresent;
    g_worldGradedSincePresent = false;
    if (worldGraded || !GlueScreenGradingWanted(cfg) || !g_glueScreens.onGlueScreens())
    {
        NoteGlueScreenGrading(false, "");
        return;
    }
    static const float kNoCurve[kGradingCurveEntries] = {};
    GradingPass pass;
    pass.image = ScreenImage(cfg);
    const char* skip = "";
    const bool graded = GradeBackBuffer(device, kNoCurve, pass, &skip);
    if (device)
        g_gradingDevice = device;
    NoteGlueScreenGrading(graded, graded ? "" : (skip && *skip ? skip : "the grading pass could not draw"));
}

void LogDebugSummary()
{
    if (++g_frames % kDebugSummaryFrames != 0 || !LogEnabled(LogLevel::Debug))
        return;
    if (g_status.graded)
        VF_LOG_DEBUG("Forever look: glow byte %u%s, colour grading %.2f", g_status.deliveredGlowByte,
                     g_status.glowDelivered ? "" : " (glow composite not current)", g_status.gradingStrength);
    else
        VF_LOG_DEBUG("Forever look: glow byte %u%s, colour grading %s", g_status.deliveredGlowByte,
                     g_status.glowDelivered ? "" : " (glow composite not current)", g_status.grading);
}

bool ReadFrame(ForeverLookFrame& frame)
{
    __try
    {
        frame = g_client.frame(GlobalConfig().Get());
        return true;
    }
    __except (ForeverLookFilter(GetExceptionCode(), "the Forever look inputs"))
    {
        g_glowFailed = true;
        g_gradingFailed = true;
        return false;
    }
}

void FailGlow()
{
    g_glowFailed = true;
    g_glow = GlowFrame();
}

void ReadDeliveredGlowGuarded(const ForeverLookFrame& frame)
{
    __try
    {
        ReadDeliveredGlow(frame);
        DropTheClientsUnderwaterBlur(frame);
        RecordGlowStatus();
    }
    __except (ForeverLookFilter(GetExceptionCode(), "the glow byte read"))
    {
        FailGlow();
    }
}

void LeaveTheClientsGlow()
{
    g_glow = GlowFrame();
    RecordGlowStatus();
}

bool ReadFrameAndGlowOnce()
{
    if (g_frameRead.attempted)
        return g_frameRead.read;
    g_frameRead.attempted = true;
    if (LuxvelumSwitchedOff())
    {
        LeaveTheClientsGlow();
        return false;
    }
    g_frameRead.read = ReadFrame(g_frameRead.frame);
    if (!g_frameRead.read)
    {
        FailGlow();
        return false;
    }
    ReadDeliveredGlowGuarded(g_frameRead.frame);
    return true;
}
}

float ForeverLookWeight(float coverage)
{
    if (!(coverage > kMinimumClassicCoverage))
        return 0.0f;
    return std::min((coverage - kMinimumClassicCoverage) / (1.0f - kMinimumClassicCoverage), 1.0f);
}

void EnableForeverLook(FogDevice* (*device)(), bool glowPassColour, bool gradingPlacement, bool glueScreensReadable)
{
    g_client = {device, &GameForeverLookFrame};
    g_glowAvailable = glowPassColour;
    g_gradingAvailable = gradingPlacement;
    g_glueScreens = GlueScreenGrading();
    if (glueScreensReadable)
        g_glueScreens.onGlueScreens = &engine::OnLoginOrLoadingScreens;
    VF_LOG_INFO("glow byte %s, colour grading %s, login, character and loading screens %s",
                glowPassColour ? "readable" : "unreadable", gradingPlacement ? "available" : "unavailable",
                glueScreensReadable ? "recognised" : "not recognised");
}

void UseTestForeverLookFrame(const ForeverLookFrame& frame)
{
    g_testFrame = frame;
    g_client = {&LatestFogDevice, &TestForeverLookFrame};
    g_glowAvailable = true;
    g_gradingAvailable = true;
    g_glowFailed = false;
    g_gradingFailed = false;
    g_frameRead = FrameRead();
    g_glueScreens = GlueScreenGrading();
    g_glueScreens.onGlueScreens = &TestOnGlueScreens;
    g_testOnGlueScreens = false;
    g_worldGradedSincePresent = false;
}

bool OnGlueScreens()
{
    return g_glueScreens.onGlueScreens();
}

void UseTestGlueScreens(bool onGlueScreens)
{
    g_testOnGlueScreens = onGlueScreens;
}

void ForeverLookAtPresent(FogDevice* device)
{
    __try
    {
        GradeGlueScreen(device);
    }
    __except (ForeverLookFilter(GetExceptionCode(), "the world image on the login and loading screens"))
    {
        g_gradingFailed = true;
    }
}

void ForeverLookBeforeEarlyFog()
{
    ReadFrameAndGlowOnce();
}

void ForeverLookAtWorldDone()
{
    if (!ReadFrameAndGlowOnce())
    {
        g_grading = GradingFrame();
        return;
    }
    __try
    {
        g_grading = PrepareGrading(g_frameRead.frame, GlobalConfig().Get());
    }
    __except (ForeverLookFilter(GetExceptionCode(), "colour grading"))
    {
        g_gradingFailed = true;
        g_grading = GradingFrame();
    }
}

void ForeverLookAfterScreenEffects()
{
    __try
    {
        GradeWorldFrame();
    }
    __except (ForeverLookFilter(GetExceptionCode(), "colour grading"))
    {
        g_gradingFailed = true;
        g_grading = GradingFrame();
    }
}

void ForeverLookAtFrameEnd()
{
    g_glow = GlowFrame();
    ForeverLookAfterScreenEffects();
    g_frameRead = FrameRead();
    LogDebugSummary();
}

bool DeliveredGlowThisFrame(float& amount)
{
    if (!g_glow.delivered)
        return false;
    amount = g_glow.deliveredByte / kGlowByteScale;
    return true;
}

ForeverLookStatus LastForeverLookStatus()
{
    return g_status;
}
