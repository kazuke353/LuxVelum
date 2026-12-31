#pragma once

#include <cstdint>

struct IDirect3DVertexShader9;

constexpr uint32_t kVertexShader20Version = 0xFFFE0200u;
constexpr uint32_t kVertexShader30Version = 0xFFFE0300u;
constexpr unsigned kGrassConstantFirst = 14;
constexpr unsigned kGrassConstantLast = 21;
constexpr uint32_t kMaxSurveyedShaderTokens = 1u << 16;

uint32_t ShaderCodeBytes(const uint32_t* code, uint32_t maxTokens);
bool OverlapsGrassConstants(unsigned start, unsigned count);

void SurveyCreatedVertexShader(const uint32_t* code, IDirect3DVertexShader9* shader);
void SurveyBoundVertexShader(IDirect3DVertexShader9* shader);
void SurveyVertexConstants(unsigned start, unsigned count);
