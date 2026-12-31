#include "noise_volume.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
constexpr uint32_t kAuthoredNoiseCells = 5;
constexpr uint32_t kLatticeSeed = 0u;
constexpr float kByteCentre = 127.5f;
constexpr int kEdgeGradientCount = 12;
constexpr float kEdgeGradients[kEdgeGradientCount][3] = {
    {1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
    {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1},
};

BYTE DensityNoiseValue(UINT x, UINT y, UINT z)
{
    uint32_t value = x + kDensityNoiseSize * (y + kDensityNoiseSize * z);
    value = ((value ^ (value >> 7)) * 4051u + 12743u) & 0x7FFFu;
    value ^= value >> 9;
    value = (value * 109u + 583u) & 0x7FFFu;
    value ^= value >> 6;
    value = (value * 29317u + 9419u) & 0x7FFFu;
    value ^= value >> 7;
    return static_cast<BYTE>(value >> 7);
}

uint32_t LatticeHash(uint32_t x, uint32_t y, uint32_t z)
{
    uint32_t h = (x * 0x8DA6B343u) ^ (y * 0xD8163841u) ^ (z * 0xCB1AB31Fu) ^ kLatticeSeed;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

float QuinticFade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

class GradientLattice
{
public:
    explicit GradientLattice(uint32_t period) : m_period(period), m_gradients(period * period * period)
    {
        for (uint32_t z = 0; z < period; ++z)
            for (uint32_t y = 0; y < period; ++y)
                for (uint32_t x = 0; x < period; ++x)
                    m_gradients[x + period * (y + period * z)] =
                        kEdgeGradients[LatticeHash(x, y, z) % kEdgeGradientCount];
    }

    uint32_t Period() const { return m_period; }

    const float* const* Row(uint32_t y, uint32_t z) const
    {
        return &m_gradients[m_period * (y % m_period + m_period * (z % m_period))];
    }

private:
    uint32_t m_period;
    std::vector<const float*> m_gradients;
};

struct LatticeCoordinate
{
    uint32_t cell;
    uint32_t nextCell;
    float offset;
    float fade;
};

std::vector<LatticeCoordinate> TexelLatticeCoordinates(uint32_t period)
{
    std::vector<LatticeCoordinate> coordinates(kAuthoredNoiseSize);
    for (UINT texel = 0; texel < kAuthoredNoiseSize; ++texel)
    {
        const float position = (texel + 0.5f) / kAuthoredNoiseSize * period;
        const float floored = std::floor(position);
        const float offset = position - floored;
        const uint32_t cell = static_cast<uint32_t>(floored) % period;
        coordinates[texel] = {cell, (cell + 1) % period, offset, QuinticFade(offset)};
    }
    return coordinates;
}

struct RowGradientTerms
{
    float slope = 0.0f;
    float intercept = 0.0f;
};

void GradientNoiseRow(const GradientLattice& lattice, const std::vector<LatticeCoordinate>& coordinates, UINT y,
                      UINT z, float* row)
{
    const uint32_t period = lattice.Period();
    const LatticeCoordinate& along = coordinates[y];
    const LatticeCoordinate& across = coordinates[z];
    RowGradientTerms terms[kAuthoredNoiseCells];
    for (uint32_t corner = 0; corner < 4; ++corner)
    {
        const uint32_t stepY = corner & 1u;
        const uint32_t stepZ = corner >> 1;
        const float weight = (stepY ? along.fade : 1.0f - along.fade) * (stepZ ? across.fade : 1.0f - across.fade);
        const float offsetY = along.offset - static_cast<float>(stepY);
        const float offsetZ = across.offset - static_cast<float>(stepZ);
        const float* const* gradients = lattice.Row(along.cell + stepY, across.cell + stepZ);
        for (uint32_t x = 0; x < period; ++x)
        {
            const float* g = gradients[x];
            terms[x].slope += weight * g[0];
            terms[x].intercept += weight * (g[1] * offsetY + g[2] * offsetZ);
        }
    }
    for (UINT x = 0; x < kAuthoredNoiseSize; ++x)
    {
        const LatticeCoordinate& c = coordinates[x];
        const RowGradientTerms& left = terms[c.cell];
        const RowGradientTerms& right = terms[c.nextCell];
        const float leftValue = left.slope * c.offset + left.intercept;
        const float rightValue = right.slope * (c.offset - 1.0f) + right.intercept;
        row[x] = leftValue + (rightValue - leftValue) * c.fade;
    }
}

BYTE NearestByte(float nonNegative)
{
    return static_cast<BYTE>(std::clamp(static_cast<int>(nonNegative + 0.5f), 0, 255));
}

std::vector<BYTE> TileableGradientNoise()
{
    const GradientLattice lattice(kAuthoredNoiseCells);
    const std::vector<LatticeCoordinate> coordinates = TexelLatticeCoordinates(lattice.Period());
    std::vector<BYTE> texels(kAuthoredNoiseSize * kAuthoredNoiseSize * kAuthoredNoiseSize);
    float row[kAuthoredNoiseSize];
    for (UINT z = 0; z < kAuthoredNoiseSize; ++z)
        for (UINT y = 0; y < kAuthoredNoiseSize; ++y)
        {
            GradientNoiseRow(lattice, coordinates, y, z, row);
            for (UINT x = 0; x < kAuthoredNoiseSize; ++x)
                texels[x + kAuthoredNoiseSize * (y + kAuthoredNoiseSize * z)] =
                    NearestByte(kByteCentre + kByteCentre * row[x]);
        }
    return texels;
}

std::vector<BYTE> HalvedVolume(const std::vector<BYTE>& finer, UINT finerSize)
{
    const UINT size = finerSize / 2;
    std::vector<BYTE> texels(size * size * size);
    for (UINT z = 0; z < size; ++z)
        for (UINT y = 0; y < size; ++y)
            for (UINT x = 0; x < size; ++x)
            {
                float sum = 0.0f;
                for (UINT corner = 0; corner < 8; ++corner)
                    sum += finer[2 * x + (corner & 1u) +
                                 finerSize * (2 * y + ((corner >> 1) & 1u) + finerSize * (2 * z + (corner >> 2)))];
                texels[x + size * (y + size * z)] = NearestByte(sum / 8.0f);
            }
    return texels;
}

using MipChain = std::array<std::vector<BYTE>, kAuthoredNoiseMips>;

MipChain AuthoredNoiseMipChain()
{
    MipChain mips;
    mips[0] = TileableGradientNoise();
    for (UINT level = 1; level < kAuthoredNoiseMips; ++level)
        mips[level] = HalvedVolume(mips[level - 1], kAuthoredNoiseSize >> (level - 1));
    return mips;
}

const MipChain& AuthoredNoiseMips()
{
    static const MipChain mips = AuthoredNoiseMipChain();
    return mips;
}

bool CreateManagedVolume(IDirect3DDevice9* device, UINT size, UINT levels, D3DFORMAT format,
                         IDirect3DVolumeTexture9** texture)
{
    return SUCCEEDED(
        device->CreateVolumeTexture(size, size, size, levels, 0, format, D3DPOOL_MANAGED, texture, nullptr));
}

template <typename Texel>
bool FillVolumeLevel(IDirect3DVolumeTexture9* texture, UINT level, UINT size, Texel texel)
{
    D3DLOCKED_BOX locked = {};
    if (FAILED(texture->LockBox(level, &locked, nullptr, 0)))
        return false;
    for (UINT z = 0; z < size; ++z)
        for (UINT y = 0; y < size; ++y)
        {
            BYTE* row = static_cast<BYTE*>(locked.pBits) + z * locked.SlicePitch + y * locked.RowPitch;
            for (UINT x = 0; x < size; ++x)
                texel(row, x, y, z);
        }
    return SUCCEEDED(texture->UnlockBox(level));
}

void WriteGreyArgb(BYTE* row, UINT x, BYTE value)
{
    reinterpret_cast<DWORD*>(row)[x] = 0xFF000000u | (value * 0x00010101u);
}
}

bool CreateDensityNoise(IDirect3DDevice9* device, IDirect3DVolumeTexture9** output)
{
    if (!device || !output || *output)
        return false;
    IDirect3DVolumeTexture9* texture = nullptr;
    if (!CreateManagedVolume(device, kDensityNoiseSize, 1, D3DFMT_A8R8G8B8, &texture))
        return false;
    if (!FillVolumeLevel(texture, 0, kDensityNoiseSize,
                         [](BYTE* row, UINT x, UINT y, UINT z) { WriteGreyArgb(row, x, DensityNoiseValue(x, y, z)); }))
    {
        texture->Release();
        return false;
    }
    *output = texture;
    return true;
}

void PrepareAuthoredNoise()
{
    AuthoredNoiseMips();
}

BYTE AuthoredNoiseMipTexel(UINT level, UINT x, UINT y, UINT z)
{
    const UINT size = kAuthoredNoiseSize >> level;
    return AuthoredNoiseMips()[level][x % size + size * (y % size + size * (z % size))];
}

BYTE AuthoredNoiseTexel(UINT x, UINT y, UINT z)
{
    return AuthoredNoiseMipTexel(0, x, y, z);
}

bool CreateAuthoredNoise(IDirect3DDevice9* device, IDirect3DVolumeTexture9** output)
{
    if (!device || !output || *output)
        return false;
    IDirect3DVolumeTexture9* texture = nullptr;
    const bool compact =
        CreateManagedVolume(device, kAuthoredNoiseSize, kAuthoredNoiseMips, D3DFMT_L8, &texture);
    bool filled = compact || CreateManagedVolume(device, kAuthoredNoiseSize, kAuthoredNoiseMips, D3DFMT_A8R8G8B8,
                                                 &texture);
    for (UINT level = 0; filled && level < kAuthoredNoiseMips; ++level)
        filled = FillVolumeLevel(texture, level, kAuthoredNoiseSize >> level,
                                 [compact, level](BYTE* row, UINT x, UINT y, UINT z) {
                                     const BYTE value = AuthoredNoiseMipTexel(level, x, y, z);
                                     if (compact)
                                         row[x] = value;
                                     else
                                         WriteGreyArgb(row, x, value);
                                 });
    if (!filled)
    {
        if (texture)
            texture->Release();
        return false;
    }
    *output = texture;
    return true;
}
