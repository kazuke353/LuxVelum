#pragma once

#include "engine.h"
#include "fog_data.h"

#include <cstdint>

class FogDevice;

struct ForeverLook
{
    bool valid = false;
    float coverage = 0.0f;
    bool hasGradingCurve = false;
    float gradingCurve[kGradingCurveEntries] = {};
};

struct ForeverLookFrame
{
    engine::ScreenEffects effects;
    bool cameraInLiquid = false;
    ForeverLook look;
};

struct ForeverLookStatus
{
    bool glowDelivered = false;
    uint8_t deliveredGlowByte = 0;
    bool graded = false;
    float gradingStrength = 0.0f;
    const char* grading = "";
};

float ForeverLookWeight(float coverage);

void EnableForeverLook(FogDevice* (*device)(), bool glowPassColour, bool gradingPlacement, bool glueScreensReadable);
void UseTestForeverLookFrame(const ForeverLookFrame& frame);
void UseTestGlueScreens(bool onGlueScreens);
bool OnGlueScreens();
void ForeverLookAtPresent(FogDevice* device);
void ForeverLookBeforeEarlyFog();
void ForeverLookAtWorldDone();
void ForeverLookAfterScreenEffects();
void ForeverLookAtFrameEnd();
bool DeliveredGlowThisFrame(float& amount);
ForeverLookStatus LastForeverLookStatus();
