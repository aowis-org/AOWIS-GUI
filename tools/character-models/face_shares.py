"""Shares of the facial bones of a Rocketbox avatar, for add_face.py.

blender -b -P face_shares.py -- avatar.fbx shares.npz
"""

import bpy, sys, numpy as np, json

src, out = sys.argv[-2:]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=src)
r = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
m = next(o for o in bpy.data.objects if o.type == 'MESH')
A = np.array([[-1.0, 0, 0], [0, 0, 1.0], [0, -1.0, 0]])
W = np.array(m.matrix_world)
d = m.data
g = {x.index: x.name for x in m.vertex_groups}
face = [b.name for b in r.data.bones if any(p.name == 'Bip01 Head' for p in b.parent_recursive)]
V = np.array([(W @ np.array([*v.co, 1]))[:3] for v in d.vertices]) @ A.T
S = np.zeros((len(V), len(face)))
for v in d.vertices:
    for e in v.groups:
        if g[e.group] in face:
            S[v.index, face.index(g[e.group])] = e.weight
d.calc_loop_triangles()
uv = d.uv_layers.active.data
T = [
    (t.material_index, [d.loops[l].vertex_index for l in t.loops], [(uv[l].uv[0], 1 - uv[l].uv[1]) for l in t.loops])
    for t in d.loop_triangles
]
np.savez(
    out,
    V=V,
    S=S,
    face=face,
    tri=np.array([t[1] for t in T]),
    uv=np.array([t[2] for t in T]),
    mat=np.array([t[0] for t in T]),
    mats=[s.name for s in m.material_slots],
    at=np.array([A @ np.array((r.matrix_world @ r.data.bones[b].matrix_local).translation) for b in face]),
)
