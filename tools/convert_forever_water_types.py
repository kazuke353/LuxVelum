import argparse
import glob
import os
import re
import struct

from convert_forever_water import (ALPHA, BGRA_BYTES, BLUE, CHANNEL_MAX, GREEN, MASK_FORMAT, RED, blp_levels,
                                   fitted_tint, linearised)

DESCRIPTION = ("Replace the liquid presets and FFT tiles of data/waterdata.bin with the rows of WoW Forever's water "
               "type bake, add its further foam textures, and write its per-chunk water types to data/watertypes.bin.")
ROWS_SOURCE = "PbrWaterTypeBake.cpp"
CHUNKS_SOURCE = "PbrChunkRows.cpp"

GENERIC_LIQUIDS = (1240, 1288, 1250, 1290)
KIT_FOAM_MASKS = 6
FOAM_TEXTURE_NAME = re.compile(r"slice(\d+)_fdid(\d+)\.blp$")
BLP_SIZE_OFFSET = 12
SINGLE_COLOUR_ERROR = 0.25
MASK_SLOTS = 6
PRESET_TILES = 4
MAX_TILES = 12
NO_INDEX = -1

ROW_VALUES = 58
ABSORPTION = slice(0, 4)
SCATTERING_INTENSITIES = slice(4, 8)
SCATTERING_TOP = slice(8, 12)
SCATTERING_BOTTOM = slice(12, 16)
DEPTH_FADE_FOAM = slice(16, 20)
SHORE_FOAM = slice(20, 24)
WAVE_FOAM = slice(24, 26)
WAVE_FOAM_SCALING = slice(28, 31)
RAPIDS_FOAM = slice(32, 35)
ROUGHNESS_AND_REFLECTION = slice(40, 43)
FOAM_MASKS = slice(52, 58)
SHORE_AND_DEPTH = slice(3, 5)

WATER_MAGIC = b"VWD1"
WATER_HEADER = "<4s13I"
PRESET_FORMAT = "<I40f4i6i"
TILE_FORMAT = "<I10f"
HEADER_PRESETS = 3
HEADER_TILES = 6
HEADER_MASKS = 9
HEADER_MIP_DATA = 12

TYPES_MAGIC = b"VWT1"
TYPES_VERSION = 1
TYPES_HEADER = "<4s3I"
TYPES_RECORD = "<2I"

NUMBER = re.compile(r"-?\d+(?:\.\d+)?(?:e-?\d+)?")


def braced(source, name):
    start = source.index("{", source.index(name))
    return source[start:source.index("};", start)]


def integers(text):
    return [int(value, 0) for value in re.findall(r"0x[0-9a-f]+|-?\d+", text)]


def labelled_rows(text):
    return {int(liquid): [float(value) for value in NUMBER.findall(row)]
            for liquid, row in re.findall(r"/\* id (\d+) \*/ \{(.*)\},", text)}


def read(folder, name):
    with open(os.path.join(folder, name), encoding="utf-8") as handle:
        return handle.read()


def fft_tiles(source):
    records = re.findall(r"\{ (\d+), \{(.*?)\} \}", braced(source, "kFftTiles["))
    return {int(tile): [float(value) for value in NUMBER.findall(values)] for tile, values in records}


def chunk_liquids(folder, liquids):
    source = read(folder, CHUNKS_SOURCE)
    keys = integers(braced(source, "kKeys["))
    after_keys = source[source.index("kKeys["):]
    after_keys = after_keys[after_keys.index("};") + 2:]
    rows = integers(re.search(r"\w+\[%d\] = (\{.*?)\};" % len(keys), after_keys, re.S).group(1))
    if len(rows) != len(keys) or keys != sorted(set(keys)):
        raise SystemExit("the chunk keys and rows do not pair up")
    return [(key, liquids[row]) for key, row in zip(keys, rows) if row != NO_INDEX]


def used_tiles(liquids, tile_links):
    ordered = []
    for liquid in liquids:
        for tile in tile_links[liquid]:
            if tile and int(tile) not in ordered:
                ordered.append(int(tile))
    if len(ordered) > MAX_TILES:
        raise SystemExit("the water types use %d FFT tiles, more than %d" % (len(ordered), MAX_TILES))
    return ordered


def pack_preset(liquid, rows, tile_links, tile_order):
    row = rows[liquid]
    if len(row) != ROW_VALUES:
        raise SystemExit("water type %d has %d values, not %d" % (liquid, len(row), ROW_VALUES))
    tiles = [tile_order.index(int(tile)) if tile else NO_INDEX for tile in tile_links[liquid]]
    return struct.pack(PRESET_FORMAT, liquid, *row[ABSORPTION], *row[SCATTERING_INTENSITIES], *row[SCATTERING_TOP],
                       *row[SCATTERING_BOTTOM], *row[DEPTH_FADE_FOAM], *row[SHORE_FOAM], *row[WAVE_FOAM], 0.0, 0.0,
                       *row[WAVE_FOAM_SCALING], 0.0, *row[RAPIDS_FOAM], 0.0, *row[ROUGHNESS_AND_REFLECTION], 0.0,
                       *tiles, *(int(mask) for mask in row[FOAM_MASKS]))


def pack_tile(tile, values):
    size, amplitude, alignment, wind, *rates = values
    return struct.pack(TILE_FORMAT, tile, size, amplitude, wind, alignment, *rates)


def needs_its_own_colours(texels, low, high):
    covered = error = colour = 0.0
    for start in range(0, len(texels), BGRA_BYTES):
        coverage = texels[start + ALPHA] / CHANNEL_MAX
        for channel, dark, bright in zip((RED, GREEN, BLUE), low, high):
            value = linearised(texels[start + channel])
            colour += coverage * value
            error += coverage * (dark + (bright - dark) * coverage - value) ** 2
            covered += coverage
    return (error / covered) ** 0.5 > SINGLE_COLOUR_ERROR * colour / covered


