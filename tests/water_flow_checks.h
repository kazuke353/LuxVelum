#pragma once

namespace water_flow_checks
{
constexpr int kElwynnRiverTileX = 31;
constexpr int kElwynnRiverTileY = 50;
constexpr uint32_t kFlowBlockSide = 16;
constexpr uint32_t kFlowBlocksPerSide = kFlowTileTexels / kFlowBlockSide;
const float kElwynnRiver[3] = {-9683.0f, 450.0f, 60.0f};

struct FlowFileTile
{
    int32_t mapId;
    int32_t x;
    int32_t y;
    std::vector<uint32_t> blocks;
};

void AppendWord(std::vector<uint8_t>& bytes, uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<uint8_t>(value >> shift));
}

FlowTexel PatternTexel(uint32_t tile, uint32_t block, uint32_t texel)
{
    return {static_cast<uint8_t>(10 + tile * 40 + block % 7), static_cast<uint8_t>(texel % 251)};
}

std::vector<uint8_t> FlowFile(const std::vector<FlowFileTile>& tiles)
{
    constexpr uint32_t kBlockTexels = kFlowBlockSide * kFlowBlockSide;
    uint32_t blockCount = 0;
    for (const FlowFileTile& tile : tiles)
        blockCount += static_cast<uint32_t>(tile.blocks.size());
    std::vector<uint8_t> bytes = {'V', 'W', 'R', '1'};
    AppendWord(bytes, 1);
    AppendWord(bytes, static_cast<uint32_t>(24 + tiles.size() * 48 + blockCount * kBlockTexels * 2));
    AppendWord(bytes, static_cast<uint32_t>(tiles.size()));
    AppendWord(bytes, blockCount);
    AppendWord(bytes, kFlowBlockSide);
    uint32_t first = 0;
    for (const FlowFileTile& tile : tiles)
    {
        AppendWord(bytes, static_cast<uint32_t>(tile.mapId));
        AppendWord(bytes, static_cast<uint32_t>(tile.x));
        AppendWord(bytes, static_cast<uint32_t>(tile.y));
        AppendWord(bytes, first);
        uint8_t moving[32] = {};
        for (uint32_t block : tile.blocks)
            moving[block / 8] |= static_cast<uint8_t>(1u << (block % 8));
        bytes.insert(bytes.end(), std::begin(moving), std::end(moving));
        first += static_cast<uint32_t>(tile.blocks.size());
    }
    for (uint32_t t = 0; t < tiles.size(); ++t)
        for (uint32_t block : tiles[t].blocks)
            for (uint32_t i = 0; i < kBlockTexels; ++i)
            {
                const FlowTexel texel = PatternTexel(t, block, i);
                bytes.push_back(texel.red);
                bytes.push_back(texel.green);
            }
    return bytes;
}

bool TileHolds(const WaterFlowData& data, const FlowFileTile& tile, uint32_t tileIndex)
{
    constexpr size_t kPitch = kFlowTileTexels + 5;
    std::vector<FlowTexel> texels(kPitch * kFlowTileTexels);
    data.CopyTile(tile.mapId, tile.x, tile.y, texels.data(), kPitch);
    for (uint32_t y = 0; y < kFlowTileTexels; ++y)
        for (uint32_t x = 0; x < kFlowTileTexels; ++x)
        {
            const uint32_t block = y / kFlowBlockSide * kFlowBlocksPerSide + x / kFlowBlockSide;
            const bool moves = std::find(tile.blocks.begin(), tile.blocks.end(), block) != tile.blocks.end();
            const FlowTexel expected =
                moves ? PatternTexel(tileIndex, block, y % kFlowBlockSide * kFlowBlockSide + x % kFlowBlockSide)
                      : FlowTexel{kStillFlow, kStillFlow};
            const FlowTexel& texel = texels[y * kPitch + x];
            if (texel.red != expected.red || texel.green != expected.green)
                return false;
        }
    return true;
}

