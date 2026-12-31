"""Measures how thin the skin of a figure is, so that light shines through ears and fingers.

Rays go inwards from every point of the skin until they leave the body again. The mean of
exp(-thickness / 10 mm) goes into the red of the roughness images, whose alpha is the share
of skin, and the materials get "thinnessInRoughnessRed" (see fs_globe_vehicle.sc in Render).
Takes any GLB with "skinInRoughnessAlpha".

    pip install numpy pillow scipy embreex
    python3 tools/character-models/bake_thinness.py <in.glb> <out.glb>
"""
import io
import json
import struct
import sys
from pathlib import Path

import numpy as np
from embreex import rtcore_scene
from embreex.mesh_construction import TriangleMesh
from PIL import Image
from scipy.ndimage import distance_transform_edt, gaussian_filter

SCALE = .010      # metres at which 1/e is left
RAYS = 32
REACH = .045      # thicker is dark
GAP = .0015       # between pieces that belong together
LARGEST = 1024    # pixels at which it is measured

raw = Path(sys.argv[1]).read_bytes()
size = struct.unpack('<I', raw[12:16])[0]
document = json.loads(raw[20:20 + size])
binary = raw[28 + size:]
views = [binary[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']] for v in document['bufferViews']]


def values(index):
    entry = document['accessors'][index]
    kind = np.dtype({5126: '<f4', 5121: 'u1', 5123: '<u2', 5125: '<u4'}[entry['componentType']])
    width = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[entry['type']]
    return np.frombuffer(views[entry['bufferView']], kind, entry['count'] * width, entry.get('byteOffset', 0)).reshape(-1, width)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def on_sheet(triangles, uv, width, height, *fields):
    """The fields at the middle of each pixel."""
    out = [np.zeros((height, width, f.shape[1]), np.float32) for f in fields]
    mask = np.zeros((height, width), bool)
    places = uv * [width, height] - .5
    for t in triangles:
        a, b, c = places[t]
        low = np.floor(np.minimum(np.minimum(a, b), c)).astype(int).clip(0)
        high = np.ceil(np.maximum(np.maximum(a, b), c)).astype(int).clip(max=[width - 1, height - 1])
        area = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
        if abs(area) < 1e-9:
            continue
        x, y = np.meshgrid(np.arange(low[0], high[0] + 1), np.arange(low[1], high[1] + 1))
        k = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / area
        l = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / area
        inside = (k >= -.3) & (l >= -.3) & (k + l <= 1.3)
        y, x, k, l = y[inside], x[inside], k[inside, None].clip(0, 1), l[inside, None].clip(0, 1)
        mask[y, x] = True
        for o, f in zip(out, fields):
            o[y, x] = k * f[t[0]] + l * f[t[1]] + (1 - k - l) * f[t[2]]
    return mask, out


skins = []
for index, material in enumerate(document['materials']):
    if not material.get('extras', {}).get('skinInRoughnessAlpha'):
        continue
    for primitive in document['meshes'][0]['primitives']:
        if primitive['material'] == index:
            a = primitive['attributes']
            skins.append((material, values(primitive['indices']).reshape(-1, 3).astype(np.int64), values(a['POSITION']),
                          unit(values(a['NORMAL']).astype(float)), values(a['TEXCOORD_0']).astype(float)))
corners = np.concatenate([p[t] for _, t, p, _, _ in skins]).astype(np.float32)
outwards = np.concatenate([n[t].sum(axis=1) for _, t, _, n, _ in skins])
scene = rtcore_scene.EmbreeScene()
TriangleMesh(scene, corners)


def next_hit(start, way):
    """Distance to the next surface and whether the ray leaves the body there."""
    found = scene.run(start.astype(np.float32), way.astype(np.float32), output=1)
    hit = found['primID'] >= 0
    distance = np.where(hit, found['tfar'], np.inf)
    return distance, (outwards[np.maximum(found['primID'], 0)] * way).sum(axis=1) > 0


def thinness(place, normal):
    helper = np.where(abs(normal[:, :1]) < .9, [[1., 0, 0]], [[0, 1., 0]])
    side = unit(np.cross(normal, helper))
    up = np.cross(normal, side)
    total = np.zeros(len(place))
    for i in range(RAYS):
        out = np.sqrt((i + .5) / RAYS) * .75
        turn = i * 2.39996
        way = -normal * np.sqrt(1 - out * out) + (side * np.cos(turn) + up * np.sin(turn)) * out
        gone = np.full(len(place), 1e-4)
        thick = np.zeros(len(place))
        layers = np.ones(len(place), int)  # of skin around the ray; pieces of a figure overlap
        for _ in range(8):
            distance, leaves = next_hit(place + way * gone[:, None], way)
            # Out in the open, or into a wide gap such as that behind an ear.
            goes_on = (gone + distance < REACH) & ((layers > 0) | (distance < GAP))
            thick = np.where(layers > 0, thick + np.where(goes_on, distance, 1.0), thick)
            layers = np.where(goes_on, np.maximum(layers + np.where(leaves, -1, 1), 0), 0)
            gone = np.where(goes_on, gone + distance + 1e-5, 1.0)
        total += np.exp(-thick / SCALE)
    return total / RAYS


added = {}
for material, triangles, place, normal, uv in skins:
    slot = material['pbrMetallicRoughness']['metallicRoughnessTexture']['index']
    image = document['images'][document['textures'][slot]['source']]
    picture = Image.open(io.BytesIO(views[image['bufferView']])).convert('RGBA')
    share = min(1, LARGEST / max(picture.size))
    width, height = round(picture.width * share), round(picture.height * share)
    mask, (p, n) = on_sheet(triangles, uv, width, height, place, normal)
    sheet = np.zeros((height, width), np.float32)
    sheet[mask] = thinness(p[mask].astype(float), unit(n[mask].astype(float)))
    near = distance_transform_edt(~mask, return_distances=False, return_indices=True)
    sheet = gaussian_filter(sheet[near[0], near[1]], 1.0)
    pixels = np.array(picture)
    pixels[..., 0] = np.asarray(Image.fromarray(sheet).resize(picture.size, Image.BICUBIC)).clip(0, 1) * 255 + .5
    stream = io.BytesIO()
    Image.fromarray(pixels).save(stream, 'PNG', optimize=True)
    added[image['bufferView']] = stream.getvalue()
    material['extras']['thinnessInRoughnessRed'] = True
    print(material.get('name'), 'thinner than 5 mm: %.1f %%' % (100 * (sheet[mask] > np.exp(-.5)).mean()))

binary = bytearray()
for index, entry in enumerate(document['bufferViews']):
    data = added.get(index, views[index])
    binary.extend(b'\0' * (-len(binary) % 4))
    entry['byteOffset'], entry['byteLength'] = len(binary), len(data)
    binary.extend(data)
binary.extend(b'\0' * (-len(binary) % 4))
document['buffers'] = [{'byteLength': len(binary)}]
text = json.dumps(document, separators=(',', ':')).encode()
text += b' ' * (-len(text) % 4)
Path(sys.argv[2]).write_bytes(struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(binary)) + struct.pack('<I4s', len(text), b'JSON')
                              + text + struct.pack('<I4s', len(binary), b'BIN\0') + bytes(binary))
