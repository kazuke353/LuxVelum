#include "grass_blade_survey.h"

#include "grass_wind.h"
#include "log.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace
{
constexpr size_t kMaxWeighedGrassTextures = 256;
constexpr size_t kSurveyedGrassDraws = 8;
constexpr unsigned kGrassSurveysPerFrame = 1;
constexpr UINT kDeclarationCapacity = MAXD3DDECLLENGTH + 1;
constexpr unsigned kHalfExponentBias = 15;
constexpr unsigned kFloatExponentBias = 127;

struct VertexElement
{
    bool found = false;
    WORD stream = 0;
    WORD offset = 0;
    BYTE type = 0;
    BYTE usageIndex = 0;
};

struct WeighedTexture
{
    GrassWeightMap map = EmptyGrassWeightMap();
    IDirect3DTexture9* texture = nullptr;
    std::set<std::pair<INT, UINT>> surveyedDraws;
};

struct GrassSurveyState
{
    std::unordered_map<const void*, WeighedTexture> weighed;
    IDirect3DTexture9* stock = nullptr;
    const IDirect3DDevice9* owner = nullptr;
    unsigned surveysThisFrame = 0;
    bool onGlueScreens = false;
    bool unindexedNoted = false;
    bool declarationLogged = false;
};

GrassSurveyState& State()
{
    static GrassSurveyState state;
    return state;
}

template <typename T>
struct Held
{
    T* p = nullptr;
    ~Held()
    {
        if (p)
            p->Release();
    }
};

bool CopyLocked(void* destination, const void* source, size_t bytes)
{
    __try
    {
        std::memcpy(destination, source, bytes);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

VertexElement FindElement(IDirect3DVertexDeclaration9* declaration, BYTE usage);

std::string DeclarationText(IDirect3DVertexDeclaration9* declaration)
{
    D3DVERTEXELEMENT9 elements[kDeclarationCapacity] = {};
    UINT count = kDeclarationCapacity;
    if (!declaration || FAILED(declaration->GetDeclaration(elements, &count)))
        return "unreadable";
    std::string text;
    char element[64];
    for (UINT i = 0; i < count && elements[i].Stream != 0xFF; ++i)
    {
        std::snprintf(element, sizeof(element), "%sstream %u offset %u type %u usage %u index %u", i ? ", " : "",
                      elements[i].Stream, elements[i].Offset, elements[i].Type, elements[i].Usage,
                      elements[i].UsageIndex);
        text += element;
    }
    return text;
}

VertexElement BladeTexcoordElement(IDirect3DVertexDeclaration9* declaration)
{
    const GrassBladeInput input = GrassShaderBladeInput();
    D3DVERTEXELEMENT9 elements[kDeclarationCapacity] = {};
    UINT count = kDeclarationCapacity;
    if (input.found && declaration && SUCCEEDED(declaration->GetDeclaration(elements, &count)))
        for (UINT i = 0; i < count && elements[i].Stream != 0xFF; ++i)
            if (elements[i].Usage == input.usage && elements[i].UsageIndex == input.usageIndex)
                return {true, elements[i].Stream, elements[i].Offset, elements[i].Type, elements[i].UsageIndex};
    return FindElement(declaration, D3DDECLUSAGE_TEXCOORD);
}

VertexElement FindElement(IDirect3DVertexDeclaration9* declaration, BYTE usage)
{
    D3DVERTEXELEMENT9 elements[kDeclarationCapacity] = {};
    UINT count = kDeclarationCapacity;
    VertexElement found;
    if (!declaration || FAILED(declaration->GetDeclaration(elements, &count)))
        return found;
    for (UINT i = 0; i < count && elements[i].Stream != 0xFF; ++i)
        if (elements[i].Usage == usage && (!found.found || elements[i].UsageIndex < found.usageIndex))
            found = {true, elements[i].Stream, elements[i].Offset, elements[i].Type, elements[i].UsageIndex};
    return found;
}

float HalfToFloat(uint16_t half)
{
    const uint32_t sign = (half >> 15) & 1u;
    const uint32_t exponent = (half >> 10) & 0x1Fu;
    const uint32_t mantissa = half & 0x3FFu;
    if (exponent == 0)
        return (sign ? -1.0f : 1.0f) * std::ldexp(static_cast<float>(mantissa), -24);
    const uint32_t bits = (sign << 31) | ((exponent - kHalfExponentBias + kFloatExponentBias) << 23) | (mantissa << 13);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool ReadComponent(const unsigned char* vertex, BYTE type, int component, float& value)
{
    switch (type)
    {
    case D3DDECLTYPE_FLOAT2:
    case D3DDECLTYPE_FLOAT3:
    case D3DDECLTYPE_FLOAT4:
        std::memcpy(&value, vertex + component * sizeof(float), sizeof(float));
        return true;
    case D3DDECLTYPE_FLOAT16_2:
    case D3DDECLTYPE_FLOAT16_4:
    {
        uint16_t half = 0;
        std::memcpy(&half, vertex + component * sizeof(uint16_t), sizeof(half));
        value = HalfToFloat(half);
        return true;
    }
    default:
        return false;
    }
}

bool ReadIndices(IDirect3DDevice9* dev, INT baseVertex, UINT startIndex, UINT count, std::vector<uint32_t>& indices)
{
    Held<IDirect3DIndexBuffer9> buffer;
    D3DINDEXBUFFER_DESC desc = {};
    if (FAILED(dev->GetIndices(&buffer.p)) || !buffer.p || FAILED(buffer.p->GetDesc(&desc)))
        return false;
    const UINT size = desc.Format == D3DFMT_INDEX32 ? 4 : 2;
    void* locked = nullptr;
    if (FAILED(buffer.p->Lock(startIndex * size, count * size, &locked, GrassSurveyLockFlags(desc.Usage))) ||
        !locked)
        return false;
    std::vector<unsigned char> raw(static_cast<size_t>(count) * size);
    const bool copied = CopyLocked(raw.data(), locked, raw.size());
    buffer.p->Unlock();
    if (!copied)
        return false;
    indices.resize(count);
    for (UINT i = 0; i < count; ++i)
    {
        uint32_t index = 0;
        std::memcpy(&index, raw.data() + static_cast<size_t>(i) * size, size);
        indices[i] = static_cast<uint32_t>(static_cast<INT>(index) + baseVertex);
    }
    return true;
}

bool ReadBlades(IDirect3DVertexBuffer9* buffer, UINT streamOffset, UINT stride, const VertexElement& position,
                const VertexElement& texcoord, uint32_t vertexCount, std::vector<GrassBladeVertex>& vertices)
{
    D3DVERTEXBUFFER_DESC desc = {};
    if (FAILED(buffer->GetDesc(&desc)) || streamOffset >= desc.Size ||
        vertexCount > (desc.Size - streamOffset) / stride)
        return false;
    void* locked = nullptr;
    const UINT bytes = vertexCount * stride;
    if (FAILED(buffer->Lock(streamOffset, bytes, &locked, GrassSurveyLockFlags(desc.Usage))) || !locked)
        return false;
    std::vector<unsigned char> raw(bytes);
    const bool copied = CopyLocked(raw.data(), locked, raw.size());
    buffer->Unlock();
    if (!copied)
        return false;
    vertices.resize(vertexCount);
    for (uint32_t i = 0; i < vertexCount; ++i)
    {
        const unsigned char* vertex = raw.data() + static_cast<size_t>(i) * stride;
        GrassBladeVertex& blade = vertices[i];
        if (!ReadComponent(vertex + position.offset, position.type, 0, blade.x) ||
            !ReadComponent(vertex + position.offset, position.type, 1, blade.y) ||
            !ReadComponent(vertex + position.offset, position.type, 2, blade.z) ||
            !ReadComponent(vertex + texcoord.offset, texcoord.type, 0, blade.u) ||
            !ReadComponent(vertex + texcoord.offset, texcoord.type, 1, blade.v))
            return false;
    }
    return true;
}

bool ReadUsedBlades(IDirect3DVertexBuffer9* buffer, UINT streamOffset, UINT stride, const VertexElement& position,
                    const VertexElement& texcoord, std::vector<uint32_t>& indices,
                    std::vector<GrassBladeVertex>& vertices)
{
    const GrassVertexRange range = RebasedGrassIndices(indices);
    const uint64_t offset = static_cast<uint64_t>(streamOffset) + static_cast<uint64_t>(range.first) * stride;
    if (offset > UINT_MAX)
        return false;
    return ReadBlades(buffer, static_cast<UINT>(offset), stride, position, texcoord, range.count, vertices);
}

void TextureSize(IDirect3DBaseTexture9* texture, UINT& width, UINT& height)
{
    D3DSURFACE_DESC desc = {};
    width = height = 0;
    if (texture && texture->GetType() == D3DRTYPE_TEXTURE &&
        SUCCEEDED(static_cast<IDirect3DTexture9*>(texture)->GetLevelDesc(0, &desc)))
    {
        width = desc.Width;
        height = desc.Height;
    }
}


uint32_t Root(std::vector<uint32_t>& parents, uint32_t i)
{
    while (parents[i] != i)
    {
        parents[i] = parents[parents[i]];
        i = parents[i];
    }
    return i;
}

void Join(std::vector<uint32_t>& parents, uint32_t a, uint32_t b)
{
    a = Root(parents, a);
    b = Root(parents, b);
    if (a != b)
        parents[std::max(a, b)] = std::min(a, b);
}

using Corner = std::tuple<long long, long long, long long>;

Corner CornerOf(const GrassBladeVertex& vertex)
{
    const auto snapped = [](float value) { return std::llround(value / kGrassJoinedCorner); };
    return {snapped(vertex.x), snapped(vertex.y), snapped(vertex.z)};
}

std::vector<uint32_t> BladeOfEachVertex(const std::vector<GrassBladeVertex>& vertices,
                                        const std::vector<uint32_t>& triangleIndices, std::vector<bool>& used)
{
    std::vector<uint32_t> parents(vertices.size());
    std::iota(parents.begin(), parents.end(), 0u);
    used.assign(vertices.size(), false);
    for (size_t t = 0; t + 2 < triangleIndices.size(); t += 3)
    {
        const uint32_t a = triangleIndices[t];
        const uint32_t b = triangleIndices[t + 1];
        const uint32_t c = triangleIndices[t + 2];
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size())
            continue;
        used[a] = used[b] = used[c] = true;
        Join(parents, a, b);
        Join(parents, a, c);
    }
    std::map<Corner, uint32_t> corners;
    for (uint32_t i = 0; i < vertices.size(); ++i)
        if (used[i])
        {
            const auto placed = corners.emplace(CornerOf(vertices[i]), i);
            if (!placed.second)
                Join(parents, i, placed.first->second);
        }
    for (uint32_t i = 0; i < vertices.size(); ++i)
        parents[i] = Root(parents, i);
    return parents;
}

struct EdgeUses
{
    uint32_t blade = 0;
    unsigned triangles = 0;
    float highestZ = -FLT_MAX;
};

struct BladeShape
{
    unsigned edges = 0;
    unsigned openEdges = 0;
    double volume = 0.0;
    float low[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
    float high[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
};

std::vector<uint32_t> CornerOfEachVertex(const std::vector<GrassBladeVertex>& vertices, const std::vector<bool>& used)
{
    std::vector<uint32_t> corner(vertices.size(), 0u);
    std::map<Corner, uint32_t> corners;
    for (uint32_t i = 0; i < vertices.size(); ++i)
        if (used[i])
            corner[i] = corners.emplace(CornerOf(vertices[i]), static_cast<uint32_t>(corners.size())).first->second;
    return corner;
}

uint64_t EdgeKey(uint32_t a, uint32_t b)
{
    return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

double SignedTetrahedronVolume(const GrassBladeVertex& a, const GrassBladeVertex& b, const GrassBladeVertex& c,
                               const float* origin)
{
    const double ax = a.x - origin[0], ay = a.y - origin[1], az = a.z - origin[2];
    const double bx = b.x - origin[0], by = b.y - origin[1], bz = b.z - origin[2];
    const double cx = c.x - origin[0], cy = c.y - origin[1], cz = c.z - origin[2];
    return (ax * (by * cz - bz * cy) - ay * (bx * cz - bz * cx) + az * (bx * cy - by * cx)) / 6.0;
}

std::unordered_map<uint32_t, BladeShape> ShapeOfEachBlade(const std::vector<GrassBladeVertex>& vertices,
                                                          const std::vector<uint32_t>& triangleIndices,
                                                          const std::vector<uint32_t>& blade,
                                                          const std::vector<bool>& used)
{
    std::unordered_map<uint32_t, BladeShape> shapes;
    for (uint32_t i = 0; i < vertices.size(); ++i)
        if (used[i])
        {
            BladeShape& shape = shapes[blade[i]];
            const float position[3] = {vertices[i].x, vertices[i].y, vertices[i].z};
            for (int axis = 0; axis < 3; ++axis)
            {
                shape.low[axis] = std::min(shape.low[axis], position[axis]);
                shape.high[axis] = std::max(shape.high[axis], position[axis]);
            }
        }
    const std::vector<uint32_t> corner = CornerOfEachVertex(vertices, used);
    std::unordered_map<uint64_t, EdgeUses> edgeUses;
    for (size_t t = 0; t + 2 < triangleIndices.size(); t += 3)
    {
        const uint32_t a = triangleIndices[t];
        const uint32_t b = triangleIndices[t + 1];
        const uint32_t c = triangleIndices[t + 2];
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size())
            continue;
        BladeShape& shape = shapes[blade[a]];
        shape.volume += SignedTetrahedronVolume(vertices[a], vertices[b], vertices[c], shape.low);
        for (const auto& edge : {std::make_pair(a, b), std::make_pair(b, c), std::make_pair(c, a)})
            if (corner[edge.first] != corner[edge.second])
            {
                EdgeUses& uses = edgeUses[EdgeKey(corner[edge.first], corner[edge.second])];
                uses.blade = blade[a];
                ++uses.triangles;
                uses.highestZ = std::max({uses.highestZ, vertices[edge.first].z, vertices[edge.second].z});
            }
    }
    for (const auto& edge : edgeUses)
    {
        BladeShape& shape = shapes[edge.second.blade];
        const float baseTop = shape.low[2] + kSolidOpenBaseShare * (shape.high[2] - shape.low[2]);
        ++shape.edges;
        if (edge.second.triangles == 1 && edge.second.highestZ > baseTop)
            ++shape.openEdges;
    }
    return shapes;
}

bool IsSolid(const BladeShape& shape)
{
    const double box = static_cast<double>(shape.high[0] - shape.low[0]) * (shape.high[1] - shape.low[1]) *
                       (shape.high[2] - shape.low[2]);
    return shape.edges > 0 && shape.openEdges < kSolidBoundaryEdgeShare * shape.edges && box > 0.0 &&
           std::fabs(shape.volume) > kSolidFilledShare * box;
}

double MillisecondsSince(const LARGE_INTEGER& start)
{
    LARGE_INTEGER now = {};
    LARGE_INTEGER frequency = {};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart ? 1000.0 * static_cast<double>(now.QuadPart - start.QuadPart) /
                                    static_cast<double>(frequency.QuadPart)
                              : 0.0;
}

int TexelIndex(float coordinate)
{
    const float wrapped = coordinate - std::floor(coordinate);
    return std::clamp(static_cast<int>(wrapped * kGrassWeightMapSize), 0, kGrassWeightMapSize - 1);
}

size_t TexelOf(float u, float v)
{
    return static_cast<size_t>(TexelIndex(v)) * kGrassWeightMapSize + static_cast<size_t>(TexelIndex(u));
}

float StockTexelWeight(int row)
{
    const float v = (static_cast<float>(row) + 0.5f) / static_cast<float>(kGrassWeightMapSize);
    return std::sqrt(GrassSwayWeightAt(v));
}

float NeighbourWeight(const GrassWeightMap& map, int row, int column, bool& found)
{
    float sum = 0.0f;
    uint32_t count = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int r = (row + dy + kGrassWeightMapSize) % kGrassWeightMapSize;
            const int c = (column + dx + kGrassWeightMapSize) % kGrassWeightMapSize;
            const size_t texel = static_cast<size_t>(r) * kGrassWeightMapSize + static_cast<size_t>(c);
            if (map.weighings[texel])
            {
                sum += map.weightSums[texel] / static_cast<float>(map.weighings[texel]);
                ++count;
            }
        }
    found = count > 0;
    return found ? sum / static_cast<float>(count) : 0.0f;
}

unsigned WeighedTexels(const GrassWeightMap& map)
{
    return static_cast<unsigned>(
        std::count_if(map.weighings.begin(), map.weighings.end(), [](uint32_t count) { return count > 0; }));
}

bool UploadTexels(IDirect3DTexture9* texture, const std::vector<float>& texels)
{
    D3DLOCKED_RECT locked = {};
    if (!texture || FAILED(texture->LockRect(0, &locked, nullptr, 0)) || !locked.pBits)
        return false;
    for (int row = 0; row < kGrassWeightMapSize; ++row)
        std::memcpy(static_cast<unsigned char*>(locked.pBits) + static_cast<size_t>(row) * locked.Pitch,
                    texels.data() + static_cast<size_t>(row) * kGrassWeightMapSize,
                    kGrassWeightMapSize * sizeof(float));
    texture->UnlockRect(0);
    return true;
}

IDirect3DTexture9* CreatedWeightTexture(IDirect3DDevice9* dev, const GrassWeightMap& map)
{
    IDirect3DTexture9* texture = nullptr;
    if (FAILED(dev->CreateTexture(kGrassWeightMapSize, kGrassWeightMapSize, 1, 0, D3DFMT_R32F, D3DPOOL_MANAGED,
                                  &texture, nullptr)) ||
        !UploadTexels(texture, GrassWeightTexels(map)))
    {
        if (texture)
            texture->Release();
        VF_LOG_INFO("grass blades: no %dx%d R32F weight map could be made; that grass sways by its stock texcoord",
                    kGrassWeightMapSize, kGrassWeightMapSize);
        return nullptr;
    }
    return texture;
}

IDirect3DTexture9* StockTexture(IDirect3DDevice9* dev)
{
    GrassSurveyState& state = State();
    if (!state.stock)
        state.stock = CreatedWeightTexture(dev, EmptyGrassWeightMap());
    return state.stock;
}

void ForgetWeighedTextures(GrassSurveyState& state)
{
    for (auto& weighed : state.weighed)
        if (weighed.second.texture)
            weighed.second.texture->Release();
    state.weighed.clear();
}

void ForgetWeightTextures(GrassSurveyState& state)
{
    ForgetWeighedTextures(state);
    if (state.stock)
        state.stock->Release();
    state.stock = nullptr;
    state.owner = nullptr;
}

void HandWeightTexturesTo(const IDirect3DDevice9* dev, GrassSurveyState& state)
{
    if (state.owner == dev)
        return;
    if (state.owner)
        VF_LOG_INFO("grass blades: %zu weight maps of the replaced device forgotten", state.weighed.size());
    ForgetWeightTextures(state);
    state.owner = dev;
}

bool SurveyDraw(IDirect3DDevice9* dev, IDirect3DBaseTexture9* texture, D3DPRIMITIVETYPE type, INT baseVertex,
                UINT startIndex, UINT primitives, WeighedTexture& weighed)
{
    GrassSurveyState& state = State();
    LARGE_INTEGER started = {};
    QueryPerformanceCounter(&started);
    Held<IDirect3DVertexDeclaration9> declaration;
    dev->GetVertexDeclaration(&declaration.p);
    const VertexElement position = FindElement(declaration.p, D3DDECLUSAGE_POSITION);
    const VertexElement texcoord = BladeTexcoordElement(declaration.p);
    if (!state.declarationLogged)
    {
        state.declarationLogged = true;
        VF_LOG_INFO("grass blades: vertex declaration %s", DeclarationText(declaration.p).c_str());
    }
    Held<IDirect3DVertexBuffer9> buffer;
    UINT streamOffset = 0;
    UINT stride = 0;
    const bool bound = position.found && texcoord.found && position.stream == texcoord.stream &&
                       SUCCEEDED(dev->GetStreamSource(position.stream, &buffer.p, &streamOffset, &stride)) && buffer.p;
    std::vector<uint32_t> indices;
    std::vector<GrassBladeVertex> vertices;
    const bool drawn = bound && type == D3DPT_TRIANGLELIST && stride > 0;
    const bool indexed = drawn && ReadIndices(dev, baseVertex, startIndex, primitives * 3, indices) && !indices.empty();
    const bool read =
        indexed && ReadUsedBlades(buffer.p, streamOffset, stride, position, texcoord, indices, vertices);
    UINT width = 0;
    UINT height = 0;
    TextureSize(texture, width, height);
    if (!read)
    {
        VF_LOG_INFO("grass blades: texture %p %ux%u, primitive type %u, position type %u, texcoord%u type %u: its %s "
                    "not readable; those blades keep the weights they have",
                    static_cast<void*>(texture), width, height, static_cast<unsigned>(type),
                    static_cast<unsigned>(position.type), static_cast<unsigned>(texcoord.usageIndex),
                    static_cast<unsigned>(texcoord.type),
                    !drawn ? "draw is" : !indexed ? "indices are" : "vertices are");
        return false;
    }
    const GrassBladeHeights heights = GrassBladeWeights(vertices, indices);
    AddBladesToWeightMap(vertices, indices, weighed.map);
    VF_LOG_INFO("grass blades: texture %p %ux%u, draw %zu of at most %zu: %zu triangles in %u blades, %u of them "
                "solid and kept still, tallest %.2f yd; its weight map holds %u texels from %u vertices%s; read and "
                "weighed in %.2f ms",
                static_cast<void*>(texture), width, height, weighed.surveyedDraws.size(), kSurveyedGrassDraws,
                indices.size() / 3, heights.blades, heights.solids, heights.tallest, WeighedTexels(weighed.map),
                weighed.map.vertices,
                HoldsStillClutter(weighed.map) ? ", and as it holds solids the whole texture stays still" : "",
                MillisecondsSince(started));
    return true;
}
}

GrassVertexRange RebasedGrassIndices(std::vector<uint32_t>& indices)
{
    if (indices.empty())
        return {};
    const auto range = std::minmax_element(indices.begin(), indices.end());
    const GrassVertexRange used = {*range.first, *range.second - *range.first + 1};
    for (uint32_t& index : indices)
        index -= used.first;
    return used;
}

DWORD GrassSurveyLockFlags(DWORD usage)
{
    return D3DLOCK_READONLY | ((usage & D3DUSAGE_DYNAMIC) ? D3DLOCK_NOOVERWRITE : 0u);
}

GrassWeightMap EmptyGrassWeightMap()
{
    GrassWeightMap map;
    map.weightSums.assign(static_cast<size_t>(kGrassWeightMapSize) * kGrassWeightMapSize, 0.0f);
    map.weighings.assign(map.weightSums.size(), 0u);
    return map;
}

GrassBladeHeights GrassBladeWeights(const std::vector<GrassBladeVertex>& vertices,
                                    const std::vector<uint32_t>& triangleIndices)
{
    std::vector<bool> used;
    const std::vector<uint32_t> blade = BladeOfEachVertex(vertices, triangleIndices, used);
    std::unordered_map<uint32_t, std::pair<float, float>> spans;
    for (uint32_t i = 0; i < vertices.size(); ++i)
        if (used[i])
        {
            const auto placed = spans.emplace(blade[i], std::make_pair(vertices[i].z, vertices[i].z));
            placed.first->second.first = std::min(placed.first->second.first, vertices[i].z);
            placed.first->second.second = std::max(placed.first->second.second, vertices[i].z);
        }
    const std::unordered_map<uint32_t, BladeShape> shapes = ShapeOfEachBlade(vertices, triangleIndices, blade, used);
    GrassBladeHeights heights;
    heights.weights.assign(vertices.size(), 0.0f);
    heights.blades = static_cast<unsigned>(spans.size());
    for (const auto& shape : shapes)
        heights.solids += IsSolid(shape.second) ? 1u : 0u;
    const float still = GrassStillBase();
    for (const auto& span : spans)
        heights.tallest = std::max(heights.tallest, span.second.second - span.second.first);
    for (uint32_t i = 0; i < vertices.size(); ++i)
    {
        if (!used[i])
            continue;
        const std::pair<float, float>& span = spans[blade[i]];
        const float tall = span.second - span.first;
        const bool sways = tall >= kGrassBladeMinHeight && !IsSolid(shapes.at(blade[i]));
        const float above = sways ? (vertices[i].z - span.first) / tall : 0.0f;
        heights.weights[i] = std::clamp((above - still) / (1.0f - still), 0.0f, 1.0f);
    }
    return heights;
}

void AddBladesToWeightMap(const std::vector<GrassBladeVertex>& vertices, const std::vector<uint32_t>& triangleIndices,
                          GrassWeightMap& map)
{
    const GrassBladeHeights heights = GrassBladeWeights(vertices, triangleIndices);
    std::vector<bool> counted(vertices.size(), false);
    for (uint32_t index : triangleIndices)
    {
        if (index >= vertices.size() || counted[index])
            continue;
        counted[index] = true;
        const size_t texel = TexelOf(vertices[index].u, vertices[index].v);
        map.weightSums[texel] += heights.weights[index];
        ++map.weighings[texel];
        ++map.vertices;
    }
    map.blades += heights.blades;
    map.solids += heights.solids;
    map.tallest = std::max(map.tallest, heights.tallest);
}

bool HoldsStillClutter(const GrassWeightMap& map)
{
    return map.solids > 0 && map.solids >= kStillClutterSolidShare * map.blades;
}

std::vector<float> GrassWeightTexels(const GrassWeightMap& map)
{
    std::vector<float> texels(map.weightSums.size(), 0.0f);
    if (HoldsStillClutter(map))
        return texels;
    for (int row = 0; row < kGrassWeightMapSize; ++row)
        for (int column = 0; column < kGrassWeightMapSize; ++column)
        {
            const size_t texel = static_cast<size_t>(row) * kGrassWeightMapSize + static_cast<size_t>(column);
            bool found = false;
            if (map.weighings[texel])
                texels[texel] = map.weightSums[texel] / static_cast<float>(map.weighings[texel]);
            else
            {
                const float neighbour = NeighbourWeight(map, row, column, found);
                texels[texel] = found ? neighbour : StockTexelWeight(row);
            }
        }
    return texels;
}

float GrassWeightTexelAt(const std::vector<float>& texels, float u, float v)
{
    const size_t texel = TexelOf(u, v);
    return texel < texels.size() ? texels[texel] : 0.0f;
}

bool VertexTexturesUsable(IDirect3DDevice9* dev, UINT adapter, D3DDEVTYPE deviceType)
{
    Held<IDirect3D9> d3d;
    D3DDISPLAYMODE mode = {};
    if (!dev || FAILED(dev->GetDirect3D(&d3d.p)) || !d3d.p)
        return false;
    const D3DFORMAT adapterFormat =
        SUCCEEDED(d3d.p->GetAdapterDisplayMode(adapter, &mode)) && mode.Format != D3DFMT_UNKNOWN ? mode.Format
                                                                                                  : D3DFMT_X8R8G8B8;
    return SUCCEEDED(d3d.p->CheckDeviceFormat(adapter, deviceType, adapterFormat, D3DUSAGE_QUERY_VERTEXTEXTURE,
                                              D3DRTYPE_TEXTURE, D3DFMT_R32F));
}

IDirect3DTexture9* GrassWeightTextureForDraw(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT baseVertex,
                                             UINT startIndex, UINT primitives)
{
    if (!dev)
        return nullptr;
    GrassSurveyState& state = State();
    HandWeightTexturesTo(dev, state);
    Held<IDirect3DBaseTexture9> texture;
    if (FAILED(dev->GetTexture(0, &texture.p)) || !texture.p)
        return StockTexture(dev);
    auto found = state.weighed.find(texture.p);
    if (found == state.weighed.end())
    {
        if (state.weighed.size() >= kMaxWeighedGrassTextures)
            return StockTexture(dev);
        found = state.weighed.emplace(texture.p, WeighedTexture{}).first;
    }
    WeighedTexture& weighed = found->second;
    const bool surveyed = state.surveysThisFrame < kGrassSurveysPerFrame &&
                          weighed.surveyedDraws.size() < kSurveyedGrassDraws &&
                          weighed.surveyedDraws.insert({baseVertex, startIndex}).second;
    if (surveyed)
        ++state.surveysThisFrame;
    if (surveyed && SurveyDraw(dev, texture.p, type, baseVertex, startIndex, primitives, weighed))
    {
        if (!weighed.texture)
            weighed.texture = CreatedWeightTexture(dev, weighed.map);
        else
            UploadTexels(weighed.texture, GrassWeightTexels(weighed.map));
    }
    return weighed.texture ? weighed.texture : StockTexture(dev);
}


void ReleaseGrassWeightTextures(const IDirect3DDevice9* dev)
{
    GrassSurveyState& state = State();
    if (state.owner == dev)
        ForgetWeightTextures(state);
}

void StartGrassSurveyFrame(bool onGlueScreens)
{
    GrassSurveyState& state = State();
    state.surveysThisFrame = 0;
    if (onGlueScreens && !state.onGlueScreens && !state.weighed.empty())
    {
        VF_LOG_INFO("grass blades: %zu weight maps forgotten on a loading screen, since the grass textures load anew",
                    state.weighed.size());
        ForgetWeighedTextures(state);
    }
    state.onGlueScreens = onGlueScreens;
}

void NoteGrassDrawnWithoutIndices(const char* call)
{
    GrassSurveyState& state = State();
    if (state.unindexedNoted)
        return;
    state.unindexedNoted = true;
    VF_LOG_INFO("grass blades: grass drawn with %s, which the blade survey does not read", call);
}