def foam_textures(folder):
    textures = {}
    for path in glob.glob(os.path.join(folder, "*.blp")):
        name = FOAM_TEXTURE_NAME.search(os.path.basename(path))
        if name:
            with open(path, "rb") as handle:
                textures[int(name.group(1))] = (int(name.group(2)), handle.read())
    expected = list(range(KIT_FOAM_MASKS, KIT_FOAM_MASKS + len(textures)))
    if not textures or sorted(textures) != expected:
        raise SystemExit("the foam textures do not continue the kit's six")
    return [textures[index] for index in expected]


def coloured_masks(rows, liquids):
    return {int(mask) for liquid in liquids for mask in rows[liquid][FOAM_MASKS][SHORE_AND_DEPTH]}


def pack_mask(file_data_id, data, may_keep_colours, mip_offset):
    width, height = struct.unpack_from("<2I", data, BLP_SIZE_OFFSET)
    side, levels = blp_levels(file_data_id, data, {"width": width, "height": height})
    low, high = fitted_tint(levels[0])
    coloured = may_keep_colours and needs_its_own_colours(levels[0], low, high)
    chain = b"".join(level if coloured else level[ALPHA::BGRA_BYTES] for level in levels)
    print("foam texture %d: %d px, %s" % (file_data_id, side, "own colours" if coloured else "one tint"))
    return struct.pack(MASK_FORMAT, file_data_id, side, len(levels), *low, *high, mip_offset, len(chain)), chain


def kit_masks(water, header):
    if header[0] != WATER_MAGIC or header[HEADER_MASKS + 1] < KIT_FOAM_MASKS:
        raise SystemExit("the water data does not hold the kit's six foam masks")
    start = header[HEADER_MASKS]
    records = water[start:start + KIT_FOAM_MASKS * struct.calcsize(MASK_FORMAT)]
    *_, last_offset, last_size = struct.unpack_from(MASK_FORMAT, records, len(records) - struct.calcsize(MASK_FORMAT))
    mips = header[HEADER_MIP_DATA]
    return records, water[mips:mips + last_offset + last_size]


def with_presets(water, presets, tiles, textures, coloured):
    header = list(struct.unpack_from(WATER_HEADER, water))
    masks, mips = kit_masks(water, header)
    for index, (file_data_id, data) in enumerate(textures, KIT_FOAM_MASKS):
        record, chain = pack_mask(file_data_id, data, index in coloured, len(mips))
        masks += record
        mips += chain
    header[HEADER_MASKS + 1] = KIT_FOAM_MASKS + len(textures)
    header[HEADER_MIP_DATA + 1] = len(mips)
    header[HEADER_PRESETS:HEADER_PRESETS + 2] = [struct.calcsize(WATER_HEADER), len(presets)]
    header[HEADER_TILES] = header[HEADER_PRESETS] + sum(map(len, presets))
    header[HEADER_TILES + 1] = len(tiles)
    header[HEADER_MASKS] = header[HEADER_TILES] + sum(map(len, tiles))
    header[HEADER_MIP_DATA] = header[HEADER_MASKS] + len(masks)
    header[2] = header[HEADER_MIP_DATA] + len(mips)
    return struct.pack(WATER_HEADER, *header) + b"".join(presets) + b"".join(tiles) + masks + mips


def main():
    parser = argparse.ArgumentParser(description=DESCRIPTION)
    parser.add_argument("bake", help="folder with %s and %s" % (ROWS_SOURCE, CHUNKS_SOURCE))
    parser.add_argument("foam", help="folder with the foam textures slice<index>_fdid<id>.blp after the kit's six")
    parser.add_argument("water_data", help="waterdata.bin, whose six kit foam masks are kept")
    parser.add_argument("water_types", help="watertypes.bin to write")
    arguments = parser.parse_args()

    source = read(arguments.bake, ROWS_SOURCE)
    liquids = integers(braced(source, "kTypeIds["))
    rows = labelled_rows(braced(source, "kRows["))
    tile_links = labelled_rows(braced(source, "kFftTileIds["))
    chunks = chunk_liquids(arguments.bake, liquids)
    regional = sorted({liquid for _, liquid in chunks} - set(GENERIC_LIQUIDS))
    chosen = list(GENERIC_LIQUIDS) + regional
    tile_order = used_tiles(chosen, tile_links)
    tile_rows = fft_tiles(source)
    textures = foam_textures(arguments.foam)
    if max(max(rows[liquid][FOAM_MASKS]) for liquid in chosen) >= KIT_FOAM_MASKS + len(textures):
        raise SystemExit("a water type uses a foam texture that is not at hand")

    with open(arguments.water_data, "rb") as handle:
        water = handle.read()
    water = with_presets(water, [pack_preset(liquid, rows, tile_links, tile_order) for liquid in chosen],
                         [pack_tile(tile, tile_rows[tile]) for tile in tile_order], textures,
                         coloured_masks(rows, chosen))
    records = b"".join(struct.pack(TYPES_RECORD, key, liquid) for key, liquid in chunks)
    types = struct.pack(TYPES_HEADER, TYPES_MAGIC, TYPES_VERSION, struct.calcsize(TYPES_HEADER) + len(records),
                        len(chunks)) + records
    with open(arguments.water_data, "wb") as handle:
        handle.write(water)
    with open(arguments.water_types, "wb") as handle:
        handle.write(types)
    print("%d presets, %d FFT tiles, %d chunks" % (len(chosen), len(tile_order), len(chunks)))
    print("presets %s" % chosen)
    print("tiles %s" % tile_order)


if __name__ == "__main__":
    main()
