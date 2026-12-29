#!/usr/bin/env python3
"""Convert the generated motorcycle GLB to the AOWIS vehicle convention.

Only the original scene roots and optional material properties are changed;
all binary mesh geometry and the independently transformable nodes are
retained. AOWIS's vehicle renderer maps GLB (right, up, forward) to ENU
(right, forward, up), swapping axes. The new scene root maps the generator's
(+X forward, +Y up, +Z rider right) into that convention without mirroring
the bike in the rendered world. Convert the smoked screen to alpha blend
since the existing model shader does not implement glTF transmission.
"""
import argparse
import json
from pathlib import Path
import struct

def adapt(data):
    magic, version, length = struct.unpack_from("<4sII", data)
    if magic != b"glTF" or version != 2 or length != len(data):
        raise ValueError("Invalid GLB header")
    chunks = {}
    offset = 12
    while offset < length:
        size, kind = struct.unpack_from("<I4s", data, offset)
        offset += 8
        if size % 4 or size > length - offset or kind in chunks:
            raise ValueError("Invalid GLB chunk")
        chunks[kind] = data[offset:offset+size]
        offset += size
    doc = json.loads(chunks[b"JSON"])
    bin_data = chunks[b"BIN\0"]
    if doc.get("extensionsRequired"):
        raise ValueError("Required glTF extensions are not supported")
    if len(doc["scenes"]) != 1 or len(doc["scenes"][0]["nodes"]) != 1:
        raise ValueError("Expected a single motorcycle scene root")
    scene = doc["scenes"][0]
    root = doc["nodes"][scene["nodes"][0]]
    if not root.get("name", "").startswith("00 CHASSIS"):
        raise ValueError("Input must be unconverted generator output")
    root_index = len(doc["nodes"])
    doc["nodes"].append({
        "name": "motorbike",
        "matrix": [0,0,1,0, 0,1,0,0, 1,0,0,0, 0,0,0,1],
        "children": scene["nodes"],
    })
    scene["nodes"] = [root_index]
    windscreen_count = 0
    for material in doc["materials"]:
        ext = material.get("extensions", {})
        if "KHR_materials_transmission" in ext:
            if not material["name"].startswith("17 Windscreen"):
                raise ValueError("Unexpected transmissive material")
            material["alphaMode"] = "BLEND"
            material["pbrMetallicRoughness"]["baseColorFactor"][3] = 0.32
            material["doubleSided"] = True
            windscreen_count += 1
        # Both exported optional PBR extensions are ignored by the current
        # model shader. Keep its actual base colour and standard alpha mode.
        if set(ext) - {"KHR_materials_transmission", "KHR_materials_clearcoat"}:
            raise ValueError("Unexpected material extension")
        material.pop("extensions", None)
    if windscreen_count != 1:
        raise ValueError("Expected exactly one transparent windscreen")
    doc.pop("extensionsUsed", None)
    doc.pop("extensionsRequired", None)
    payload = json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    payload += b" " * (-len(payload) % 4)
    return (struct.pack("<4sII", b"glTF", 2, 28 + len(payload) + len(bin_data))
            + struct.pack("<I4s", len(payload), b"JSON") + payload
            + struct.pack("<I4s", len(bin_data), b"BIN\0") + bin_data)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(adapt(args.input.read_bytes()))