void CheckFlowFileRoundTrip()
{
    const std::vector<FlowFileTile> tiles = {{0, 31, 50, {0, 17, 255}}, {0, 32, 50, {}}, {1, 39, 30, {128, 129}}};
    const std::vector<uint8_t> bytes = FlowFile(tiles);
    WaterFlowData data;
    const bool loaded = data.LoadFromMemory(bytes.data(), bytes.size());
    bool exact = loaded && data.TileCount() == 3;
    for (uint32_t t = 0; exact && t < tiles.size(); ++t)
        exact = TileHolds(data, tiles[t], t);
    Check(exact && TileHolds(data, {1, 31, 50, {}}, 0),
          "river flow tiles unpack their moving blocks in place, and everything else, tiles without a map included, "
          "stays still");

    std::vector<uint8_t> truncated(bytes.begin(), bytes.end() - 2);
    std::vector<uint8_t> miscounted = bytes;
    miscounted[24 + 16] ^= 2;
    WaterFlowData rejected;
    Check(!rejected.LoadFromMemory(truncated.data(), truncated.size()) && !rejected.Loaded() &&
              !rejected.LoadFromMemory(miscounted.data(), miscounted.size()) && !rejected.Loaded() &&
              !rejected.LoadFromMemory(nullptr, 0) && !rejected.HasTile(0, 31, 50),
          "a truncated, inconsistent or empty river flow file is rejected whole and leaves the rivers still");
}

void CheckFlowWindowFollowsTheCamera()
{
    WaterFlowData data;
    const std::vector<uint8_t> bytes = FlowFile({{0, kElwynnRiverTileX, kElwynnRiverTileY, {5}}});
    const bool loaded = data.LoadFromMemory(bytes.data(), bytes.size());
    const FlowTilePlace river = FlowTileOf(kElwynnRiver);
    const float nextTileSouth[3] = {kElwynnRiver[0] - kAdtTileYards, kElwynnRiver[1], kElwynnRiver[2]};
    const float farAway[3] = {kElwynnRiver[0] - 4.0f * kAdtTileYards, kElwynnRiver[1], kElwynnRiver[2]};
    const FlowWindow here = data.WindowAround(0, kElwynnRiver);
    const FlowWindow south = data.WindowAround(0, nextTileSouth);
    std::printf("     Elwynn's river at (%.0f, %.0f) lies in tile %d_%d; window from %d_%d, one tile south from "
                "%d_%d\n",
                kElwynnRiver[0], kElwynnRiver[1], river.x, river.y, here.first.x, here.first.y, south.first.x,
                south.first.y);
    Check(loaded && river.x == kElwynnRiverTileX && river.y == kElwynnRiverTileY && here.anyFlow && south.anyFlow &&
              here.first.x == kElwynnRiverTileX - 1 && here.first.y == kElwynnRiverTileY - 1 &&
              south.first.y == here.first.y + 1 && !south.SamePlace(here) &&
              !data.WindowAround(0, farAway).anyFlow && !data.WindowAround(1, kElwynnRiver).anyFlow,
          "the flow window holds the camera's map tile and its eight neighbours, by the tile numbers of the client's "
          "ADT files, and knows when none of them flows");
}

void CheckShippedFlowRunsDownstream(const std::string& flowPath)
{
    WaterFlowData data;
    const bool loaded = data.Load(flowPath);
    std::vector<FlowTexel> texels(static_cast<size_t>(kFlowTileTexels) * kFlowTileTexels);
    data.CopyTile(1, 39, 30, texels.data(), kFlowTileTexels);
    long long southward = 0;
    long long moving = 0;
    for (const FlowTexel& texel : texels)
    {
        southward += texel.green - kStillFlow;
        moving += texel.red != kStillFlow || texel.green != kStillFlow;
    }
    const double meanSouthward = moving ? static_cast<double>(southward) / moving / kStillFlow : 0.0;
    std::printf("     shipped river flow: %d tiles; the Southfury in tile 39_30 runs south by %.3f over %lld texels\n",
                data.TileCount(), meanSouthward, moving);
    Check(loaded && data.TileCount() == 142 && moving > 5000 && meanSouthward > 0.05,
          "the shipped waterflow.bin holds the flow maps of both old continents, and the Southfury runs south");
}

void CheckWaterFlow(const std::string& waterDataPath)
{
    CheckFlowFileRoundTrip();
    CheckFlowWindowFollowsTheCamera();
    CheckShippedFlowRunsDownstream(waterDataPath.substr(0, waterDataPath.find_last_of("\\/") + 1) + "waterflow.bin");
}
}
