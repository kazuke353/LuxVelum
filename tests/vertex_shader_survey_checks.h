#pragma once

namespace vertex_shader_survey_checks
{
constexpr uint32_t kCommentTwoTokens = 0x0002FFFEu;
constexpr uint32_t kDclOneParameter = 0x0100001Fu;
constexpr uint32_t kAddThreeParameters = 0x03000002u;
constexpr uint32_t kParameterToken = 0x80000000u;
constexpr uint32_t kEndToken = 0x0000FFFFu;
constexpr uint32_t kVertexShader11Version = 0xFFFE0101u;

void CheckVertexShaderSurvey()
{
    const uint32_t sized[] = {kVertexShader30Version, kCommentTwoTokens, kEndToken, kEndToken, kDclOneParameter,
                              kParameterToken, kAddThreeParameters, kParameterToken, kParameterToken,
                              kParameterToken, kEndToken};
    const uint32_t sizedBytes = ShaderCodeBytes(sized, sizeof(sized) / sizeof(uint32_t));
    const uint32_t unterminated = ShaderCodeBytes(sized, 4);
    const uint32_t legacy[] = {kVertexShader11Version, kParameterToken, kEndToken};
    const uint32_t legacyBytes = ShaderCodeBytes(legacy, sizeof(legacy) / sizeof(uint32_t));
    std::printf("     shader bytes: vs_3_0 with a comment holding end tokens %u, cut short %u, vs_1_1 %u\n",
                sizedBytes, unterminated, legacyBytes);
    Check(sizedBytes == sizeof(sized) && unterminated == 0 && legacyBytes == sizeof(legacy),
          "a vertex shader's byte length runs to its end token, skipping comments and instruction parameters "
          "that hold the same value, and is 0 when the end token is missing");
    Check(OverlapsGrassConstants(10, 5) && OverlapsGrassConstants(21, 1) && !OverlapsGrassConstants(0, 14) &&
              !OverlapsGrassConstants(22, 4) && !OverlapsGrassConstants(14, 0),
          "a vertex constant write counts against the grass block c14..c21 only where its range touches it");
}
}
