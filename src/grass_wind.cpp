/*
 * Copyright (C) 2026 WarcraftXL
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "grass_wind.h"

#include "log.h"
#include "vertex_shader_survey.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>

namespace
{
constexpr const char* kInjectionAnchor = "add r0, r0, c3";
constexpr uint32_t kUnitConstant = 13;
constexpr uint32_t kBladeTexcoord = 3;
constexpr uint32_t kDclUsageMask = 0x1Fu;
constexpr unsigned kDclUsageIndexShift = 16;
constexpr uint32_t kDclUsageIndexMask = 0xFu;
constexpr size_t kLoggedTokensPerLine = 16;
constexpr uint32_t kBlendWeightUsage = 1;
constexpr uint32_t kBlendIndicesUsage = 2;
constexpr uint32_t kFnvOffset = 2166136261u;
constexpr uint32_t kFnvPrime = 16777619u;
constexpr float kTwoPi = 6.2831853f;
constexpr float kDegrees = kTwoPi / 360.0f;
constexpr float kRepulsionEpsilon = 1.0e-3f;
constexpr float kBladeJitter = 1.7f;
constexpr float kBladeHashX = 0.737f;
constexpr float kBladeHashY = 1.311f;
constexpr float kCrossWaveSpeedRatio = 1.37f;
constexpr float kMinWavelength = 0.1f;
constexpr float kMinShape = 0.01f;

constexpr uint32_t kEndToken = 0x0000FFFFu;
constexpr uint32_t kOpcodeMask = 0xFFFFu;
constexpr uint32_t kCommentOpcode = 0xFFFEu;
constexpr unsigned kCommentLengthShift = 16;
constexpr uint32_t kCommentLengthMask = 0x7FFFu;
constexpr unsigned kInstructionLengthShift = 24;
constexpr uint32_t kInstructionLengthMask = 0x0Fu;
constexpr uint32_t kParameterBit = 0x80000000u;
constexpr uint32_t kRegisterNumberMask = 0x7FFu;
constexpr unsigned kRegisterTypeLowShift = 28;
constexpr uint32_t kRegisterTypeLowMask = 0x7u;
constexpr unsigned kRegisterTypeHighShift = 8;
constexpr uint32_t kRegisterTypeHighMask = 0x18u;
constexpr unsigned kWriteMaskShift = 16;
constexpr uint32_t kFullWriteMask = 0xFu;
constexpr uint32_t kSaturate = 1u << 20;
constexpr unsigned kSwizzleShift = 16;
constexpr unsigned kSwizzleComponentBits = 2;
constexpr uint32_t kNegate = 1u << 24;
constexpr int kComponents = 4;
constexpr const char* kComponentNames = "xyzw";
constexpr const char* kSaturateSuffix = "_sat";

enum Opcode : uint32_t
{
    kMov = 0x01,
    kAdd = 0x02,
    kMad = 0x04,
    kMul = 0x05,
    kRcp = 0x06,
    kRsq = 0x07,
    kDp3 = 0x08,
    kSlt = 0x0C,
    kTexLdl = 0x5F,
    kFrc = 0x13,
    kDcl = 0x1F,
    kSinCos = 0x25,
    kDefB = 0x2F,
    kDefI = 0x50,
    kDef = 0x51,
};

enum RegisterType : uint32_t
{
    kTemp = 0,
    kInput = 1,
    kConst = 2,
    kSampler = 10,
};

struct Mnemonic
{
    const char* name;
    Opcode opcode;
    int sources;
};

constexpr Mnemonic kMnemonics[] = {
    {"mov", kMov, 1}, {"add", kAdd, 2}, {"mad", kMad, 3}, {"mul", kMul, 2},      {"rcp", kRcp, 1},
    {"rsq", kRsq, 1}, {"dp3", kDp3, 2}, {"slt", kSlt, 2}, {"frc", kFrc, 1}, {"sincos", kSinCos, 1},
    {"texldl", kTexLdl, 2},
};

struct RegisterLetter
{
    char letter;
    RegisterType type;
};

constexpr RegisterLetter kRegisterLetters[] = {{'r', kTemp}, {'v', kInput}, {'c', kConst}, {'s', kSampler}};

constexpr float kWindHeadingDegrees = 45.0f;
constexpr float kWindSpeed = 3.0f;
constexpr float kWindAmplitude = 0.060f;
constexpr float kWindWavelength = 18.0f;
constexpr float kCrossAmplitude = 0.02f;
constexpr float kCrossWavelength = 6.5f;
constexpr float kCrossHeadingDegrees = 35.0f;
constexpr float kWindLean = 0.35f;
constexpr float kBladeVariance = 0.6f;
constexpr float kSwayDistanceFade = 0.015f;
constexpr float kStillBase = 0.3f;

constexpr float kPartingRadius = 2.0f;
constexpr float kPartingCentre = 0.5f;
constexpr float kPartingEdge = 0.0f;
constexpr float kPartingConeHeight = 0.5f;
constexpr float kPartingMinHeight = 0.3f;

const char* const kMotionRepulsion = "    dp3 r2.x, c0, r0\n"
                                  "    dp3 r2.y, c1, r0\n"
                                  "    add r2.xy, r2, c14\n"
                                  "    mov r4.xy, r2\n"
                                  "    dp3 r3.z, c2, r0\n"
                                  "    add r3.z, r3.z, c14.z\n"
                                  "    add r3.z, r3.z, -c16.z\n"
                                  "    add r3.z, r3.z, -c15.z\n"
                                  "    mul_sat r4.z, r3.z, c15.x\n"
                                  "    add r2.xy, r2, -c16\n"
                                  "    mul r2.z, r2.x, r2.x\n"
                                  "    mad r2.z, r2.y, r2.y, r2.z\n"
                                  "    add r2.z, r2.z, c15.w\n"
                                  "    rsq r2.w, r2.z\n"
                                  "    mul r3.x, r2.z, r2.w\n"
                                  "    mul_sat r3.y, r3.x, c15.y\n"
                                  "    mad r3.y, c17.x, r3.y, c17.y\n"
                                  "    slt r3.z, r3.x, c17.z\n"
                                  "    mul r3.y, r3.y, r3.z\n"
                                  "    mul r3.y, r3.y, r4.z\n"
                                  "    mul r3.y, r3.y, r2.w\n"
                                  "    mul r2.xy, r2, r3.y\n";

const char* const kStockWeighting = "    add r5.z, c13.y, -v3.y\n"
                                    "    add r5.z, r5.z, c21.z\n"
                                    "    mul_sat r5.z, r5.z, c21.w\n";

const char* const kSampledWeighting = "    mov r5, c13.x\n"
                                      "    mov r5.xy, v3\n"
                                      "    texldl r5, r5, s0\n"
                                      "    mov r5.z, r5.x\n";

const char* const kWeightSamplerDeclaration = "    dcl_2d s0\n";
constexpr uint32_t kWeightSamplerDeclarationTokens[] = {0x0200001Fu, 0x90000000u, 0xA00F0800u};

const char* const kMotionSway = "    mul r5.z, r5.z, r5.z\n"
                                  "    mov r5.w, c13.y\n"
                                  "    mad r5.w, r0.z, c20.w, r5.w\n"
                                  "    rcp r5.w, r5.w\n"
                                  "    mul r5.z, r5.z, r5.w\n"
                                  "    mul r3.x, r4.x, c20.x\n"
                                  "    mad r3.x, r4.y, c20.y, r3.x\n"
                                  "    frc r3.x, r3.x\n"
                                  "    mad r2.z, r3.x, c21.y, c21.x\n"
                                  "    mul r5.z, r5.z, r2.z\n"
                                  "    mul r3.x, r3.x, c20.z\n"
                                  "    mul r3.y, r4.x, c18.z\n"
                                  "    mad r3.y, r4.y, c18.w, r3.y\n"
                                  "    add r3.y, r3.y, r3.x\n"
                                  "    add r3.y, r3.y, c17.w\n"
                                  "    mul r3.z, r4.x, c19.z\n"
                                  "    mad r3.z, r4.y, c19.w, r3.z\n"
                                  "    add r3.z, r3.z, r3.x\n"
                                  "    add r3.z, r3.z, c14.w\n"
                                  "    sincos r4.xy, r3.y\n"
                                  "    add r4.w, r4.y, c16.w\n"
                                  "    sincos r5.xy, r3.z\n"
                                  "    mul r3.zw, c18.xxxy, r4.wwww\n"
                                  "    mad r3.zw, c19.xxxy, r5.yyyy, r3\n"
                                  "    mul r3.zw, r3, r5.zzzz\n"
                                  "    add r2.xy, r2, r3.zwzw\n"
                                  "    mul r3.xyz, c0, r2.x\n"
                                  "    mad r3.xyz, c1, r2.y, r3.xyz\n"
                                  "    add r0.xyz, r0, r3\n";

struct Instruction
{
    size_t at;
    uint32_t opcode;
    uint32_t length;
};

struct Register
{
    uint32_t type;
    uint32_t number;
};

std::string Trimmed(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

std::vector<std::string> Split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t at = text.find(separator); at != std::string::npos; at = text.find(separator, start))
    {
        parts.push_back(Trimmed(text.substr(start, at - start)));
        start = at + 1;
    }
    parts.push_back(Trimmed(text.substr(start)));
    return parts;
}

uint32_t RegisterBits(RegisterType type, uint32_t number)
{
    return kParameterBit | ((type & kRegisterTypeLowMask) << kRegisterTypeLowShift) |
           ((type & kRegisterTypeHighMask) << kRegisterTypeHighShift) | (number & kRegisterNumberMask);
}

Register RegisterOf(uint32_t parameter)
{
    const uint32_t type = ((parameter >> kRegisterTypeLowShift) & kRegisterTypeLowMask) |
                          ((parameter >> kRegisterTypeHighShift) & kRegisterTypeHighMask);
    return {type, parameter & kRegisterNumberMask};
}

bool ParseRegister(const std::string& text, uint32_t& bits, std::string& components)
{
    const size_t dot = text.find('.');
    const std::string name = text.substr(0, dot);
    components = dot == std::string::npos ? std::string() : text.substr(dot + 1);
    if (name.size() < 2 || components.size() > kComponents ||
        !std::all_of(name.begin() + 1, name.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return false;
    for (const RegisterLetter& letter : kRegisterLetters)
        if (letter.letter == name[0])
        {
            bits = RegisterBits(letter.type, static_cast<uint32_t>(std::strtoul(name.c_str() + 1, nullptr, 10)));
            return true;
        }
    return false;
}

bool ComponentIndex(char name, uint32_t& index)
{
    const char* found = std::strchr(kComponentNames, name);
    if (!name || !found)
        return false;
    index = static_cast<uint32_t>(found - kComponentNames);
    return true;
}

bool EncodeDestination(const std::string& text, bool saturate, uint32_t& token)
{
    std::string components;
    if (!ParseRegister(text, token, components))
        return false;
    uint32_t mask = components.empty() ? kFullWriteMask : 0;
    for (char name : components)
    {
        uint32_t index = 0;
        if (!ComponentIndex(name, index))
            return false;
        mask |= 1u << index;
    }
    token |= (mask << kWriteMaskShift) | (saturate ? kSaturate : 0);
    return true;
}

bool EncodeSource(const std::string& text, uint32_t& token)
{
    const bool negated = !text.empty() && text[0] == '-';
    std::string components;
    if (!ParseRegister(negated ? text.substr(1) : text, token, components))
        return false;
    if (components.empty())
        components = kComponentNames;
    uint32_t swizzle = 0;
    for (int i = 0; i < kComponents; ++i)
    {
        uint32_t index = 0;
        if (!ComponentIndex(components[std::min<size_t>(i, components.size() - 1)], index))
            return false;
        swizzle |= index << (kSwizzleComponentBits * i);
    }
    token |= (swizzle << kSwizzleShift) | (negated ? kNegate : 0);
    return true;
}

const Mnemonic* MnemonicNamed(const std::string& name)
{
    for (const Mnemonic& mnemonic : kMnemonics)
        if (name == mnemonic.name)
            return &mnemonic;
    return nullptr;
}

bool EncodeInstruction(const std::string& line, std::vector<uint32_t>& tokens)
{
    const size_t space = line.find(' ');
    if (space == std::string::npos)
        return false;
    std::string name = line.substr(0, space);
    const size_t suffix = name.size() - std::min(name.size(), std::strlen(kSaturateSuffix));
    const bool saturate = name.compare(suffix, std::string::npos, kSaturateSuffix) == 0;
    if (saturate)
        name.erase(suffix);
    const Mnemonic* mnemonic = MnemonicNamed(name);
    const std::vector<std::string> operands = Split(line.substr(space + 1), ',');
    if (!mnemonic || static_cast<int>(operands.size()) != mnemonic->sources + 1)
        return false;
    tokens.push_back(mnemonic->opcode | (static_cast<uint32_t>(operands.size()) << kInstructionLengthShift));
    uint32_t token = 0;
    if (!EncodeDestination(operands[0], saturate, token))
        return false;
    tokens.push_back(token);
    for (size_t i = 1; i < operands.size(); ++i)
    {
        if (!EncodeSource(operands[i], token))
            return false;
        tokens.push_back(token);
    }
    return true;
}

std::vector<Instruction> Instructions(const uint32_t* code, size_t count)
{
    std::vector<Instruction> found;
    for (size_t at = 1; at < count;)
    {
        const uint32_t token = code[at];
        if (token == kEndToken)
            return found;
        const uint32_t opcode = token & kOpcodeMask;
        const uint32_t length = opcode == kCommentOpcode ? (token >> kCommentLengthShift) & kCommentLengthMask
                                                         : (token >> kInstructionLengthShift) & kInstructionLengthMask;
        if (at + 1 + length > count)
            return {};
        if (opcode != kCommentOpcode)
            found.push_back({at, opcode, length});
        at += 1 + length;
    }
    return {};
}

std::vector<Register> Registers(const uint32_t* code, const Instruction& instruction)
{
    const bool defines = instruction.opcode == kDef || instruction.opcode == kDefI || instruction.opcode == kDefB;
    const size_t first = instruction.at + (instruction.opcode == kDcl ? 2 : 1);
    const size_t last = defines ? instruction.at + 1 : instruction.at + instruction.length;
    std::vector<Register> registers;
    for (size_t at = first; at <= last && at <= instruction.at + instruction.length; ++at)
        registers.push_back(RegisterOf(code[at]));
    return registers;
}

bool IsAnchor(const uint32_t* code, const Instruction& instruction, const std::vector<uint32_t>& anchor)
{
    return instruction.length + 1 == anchor.size() &&
           std::equal(anchor.begin(), anchor.end(), code + instruction.at);
}

const Instruction* AnchorIn(const uint32_t* code, const std::vector<Instruction>& instructions)
{
    const std::vector<uint32_t>& anchor = GrassAnchorTokens();
    for (const Instruction& instruction : instructions)
        if (IsAnchor(code, instruction, anchor))
            return &instruction;
    return nullptr;
}

struct GrassVerdict
{
    bool grass = false;
    bool samplerFree = true;
    bool grassLike = false;
    std::string reason;
};

struct ShaderInputs
{
    bool unitConstant = false;
    bool bladeTexcoord = false;
    bool skinned = false;
    bool samplerFree = true;
    std::vector<uint32_t> motionConstantsRead;
};

ShaderInputs InputsOf(const uint32_t* code, const std::vector<Instruction>& instructions)
{
    ShaderInputs inputs;
    for (const Instruction& instruction : instructions)
    {
        if (instruction.opcode == kDcl && instruction.length >= 2 &&
            RegisterOf(code[instruction.at + 2]).type == kInput)
        {
            const uint32_t usage = code[instruction.at + 1] & kDclUsageMask;
            inputs.skinned |= usage == kBlendWeightUsage || usage == kBlendIndicesUsage;
        }
        for (const Register& reg : Registers(code, instruction))
        {
            inputs.samplerFree &= reg.type != kSampler;
            inputs.unitConstant |= instruction.opcode == kDef && reg.type == kConst && reg.number == kUnitConstant;
            inputs.bladeTexcoord |= reg.type == kInput && reg.number == kBladeTexcoord;
            if (reg.type == kConst && reg.number >= kGrassConstantFirst && reg.number <= kGrassConstantLast &&
                std::find(inputs.motionConstantsRead.begin(), inputs.motionConstantsRead.end(), reg.number) ==
                    inputs.motionConstantsRead.end())
                inputs.motionConstantsRead.push_back(reg.number);
        }
    }
    std::sort(inputs.motionConstantsRead.begin(), inputs.motionConstantsRead.end());
    return inputs;
}

std::string ConstantList(const std::vector<uint32_t>& numbers)
{
    std::string text;
    for (uint32_t number : numbers)
        text += (text.empty() ? "c" : ", c") + std::to_string(number);
    return text;
}

GrassVerdict GrassVerdictOf(const uint32_t* code, const std::vector<Instruction>& instructions)
{
    if (code[0] != kVertexShader30Version)
        return {false, true, false, "not a vs_3_0 shader"};
    if (!AnchorIn(code, instructions))
        return {false, true, false, "no view-space step"};
    const ShaderInputs inputs = InputsOf(code, instructions);
    const bool grassLike = inputs.unitConstant && inputs.bladeTexcoord && !inputs.skinned;
    if (!inputs.motionConstantsRead.empty())
        return {false, true, grassLike,
                "reads " + ConstantList(inputs.motionConstantsRead) + ", which the motion needs" +
                    (grassLike ? "; defines c13, reads v3 and is not skinned, like the grass shader" : "")};
    if (!inputs.unitConstant)
        return {false, true, false, "defines no c13"};
    if (!inputs.bladeTexcoord)
        return {false, true, false, "reads no blade texcoord v3"};
    return {true, inputs.samplerFree, true, ""};
}

uint32_t CodeHash(const uint32_t* code, uint32_t bytes)
{
    uint32_t hash = kFnvOffset;
    const unsigned char* data = reinterpret_cast<const unsigned char*>(code);
    for (uint32_t i = 0; i < bytes; ++i)
        hash = (hash ^ data[i]) * kFnvPrime;
    return hash;
}

GrassBladeInput& TakenBladeInput()
{
    static GrassBladeInput input;
    return input;
}

GrassBladeInput BladeInputOf(const uint32_t* code, const std::vector<Instruction>& instructions)
{
    for (const Instruction& instruction : instructions)
    {
        if (instruction.opcode != kDcl || instruction.length < 2)
            continue;
        const Register reg = RegisterOf(code[instruction.at + 2]);
        if (reg.type == kInput && reg.number == kBladeTexcoord)
            return {true, code[instruction.at + 1] & kDclUsageMask,
                    (code[instruction.at + 1] >> kDclUsageIndexShift) & kDclUsageIndexMask};
    }
    return {};
}

void LogShaderTokens(const uint32_t* code, uint32_t bytes)
{
    const size_t count = bytes / sizeof(uint32_t);
    for (size_t first = 0; first < count; first += kLoggedTokensPerLine)
    {
        std::string line;
        char token[12];
        for (size_t i = first; i < count && i < first + kLoggedTokensPerLine; ++i)
        {
            std::snprintf(token, sizeof(token), " %08X", code[i]);
            line += token;
        }
        VF_LOG_INFO("grass: the %u-byte grass shader, tokens %zu..%zu:%s", bytes, first,
                    std::min(count, first + kLoggedTokensPerLine) - 1, line.c_str());
    }
}

SwayingGrassShader BuildGrassShader(const uint32_t* code, uint32_t bytes, bool vertexTextures)
{
    const std::vector<Instruction> instructions = Instructions(code, bytes / sizeof(uint32_t));
    if (!AnchorIn(code, instructions))
        return {};
    const GrassVerdict verdict = GrassVerdictOf(code, instructions);
    VF_LOG_INFO("grass: the %u-byte vertex shader moves its vertices with \"%s\"; %s%s", bytes, kInjectionAnchor,
                verdict.grass ? "taken for grass" : "not grass: ", verdict.reason.c_str());
    if (verdict.grassLike && !verdict.grass)
        LogShaderTokens(code, bytes);
    if (!verdict.grass)
        return {};
    const GrassBladeInput input = BladeInputOf(code, instructions);
    TakenBladeInput() = input;
    VF_LOG_INFO("grass: the blade texcoord v3 is declared with usage %u index %u%s", input.usage, input.usageIndex,
                input.found ? "" : " (no dcl found)");
    SwayingGrassShader swaying;
    swaying.sampledWeights = vertexTextures && verdict.samplerFree;
    swaying.tokens = WithGrassMotion(code, bytes, swaying.sampledWeights);
    if (swaying.tokens.empty())
        VF_LOG_INFO("grass: the grass motion could not be written; the %u-byte grass shader stays still", bytes);
    else
        VF_LOG_INFO("grass: wind added to the %u-byte grass shader (%u bytes now), %s", bytes,
                    static_cast<unsigned>(swaying.tokens.size() * sizeof(uint32_t)),
                    swaying.sampledWeights ? "each vertex weighed by its height in its blade, read from a weight "
                                             "map of the grass texture"
                    : vertexTextures       ? "weighed by its texcoord v, since the shader samples a texture itself"
                                           : "weighed by its texcoord v, since the device reads no R32F vertex "
                                             "textures");
    return swaying;
}

float Clamped(float value, float low, float high)
{
    return std::min(std::max(value, low), high);
}
}

std::vector<uint32_t> AssembleShaderBody(const std::string& source)
{
    std::vector<uint32_t> tokens;
    for (const std::string& line : Split(source, '\n'))
        if (!line.empty() && !EncodeInstruction(line, tokens))
            return {};
    return tokens;
}

std::string GrassMotionSource(bool sampledWeights)
{
    return std::string(kMotionRepulsion) + (sampledWeights ? kSampledWeighting : kStockWeighting) + kMotionSway;
}

const std::vector<uint32_t>& GrassMotionTokens(bool sampledWeights)
{
    static const std::vector<uint32_t> stock = AssembleShaderBody(GrassMotionSource(false));
    static const std::vector<uint32_t> sampled = AssembleShaderBody(GrassMotionSource(true));
    return sampledWeights ? sampled : stock;
}

const char* GrassWeightSamplerSource()
{
    return kWeightSamplerDeclaration;
}

const std::vector<uint32_t>& GrassAnchorTokens()
{
    static const std::vector<uint32_t> tokens = AssembleShaderBody(kInjectionAnchor);
    return tokens;
}

bool IsGrassShader(const uint32_t* code, uint32_t bytes)
{
    if (!code || bytes < sizeof(uint32_t))
        return false;
    return GrassVerdictOf(code, Instructions(code, bytes / sizeof(uint32_t))).grass;
}

std::vector<uint32_t> WithGrassMotion(const uint32_t* code, uint32_t bytes, bool sampledWeights)
{
    const std::vector<uint32_t>& motion = GrassMotionTokens(sampledWeights);
    const size_t count = bytes / sizeof(uint32_t);
    const std::vector<Instruction> instructions = code ? Instructions(code, count) : std::vector<Instruction>{};
    const Instruction* anchor = AnchorIn(code, instructions);
    if (motion.empty() || !anchor || code[0] != kVertexShader30Version)
        return {};
    const size_t after = anchor->at + 1 + anchor->length;
    std::vector<uint32_t> swaying(code, code + after);
    if (sampledWeights)
        swaying.insert(swaying.begin() + 1, std::begin(kWeightSamplerDeclarationTokens),
                       std::end(kWeightSamplerDeclarationTokens));
    swaying.insert(swaying.end(), motion.begin(), motion.end());
    swaying.insert(swaying.end(), code + after, code + count);
    return swaying;
}

GrassBladeInput GrassShaderBladeInput()
{
    return TakenBladeInput();
}

float GrassStillBase()
{
    return Clamped(kStillBase, 0.0f, 0.9f);
}

float GrassSwayWeightAt(float texcoordV)
{
    const float stillBase = GrassStillBase();
    const float above = Clamped((1.0f - texcoordV - stillBase) / (1.0f - stillBase), 0.0f, 1.0f);
    return above * above;
}

const SwayingGrassShader* SwayingGrassShaderFor(const uint32_t* code, uint32_t bytes, bool vertexTextures)
{
    static std::map<std::pair<uint32_t, bool>, SwayingGrassShader> built;
    if (!code || bytes == 0)
        return nullptr;
    const std::pair<uint32_t, bool> key(CodeHash(code, bytes), vertexTextures);
    auto found = built.find(key);
    if (found == built.end())
        found = built.emplace(key, BuildGrassShader(code, bytes, vertexTextures)).first;
    return found->second.tokens.empty() ? nullptr : &found->second;
}

void GrassWindConstants(const GrassWindFrame& frame, const GrassWindTuning& tuning,
                        float out[kGrassConstantCount][4])
{
    const float heading = kWindHeadingDegrees * kDegrees;
    const float crossHeading = (kWindHeadingDegrees + kCrossHeadingDegrees) * kDegrees;
    const float waveNumber = kTwoPi / std::max(kWindWavelength, kMinWavelength);
    const float crossWaveNumber = kTwoPi / std::max(kCrossWavelength, kMinWavelength);
    const float strength = tuning.sway ? std::max(tuning.strength, 0.0f) : 0.0f;
    const float amplitude = kWindAmplitude * strength;
    const float crossAmplitude = kCrossAmplitude * strength;
    const float lean = tuning.sway ? kWindLean : 0.0f;
    const float phase = static_cast<float>(-std::fmod(waveNumber * kWindSpeed * frame.seconds, kTwoPi));
    const float crossPhase =
        static_cast<float>(-std::fmod(crossWaveNumber * kWindSpeed * kCrossWaveSpeedRatio * frame.seconds, kTwoPi));
    const bool parting = tuning.parting && frame.focusValid;
    const float centre = parting ? kPartingCentre : 0.0f;
    const float edge = parting ? kPartingEdge : 0.0f;
    const float* unit = frame.focusValid ? frame.focus : frame.camera;
    const float variance = Clamped(kBladeVariance, 0.0f, 1.0f);
    const float stillBase = GrassStillBase();
    const float rows[kGrassConstantCount][4] = {
        {frame.camera[0], frame.camera[1], frame.camera[2], crossPhase},
        {1.0f / std::max(kPartingConeHeight, kMinShape), 1.0f / std::max(kPartingRadius, kMinShape),
         kPartingMinHeight, kRepulsionEpsilon},
        {unit[0], unit[1], unit[2], lean},
        {edge - centre, centre, kPartingRadius, phase},
        {std::cos(heading) * amplitude, std::sin(heading) * amplitude, std::cos(heading) * waveNumber,
         std::sin(heading) * waveNumber},
        {std::cos(crossHeading) * crossAmplitude, std::sin(crossHeading) * crossAmplitude,
         std::cos(crossHeading) * crossWaveNumber, std::sin(crossHeading) * crossWaveNumber},
        {kBladeHashX, kBladeHashY, kBladeJitter, kSwayDistanceFade},
        {1.0f - variance * 0.5f, variance, -stillBase, 1.0f / (1.0f - stillBase)},
    };
    std::memcpy(out, rows, sizeof(rows));
}
