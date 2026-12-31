#include "vertex_shader_survey.h"

#include "log.h"

#include <windows.h>

#include <set>
#include <unordered_map>
#include <utility>

namespace
{
constexpr uint32_t kEndToken = 0x0000FFFFu;
constexpr uint32_t kCommentOpcode = 0xFFFEu;
constexpr uint32_t kOpcodeMask = 0xFFFFu;
constexpr unsigned kCommentLengthShift = 16;
constexpr uint32_t kCommentLengthMask = 0x7FFFu;
constexpr unsigned kInstructionLengthShift = 24;
constexpr uint32_t kInstructionLengthMask = 0x0Fu;
constexpr uint32_t kMajorVersionShift = 8;
constexpr uint32_t kVersionByteMask = 0xFFu;
constexpr uint32_t kSizedInstructionsMajor = 2;
constexpr size_t kMaxConstantReports = 8;

struct Survey
{
    std::unordered_map<IDirect3DVertexShader9*, uint32_t> bytes;
    std::set<std::pair<uint32_t, uint32_t>> reportedShapes;
    std::set<uint32_t> reportedConstantWriters;
    IDirect3DVertexShader9* bound = nullptr;
};

Survey& TheSurvey()
{
    static Survey survey;
    return survey;
}
}

uint32_t ShaderCodeBytes(const uint32_t* code, uint32_t maxTokens)
{
    if (!code || maxTokens == 0)
        return 0;
    const bool sized = ((code[0] >> kMajorVersionShift) & kVersionByteMask) >= kSizedInstructionsMajor;
    uint32_t at = 1;
    while (at < maxTokens)
    {
        const uint32_t token = code[at];
        if (token == kEndToken)
            return (at + 1) * sizeof(uint32_t);
        if ((token & kOpcodeMask) == kCommentOpcode)
            at += 1 + ((token >> kCommentLengthShift) & kCommentLengthMask);
        else if (sized)
            at += 1 + ((token >> kInstructionLengthShift) & kInstructionLengthMask);
        else
            ++at;
    }
    return 0;
}

bool OverlapsGrassConstants(unsigned start, unsigned count)
{
    return count > 0 && start <= kGrassConstantLast && start + count - 1 >= kGrassConstantFirst;
}

void SurveyCreatedVertexShader(const uint32_t* code, IDirect3DVertexShader9* shader)
{
    if (!code)
        return;
    Survey& survey = TheSurvey();
    const uint32_t bytes = ShaderCodeBytes(code, kMaxSurveyedShaderTokens);
    if (shader)
        survey.bytes[shader] = bytes;
    if (!survey.reportedShapes.insert({code[0], bytes}).second)
        return;
    VF_LOG_INFO("vertex shader created: vs_%u_%u, %u bytes", (code[0] >> kMajorVersionShift) & kVersionByteMask,
                code[0] & kVersionByteMask, bytes);
}

void SurveyBoundVertexShader(IDirect3DVertexShader9* shader)
{
    TheSurvey().bound = shader;
}

void SurveyVertexConstants(unsigned start, unsigned count)
{
    if (!OverlapsGrassConstants(start, count))
        return;
    Survey& survey = TheSurvey();
    const auto found = survey.bytes.find(survey.bound);
    const uint32_t bytes = found == survey.bytes.end() ? 0 : found->second;
    if (survey.reportedConstantWriters.size() >= kMaxConstantReports ||
        !survey.reportedConstantWriters.insert(bytes).second)
        return;
    VF_LOG_INFO("vertex constants c%u..c%u written by the client while a %u-byte vertex shader is bound", start,
                start + count - 1, bytes);
}
