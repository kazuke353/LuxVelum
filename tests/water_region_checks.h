#pragma once

namespace water_region_checks
{
constexpr uint32_t kLargeLake = 1325;
constexpr uint32_t kGreenSwamp = 1297;
constexpr uint32_t kBrownSwamp = 1313;
constexpr uint32_t kFeralas = 1337;
constexpr size_t kRegionHeaderBytes = 16;

struct KnownWater
{
    int mapId;
    float position[3];
    uint32_t foreverLiquidId;
};

const KnownWater kKnownWater[] = {
    {0, {-5083.0f, -3250.0f, 0.0f}, kLargeLake},   {0, {-10383.0f, -3950.0f, 0.0f}, kGreenSwamp},
    {1, {-3683.0f, -2883.0f, 0.0f}, kBrownSwamp},  {1, {-4483.0f, 150.0f, 0.0f}, kFeralas},
    {1, {7683.0f, -2683.0f, 0.0f}, kForeverGenericLake},
};

void AppendWord(std::vector<uint8_t>& bytes, uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<uint8_t>(value >> shift));
}

std::vector<uint8_t> RegionFile(const std::vector<std::pair<uint32_t, uint32_t>>& records)
{
    std::vector<uint8_t> bytes = {'V', 'W', 'T', '1'};
    AppendWord(bytes, 1);
    AppendWord(bytes, static_cast<uint32_t>(kRegionHeaderBytes + records.size() * 8));
    AppendWord(bytes, static_cast<uint32_t>(records.size()));
    for (const auto& record : records)
    {
        AppendWord(bytes, record.first);
        AppendWord(bytes, record.second);
    }
    return bytes;
}

bool RegionsRejected(const std::vector<uint8_t>& bytes)
{
    WaterRegions regions;
    return !regions.LoadFromMemory(bytes.data(), bytes.size()) && !regions.Loaded();
}

void CheckMalformedRegionFiles()
{
    const std::vector<uint8_t> valid = RegionFile({{0x000665CF, kLargeLake}, {0x00166747, kFeralas}});
    WaterRegions regions;
    Check(regions.LoadFromMemory(valid.data(), valid.size()) && regions.ChunkCount() == 2 &&
              regions.ChunksOf(0).size() == 1 && regions.ChunksOf(1).size() == 1 && regions.ChunksOf(530).empty(),
          "a water region file keeps each map's chunks apart");
    std::vector<uint8_t> truncated(valid.begin(), valid.end() - 1);
    std::vector<uint8_t> newer = valid;
    ++newer[4];
    Check(RegionsRejected({}) && RegionsRejected(truncated) && RegionsRejected(newer) &&
              RegionsRejected(RegionFile({})) &&
              RegionsRejected(RegionFile({{0x00166747, kFeralas}, {0x000665CF, kLargeLake}})),
          "an empty, truncated, newer or unsorted water region file is rejected whole");
}

void CheckChunkPlaces(const WaterRegions& regions)
{
    bool consistent = true;
    for (int mapId : {0, 1})
        for (const WaterRegionChunk& chunk : regions.ChunksOf(mapId))
        {
            float centre[3] = {};
            MapChunkCentre(chunk, centre);
            const MapChunkPlace place = MapChunkOf(centre);
            consistent = consistent && place.column == chunk.column && place.row == chunk.row &&
                         regions.LiquidAt(mapId, centre) == chunk.foreverLiquidId;
        }
    const float offTheMap[3] = {40000.0f, 0.0f, 0.0f};
    Check(consistent && regions.LiquidAt(0, offTheMap) == 0 && regions.LiquidAt(530, kKnownWater[0].position) == 0,
          "every regional chunk is found again at its centre, and places without one name no water type");
}

void CheckKnownWater(const WaterRegions& regions)
{
    bool known = true;
    for (const KnownWater& water : kKnownWater)
    {
        const uint32_t found = regions.LiquidAt(water.mapId, water.position);
        std::printf("     map %d (%.0f, %.0f): water type %u\n", water.mapId, water.position[0], water.position[1],
                    found);
        known = known && found == water.foreverLiquidId;
    }
    Check(known,
          "Loch Modan, the Swamp of Sorrows, Dustwallow Marsh, Feralas and Moonglade have Forever's water types");
}

void CheckEveryRegionHasAPreset(const WaterRegions& regions, const WaterData& data)
{
    bool resolved = data.Loaded();
    for (int mapId : {0, 1})
        for (const WaterRegionChunk& chunk : regions.ChunksOf(mapId))
            resolved = resolved && data.PresetIndexOf(chunk.foreverLiquidId) >= 0;
    Check(resolved && data.PresetIndexOf(0) == kWaterNoIndex,
          "every regional water type has its preset in the water data");
}

void CheckWaterRegions(const std::string& waterDataPath)
{
    CheckMalformedRegionFiles();
    WaterRegions regions;
    WaterData data;
    const std::string folder = waterDataPath.substr(0, waterDataPath.find_last_of("\\/") + 1);
    Check(regions.Load(folder + "watertypes.bin") && regions.ChunkCount() == 10890,
          "the shipped watertypes.bin holds the water types of both old continents");
    data.Load(waterDataPath);
    CheckChunkPlaces(regions);
    CheckKnownWater(regions);
    CheckEveryRegionHasAPreset(regions, data);
}
}
