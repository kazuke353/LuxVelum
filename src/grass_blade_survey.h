#pragma once

#include <cstdint>
#include <vector>

#include <d3d9.h>

constexpr float kGrassBladeMinHeight = 0.05f;
constexpr float kGrassJoinedCorner = 0.001f;
constexpr float kSolidBoundaryEdgeShare = 0.25f;
constexpr float kSolidFilledShare = 0.05f;
constexpr float kSolidOpenBaseShare = 0.1f;
constexpr float kStillClutterSolidShare = 0.01f;
constexpr int kGrassWeightMapSize = 256;
constexpr DWORD kGrassWeightSampler = D3DVERTEXTEXTURESAMPLER0;

struct GrassBladeVertex
{
    float x;
    float y;
    float z;
    float u;
    float v;
};

struct GrassWeightMap
{
    std::vector<float> weightSums;
    std::vector<uint32_t> weighings;
    unsigned blades = 0;
    unsigned solids = 0;
    unsigned vertices = 0;
    float tallest = 0.0f;
};

struct GrassVertexRange
{
    uint32_t first = 0;
    uint32_t count = 0;
};

struct GrassBladeHeights
{
    std::vector<float> weights;
    unsigned blades = 0;
    unsigned solids = 0;
    float tallest = 0.0f;
};

GrassVertexRange RebasedGrassIndices(std::vector<uint32_t>& indices);
DWORD GrassSurveyLockFlags(DWORD usage);
GrassWeightMap EmptyGrassWeightMap();
GrassBladeHeights GrassBladeWeights(const std::vector<GrassBladeVertex>& vertices,
                                    const std::vector<uint32_t>& triangleIndices);
void AddBladesToWeightMap(const std::vector<GrassBladeVertex>& vertices, const std::vector<uint32_t>& triangleIndices,
                          GrassWeightMap& map);
bool HoldsStillClutter(const GrassWeightMap& map);
std::vector<float> GrassWeightTexels(const GrassWeightMap& map);
float GrassWeightTexelAt(const std::vector<float>& texels, float u, float v);
bool VertexTexturesUsable(IDirect3DDevice9* dev, UINT adapter, D3DDEVTYPE deviceType);
IDirect3DTexture9* GrassWeightTextureForDraw(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT baseVertex,
                                             UINT startIndex, UINT primitives);
void ReleaseGrassWeightTextures(const IDirect3DDevice9* dev);
void StartGrassSurveyFrame(bool onGlueScreens);
void NoteGrassDrawnWithoutIndices(const char* call);
