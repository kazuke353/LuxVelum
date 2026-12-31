#pragma once

#include <cstdint>
#include <string>
#include <vector>

constexpr int kGrassConstantCount = 8;
constexpr double kSecondsPerTick = 0.001;

struct GrassWindFrame
{
    float camera[3];
    float focus[3];
    bool focusValid;
    double seconds;
};

struct GrassWindTuning
{
    bool sway;
    bool parting;
    float strength;
};

void GrassWindConstants(const GrassWindFrame& frame, const GrassWindTuning& tuning,
                        float out[kGrassConstantCount][4]);
std::vector<uint32_t> AssembleShaderBody(const std::string& source);
struct SwayingGrassShader
{
    std::vector<uint32_t> tokens;
    bool sampledWeights = false;
};

std::string GrassMotionSource(bool sampledWeights);
const std::vector<uint32_t>& GrassMotionTokens(bool sampledWeights);
const char* GrassWeightSamplerSource();
const std::vector<uint32_t>& GrassAnchorTokens();
bool IsGrassShader(const uint32_t* code, uint32_t bytes);
std::vector<uint32_t> WithGrassMotion(const uint32_t* code, uint32_t bytes, bool sampledWeights);

struct GrassBladeInput
{
    bool found = false;
    uint32_t usage = 5;
    uint32_t usageIndex = 0;
};

GrassBladeInput GrassShaderBladeInput();
float GrassStillBase();
float GrassSwayWeightAt(float texcoordV);
const SwayingGrassShader* SwayingGrassShaderFor(const uint32_t* code, uint32_t bytes, bool vertexTextures);
