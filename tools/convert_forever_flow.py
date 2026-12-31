import argparse
import io
import os
import re
import struct
import sys
import zipfile

DESCRIPTION = "Pack the WoW Forever river flow maps, one BLP per ADT tile, into data/waterflow.bin."
CONTINENT_MAPS = {"Azeroth": 0, "Kalimdor": 1}
FLOW_NAME = re.compile(r"(?:.*/)?([A-Za-z]+)_(\d+)_(\d+)_flow\.blp$")

FILE_MAGIC = b"VWR1"
FORMAT_VERSION = 1
HEADER_FORMAT = "<4s5I"
TILE_FORMAT = "<iiiI32s"

TILE_SIDE = 256
BLOCK_SIDE = 16
BLOCKS_PER_SIDE = TILE_SIDE // BLOCK_SIDE
MAP_GRID_SIDE = 64
STILL = 128

BLP_MAGIC = b"BLP2"
BLP_RAW_BGRA = 3
BLP_HEADER_FORMAT = "<4sI4B2I16I16I"
BGRA_BYTES = 4
GREEN, RED = 1, 2


def flow_files(source):
    if zipfile.is_zipfile(source):
        with zipfile.ZipFile(source) as archive:
            for name in archive.namelist():
                if FLOW_NAME.match(name):
                    yield name, archive.read(name)
        return
    for folder, _, names in os.walk(source):
        for name in names:
            if FLOW_NAME.match(name):
                with open(os.path.join(folder, name), "rb") as handle:
                    yield name, handle.read()


def red_green(name, data):
    header = struct.unpack_from(BLP_HEADER_FORMAT, data)
    magic, _, encoding, _, _, _, width, height = header[:8]
    offset, size = header[8], header[24]
    if (magic != BLP_MAGIC or encoding != BLP_RAW_BGRA or (width, height) != (TILE_SIDE, TILE_SIDE)
            or size != TILE_SIDE * TILE_SIDE * BGRA_BYTES or offset + size > len(data)):
        raise SystemExit("%s is not a %d px raw BGRA8 BLP2" % (name, TILE_SIDE))
    texels = data[offset:offset + size]
    pairs = bytearray(2 * TILE_SIDE * TILE_SIDE)
    pairs[0::2] = texels[RED::BGRA_BYTES]
    pairs[1::2] = texels[GREEN::BGRA_BYTES]
    return pairs


def moving_blocks(pairs):
    still = bytes([STILL]) * (2 * BLOCK_SIDE * BLOCK_SIDE)
    presence = bytearray(BLOCKS_PER_SIDE * BLOCKS_PER_SIDE // 8)
    blocks = []
    for index in range(BLOCKS_PER_SIDE * BLOCKS_PER_SIDE):
        top, left = divmod(index, BLOCKS_PER_SIDE)
        rows = []
        for y in range(top * BLOCK_SIDE, (top + 1) * BLOCK_SIDE):
            start = 2 * (y * TILE_SIDE + left * BLOCK_SIDE)
            rows.append(bytes(pairs[start:start + 2 * BLOCK_SIDE]))
        block = b"".join(rows)
        if block != still:
            presence[index // 8] |= 1 << (index % 8)
            blocks.append(block)
    return bytes(presence), blocks


def convert(source):
    tiles = {}
    for name, data in flow_files(source):
        continent, x, y = FLOW_NAME.match(name).groups()
        if continent not in CONTINENT_MAPS:
            raise SystemExit("%s names an unknown continent" % name)
        key = (CONTINENT_MAPS[continent], int(x), int(y))
        if key in tiles or max(key[1:]) >= MAP_GRID_SIDE:
            raise SystemExit("%s repeats a tile or leaves the map grid" % name)
        tiles[key] = moving_blocks(red_green(name, data))
    if not tiles:
        raise SystemExit("%s holds no <continent>_<x>_<y>_flow.blp" % source)
    records, body = io.BytesIO(), io.BytesIO()
    first = 0
    for key in sorted(tiles):
        presence, blocks = tiles[key]
        records.write(struct.pack(TILE_FORMAT, *key, first, presence))
        body.write(b"".join(blocks))
        first += len(blocks)
    size = struct.calcsize(HEADER_FORMAT) + records.tell() + body.tell()
    header = struct.pack(HEADER_FORMAT, FILE_MAGIC, FORMAT_VERSION, size, len(tiles), first, BLOCK_SIDE)
    return header + records.getvalue() + body.getvalue(), len(tiles), first


def main():
    parser = argparse.ArgumentParser(description=DESCRIPTION)
    parser.add_argument("source", help="folder or zip archive with the <continent>_<x>_<y>_flow.blp files")
    parser.add_argument("output", help="output path, normally data/waterflow.bin")
    args = parser.parse_args()
    blob, tiles, blocks = convert(args.source)
    with open(args.output, "wb") as handle:
        handle.write(blob)
    print("%s: %d flow tiles, %d moving blocks, %d bytes" % (args.output, tiles, blocks, len(blob)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
