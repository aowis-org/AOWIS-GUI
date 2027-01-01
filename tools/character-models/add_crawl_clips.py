"""Adds the clips "crawl" (hands and knees) and "prone" (flat on the ground) to a figure.

Takes any GLB with the joint names of explorer.glb. The motion is fitted to the
figure's own limbs: hands, knees and feet stay where they are planted, the body
rests on the ground, and the poses follow each other at even steps of the way
covered, because Render drives the clips by distance. README.md names the sources.

    python3 add_crawl_clips.py --cmu 133_01.bvh --mesh2motion crawl-rm.glb in.glb out.glb
"""

import argparse, json, math, struct

import numpy as np
import scipy.ndimage as nd

CT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def read(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20 : 20 + n])
    o = 20 + n
    m = struct.unpack('<I', b[o : o + 4])[0]
    return j, b[o + 8 : o + 8 + m]


def acc(j, B, i):
    a = j['accessors'][i]
    v = j['bufferViews'][a['bufferView']]
    c = NC[a['type']]
    t = np.dtype(CT[a['componentType']])
    s = v.get('byteStride') or c * t.itemsize
    o = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    if s == c * t.itemsize:
        return np.frombuffer(B, t, a['count'] * c, o).reshape(a['count'], c)
    return np.stack([np.frombuffer(B, t, c, o + k * s) for k in range(a['count'])])


def q2m(q):
    x, y, z, w = np.moveaxis(np.asarray(q, float), -1, 0)
    return np.stack(
        [
            np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
            np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
            np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1),
        ],
        -2,
    )


def m2q(m):
    m = np.asarray(m, float)
    t = np.trace(m, axis1=-2, axis2=-1)
    K = np.zeros(m.shape[:-2] + (4, 4))
    a = lambda i, j: m[..., i, j]
    K[..., 0, 0] = a(0, 0) - a(1, 1) - a(2, 2)
    K[..., 1, 1] = a(1, 1) - a(0, 0) - a(2, 2)
    K[..., 2, 2] = a(2, 2) - a(0, 0) - a(1, 1)
    K[..., 3, 3] = t
    K[..., 0, 1] = K[..., 1, 0] = a(1, 0) + a(0, 1)
    K[..., 0, 2] = K[..., 2, 0] = a(2, 0) + a(0, 2)
    K[..., 1, 2] = K[..., 2, 1] = a(2, 1) + a(1, 2)
    K[..., 0, 3] = K[..., 3, 0] = a(2, 1) - a(1, 2)
    K[..., 1, 3] = K[..., 3, 1] = a(0, 2) - a(2, 0)
    K[..., 2, 3] = K[..., 3, 2] = a(1, 0) - a(0, 1)
    return np.linalg.eigh(K)[1][..., :, 3]


def slerp(a, b, s):
    d = (a * b).sum(-1, keepdims=True)
    b = np.where(d < 0, -b, b)
    r = a * (1 - s) + b * s
    return r / np.linalg.norm(r, axis=-1, keepdims=True)


class Fig:
    def __init__(s, p):
        s.j, s.B = read(p)
        N = s.j['nodes']
        s.names = [n.get('name', '') for n in N]
        s.par = [-1] * len(N)
        for i, n in enumerate(N):
            for c in n.get('children', []):
                s.par[c] = i
        s.order = []
        st = [i for i in range(len(N)) if s.par[i] < 0]
        while st:
            i = st.pop()
            s.order.append(i)
            st += N[i].get('children', [])
        s.T = np.array([n.get('translation', [0, 0, 0]) for n in N], float)
        s.Q = np.array([n.get('rotation', [0, 0, 0, 1]) for n in N], float)
        s.S = np.array([n.get('scale', [1, 1, 1]) for n in N], float)
        s.ix = {n: i for i, n in enumerate(s.names)}

    def anim(s, k):
        return next(a for a in s.j['animations'] if a['name'] == k) if isinstance(k, str) else s.j['animations'][k]

    def dur(s, k):
        return max(acc(s.j, s.B, q['input'])[-1, 0] for q in s.anim(k)['samplers'])

    def local(s, k, times):
        n = len(times)
        T = np.tile(s.T, (n, 1, 1))
        Q = np.tile(s.Q, (n, 1, 1))
        S = np.tile(s.S, (n, 1, 1))
        if k is None:
            return T, Q, S
        a = s.anim(k)
        for c in a['channels']:
            q = a['samplers'][c['sampler']]
            t = acc(s.j, s.B, q['input'])[:, 0]
            v = acc(s.j, s.B, q['output']).astype(float)
            i = np.clip(np.searchsorted(t, times, 'right') - 1, 0, max(0, len(t) - 2))
            e = np.minimum(i + 1, len(t) - 1)
            f = np.clip((times - t[i]) / np.maximum(t[e] - t[i], 1e-9), 0, 1)[:, None]
            d = c['target']['node']
            p = c['target']['path']
            if p == 'rotation':
                Q[:, d] = slerp(v[i], v[e], f)
            elif p == 'translation':
                T[:, d] = v[i] * (1 - f) + v[e] * f
            elif p == 'scale':
                S[:, d] = v[i] * (1 - f) + v[e] * f
        return T, Q, S

    def fk(s, L):
        T, Q, S = L
        R = q2m(Q) * S[:, :, None, :]
        W = np.zeros((len(T), len(s.par), 4, 4))
        W[..., 3, 3] = 1
        for i in s.order:
            M = np.zeros((len(T), 4, 4))
            M[:, :3, :3] = R[:, i]
            M[:, :3, 3] = T[:, i]
            M[:, 3, 3] = 1
            W[:, i] = M if s.par[i] < 0 else W[:, s.par[i]] @ M
        return W

    def world(s, k, times):
        return s.fk(s.local(k, np.asarray(times, float)))


def read_bvh(text, every=1):
    head, _, mot = text.partition('MOTION')
    names = []
    par = []
    off = []
    ch = []
    st = []
    for l in head.splitlines():
        w = l.split()
        if not w:
            continue
        if w[0] in ('ROOT', 'JOINT', 'End'):
            names.append(w[1] if w[0] != 'End' else names[st[-1]] + '_end')
            par.append(st[-1] if st else -1)
            off.append(None)
            ch.append([])
            cur = len(names) - 1
        elif w[0] == '{':
            st.append(cur)
        elif w[0] == '}':
            st.pop()
        elif w[0] == 'OFFSET':
            off[cur] = [float(x) for x in w[1:4]]
        elif w[0] == 'CHANNELS':
            ch[cur] = w[2:]
    L = mot.strip().split('\n')
    dt = float(L[1].split()[-1])
    rows = L[2::every]
    D = np.array([np.array(r.split(), float) for r in rows if r.strip()])
    return names, par, np.array(off), ch, dt * every, D


def rot(ax, a):
    c, s = np.cos(a), np.sin(a)
    o = np.zeros_like(c)
    i = np.ones_like(c)
    m = {
        'X': [[i, o, o], [o, c, -s], [o, s, c]],
        'Y': [[c, o, s], [o, i, o], [-s, o, c]],
        'Z': [[c, -s, o], [s, c, o], [o, o, i]],
    }[ax]
    return np.moveaxis(np.array(m), 2, 0)


def bvh_places(names, par, off, ch, D):
    n = len(D)
    J = len(names)
    R = np.zeros((n, J, 3, 3))
    P = np.zeros((n, J, 3))
    k = 0
    for j in range(J):
        r = np.tile(np.eye(3), (n, 1, 1))
        t = np.tile(off[j], (n, 1))
        for c in ch[j]:
            v = D[:, k]
            k += 1
            if 'position' in c:
                t[:, 'XYZ'.index(c[0])] = v + (0 if par[j] < 0 else 0)
            else:
                r = r @ rot(c[0], np.radians(v))
        if par[j] < 0:
            R[:, j] = r
            P[:, j] = t
        else:
            R[:, j] = R[:, par[j]] @ r
            P[:, j] = P[:, par[j]] + np.einsum('nij,nj->ni', R[:, par[j]], t)
    return R, P


MIR = np.diag([-1.0, 1, 1])


def mir(R):
    return MIR @ R @ MIR


def ry(a):
    c, s = np.cos(a), np.sin(a)
    o = np.zeros_like(c)
    return np.stack([np.stack([c, o, s], -1), np.stack([o, o + 1, o], -1), np.stack([-s, o, c], -1)], -2)


def between(a, b):
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = a @ b
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + K @ K / (1 + c)


SIDE = {'L': 'l', 'R': 'r'}


def source_m2m(path, frames):
    """Mesh2Motion: joints' turns against rest, places, all mirrored into our axes."""
    f = Fig(path)
    rest = f.world(None, [0])[0]
    t = np.arange(frames) / frames * f.dur(0)
    W = f.world(0, t)
    m = {
        'pelvis': 'pelvis',
        'spine': 'pelvis',
        'spine1': 'spine_01',
        'spine2': 'spine_03',
        'neck': 'neck_01',
        'head': 'head',
    }
    child = {}
    for S, s in SIDE.items():
        m.update(
            {
                'clavicle_' + S: 'clavicle_' + s,
                'upper_arm_' + S: 'upperarm_' + s,
                'forearm_' + S: 'lowerarm_' + s,
                'hand_' + S: 'hand_' + s,
                'thigh_' + S: 'thigh_' + s,
                'calf_' + S: 'calf_' + s,
                'foot_' + S: 'foot_' + s,
                'toe_' + S: 'ball_' + s,
            }
        )
        for k, n in enumerate(('thumb', 'index', 'middle', 'ring', 'pinky')):
            for i in range(3):
                m['finger%d%s_%s' % (k, '' if i == 0 else i, S)] = '%s_0%d_%s' % (n, i + 1, s)
    n = lambda M: M[..., :3, :3] / np.linalg.norm(M[..., :3, :3], axis=-2, keepdims=True)
    return (
        m,
        {a: mir(n(rest[f.ix[a]])) for a in set(m.values())},
        {a: mir(n(W[:, f.ix[a]])) for a in set(m.values())},
        {a: rest[f.ix[a], :3, 3] @ MIR for a in f.ix},
        {a: W[:, f.ix[a], :3, 3] @ MIR for a in f.ix},
        f.dur(0),
    )


CMU = dict(pelvis='Hips', spine='Hips', spine1='Spine', spine2='Spine1', neck='Neck1', head='Head')
for S, s in (('L', 'Left'), ('R', 'Right')):
    CMU.update(
        {
            'clavicle_' + S: s + 'Shoulder',
            'upper_arm_' + S: s + 'Arm',
            'forearm_' + S: s + 'ForeArm',
            'hand_' + S: s + 'Hand',
            'thigh_' + S: s + 'UpLeg',
            'calf_' + S: s + 'Leg',
            'foot_' + S: s + 'Foot',
            'toe_' + S: s + 'ToeBase',
        }
    )


def cmu(name):
    nm, pa, of, ch, dt, D = read_bvh(open(name, encoding='latin1').read())
    R, P = bvh_places(nm, pa, of, ch, D)
    Z = np.zeros((1, D.shape[1]))
    R0, P0 = bvh_places(nm, pa, of, ch, Z)
    return nm, R, P, P0[0], dt


def source_cmu(name, a, b, frames, ease=0.25):
    """One cycle of a recording from second a to b, walked along +Z, closed into a loop."""
    nm, R, P, P0, dt = cmu(name)
    ix = {n: i for i, n in enumerate(nm)}
    scale = 1 / np.linalg.norm(P0[ix['LeftLeg']] - P0[ix['LeftFoot']])
    T = b - a
    extra = ease * T
    at = lambda t: np.clip(np.round(t / dt).astype(int), 0, len(R) - 1)
    k = np.arange(frames) / frames * T
    i = at(a + k)
    j = at(a + k - T)
    way = P[at(np.array([b]))[0], 0] - P[at(np.array([a]))[0], 0]
    yaw = np.arctan2(way[0], way[2])
    U = ry(np.array([-yaw]))[0]
    # towards the end it turns into what came before the start
    w = np.clip((k - (T - extra)) / extra, 0, 1)
    w = w * w * (3 - 2 * w)
    Q = slerp(m2q(R[i]), m2q(R[j]), w[:, None, None])
    G = U @ q2m(Q)
    p = P[i] * (1 - w[:, None, None]) + (P[j] + way * [1, 0, 1]) * w[:, None, None]
    p = (p - P[i[0], 0] * [1, 0, 1]) @ U.T
    floor = np.percentile(P[at(np.linspace(a, b, 60))][..., 1].min(1), 20)
    p[..., 1] -= floor
    turn = {n: mir(G[:, ix[n]]) for n in nm}
    rest = {n: np.eye(3) for n in nm}
    return CMU, rest, turn, {n: P0[ix[n]] * scale @ MIR for n in nm}, {n: p[:, ix[n]] * scale @ MIR for n in nm}, T


NEXT = {'upper_arm': 'forearm', 'forearm': 'hand', 'thigh': 'calf', 'calf': 'foot', 'hand': 'finger2', 'foot': 'toe'}


class Target:
    def __init__(s, path):
        s.f = Fig(path)
        W = s.f.world(None, [0])[0]
        s.R0 = {n: W[i, :3, :3] for n, i in s.f.ix.items()}
        s.P0 = {n: W[i, :3, 3] for n, i in s.f.ix.items()}
        s.par = {n: (s.f.names[s.f.par[i]] if s.f.par[i] >= 0 else None) for n, i in s.f.ix.items()}
        s.par.update(clavicle_L='spine2', clavicle_R='spine2', thigh_L='pelvis', thigh_R='pelvis')
        s.order = []
        todo = [n for n in s.par]
        while todo:
            for n in list(todo):
                if s.par[n] is None or s.par[n] in s.order:
                    s.order.append(n)
                    todo.remove(n)
        s.bones = [n for n in s.order if n in s.f.ix and s.f.ix[n] in s.f.j['skins'][0]['joints']]

    def turns(s, src):
        m, rest, turn, rp, wp, T = src
        G = {}
        inv = {}
        for n in s.bones:
            if n not in m:
                continue
            a = m[n]
            base, _, side = n.partition('_L') if n.endswith('_L') else n.partition('_R')
            A = np.eye(3)
            S = n[-2:] if n[-2:] in ('_L', '_R') else ''
            b = n[:-2] if S else n
            if b in NEXT and b != 'hand' and b != 'foot':
                c = m[NEXT[b] + S]
                A = between(s.P0[NEXT[b] + S] - s.P0[n], rp[c] - rp[a])
            G[n] = (b, S, A)
        # hands, fingers, feet: aligned like the limb they hang on, plus their own direction
        out = {}
        for n, (b, S, A) in G.items():
            a = m[n]
            if b == 'hand':
                f = m.get('finger2' + S)
                A = (
                    between(G['forearm' + S][2] @ (s.P0['finger2' + S] - s.P0[n]), rp[f] - rp[a]) @ G['forearm' + S][2]
                    if f
                    else G['forearm' + S][2]
                )
                G[n] = (b, S, A)
        for n, (b, S, A) in G.items():
            a = m[n]
            if b.startswith('finger'):
                A = G['hand' + S][2]
            if b == 'foot' or b == 'toe':
                A = np.eye(3)
            out[n] = turn[a] @ rest[a].T @ A @ s.R0[n]
        N = len(next(iter(out.values())))
        for n in s.order:
            if n not in out:
                p = s.par[n]
                out[n] = (out[p] @ (s.R0[p].T @ s.R0[n])) if p else np.tile(s.R0[n], (N, 1, 1))
        return out

    def places(s, G, pelvis):
        P = {}
        for n in s.order:
            p = s.par[n]
            P[n] = (
                pelvis
                if n == 'pelvis'
                else (
                    np.tile(s.P0[n], (len(pelvis), 1))
                    if p is None
                    else P[p] + np.einsum('nij,j->ni', G[p] @ s.R0[p].T, s.P0[n] - s.P0[p])
                )
            )
        return P

    def skin(s, G, P, prims=None):
        """All vertices of the body per frame."""
        f = s.f
        j = f.j
        jn = [f.names[i] for i in j['skins'][0]['joints']]
        A = np.stack([G[n] @ s.R0[n].T for n in jn], 1)
        B = np.stack([P[n] for n in jn], 1)
        B0 = np.stack([s.P0[n] for n in jn])
        O = []
        for m in j['meshes']:
            for p in m['primitives']:
                if prims and j['materials'][p['material']]['name'] not in prims:
                    continue
                a = p['attributes']
                V = acc(j, f.B, a['POSITION']).astype(float)[::3]
                J = acc(j, f.B, a['JOINTS_0'])[::3]
                w = acc(j, f.B, a['WEIGHTS_0']).astype(float)[::3]
                X = np.einsum('fvkij,vkj->fvki', A[:, J], V[:, None] - B0[J]) + B[:, J]
                O.append((X * w[None, ..., None]).sum(2))
        return np.concatenate(O, 1)


N = 40
sm = lambda a, s: nd.gaussian_filter1d(a, s, axis=0, mode='wrap')
unit = lambda v: v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)


def across(v, d):
    d = unit(d)
    return unit(v - d * (v * d).sum(-1, keepdims=True))


def frame(a, b):
    x = unit(a)
    y = across(b, a)
    return np.stack([x, y, np.cross(x, y)], -1)


def turn(a, ap, b, bp):
    return frame(b, bp) @ np.swapaxes(frame(a, ap), -1, -2)


def resample(G, P, z, way, even):
    M = len(z)
    t = np.r_[np.arange(M), M]
    s = even * np.r_[z - z[0], way] / way + (1 - even) * t / M
    s = np.maximum.accumulate(s + np.arange(M + 1) * 1e-7)
    s /= s[-1]
    at = np.interp(np.arange(N) / N, s, t)
    i = np.floor(at).astype(int)
    f = at - i
    j = (i + 1) % M
    H = {k: q2m(slerp(m2q(R[i]), m2q(R[j]), f[:, None])) for k, R in G.items()}
    Q = {
        k: p[i] * (1 - f[:, None]) + (p[j] + np.where(i + 1 >= M, 1, 0)[:, None] * np.array([0, 0, way])) * f[:, None]
        for k, p in P.items()
    }
    return H, Q, np.arange(N) / N * way


def planted(z, way, level, most=0.45):
    """World path of a contact: stands still where it nearly does, moves on in between. In: place along the way per frame."""
    v = (np.roll(z, -1) + np.r_[np.zeros(N - 1), way] - z) * N / way
    v = sm(v, 0.8)
    st = (v < most) & level
    # longest runs on the circle
    lab = np.zeros(N, int)
    c = 0
    if st.all() or not st.any():
        return z, st * 1.0
    o = np.flatnonzero(~st)[0]
    idx = (np.arange(N) + o) % N
    run = []
    cur = []
    for k in idx:
        if st[k]:
            cur.append(k)
        elif cur:
            run.append(cur)
            cur = []
    if cur:
        run.append(cur)
    run = [r for r in run if len(r) >= 4]
    U = z.copy()
    fix = np.zeros(N, bool)
    d = np.zeros(N)
    for r in run:
        w = np.array([z[k] + (way if k < r[0] else 0) for k in r])
        m = w.mean()
        for k, q in zip(r, w):
            d[k] = m - q
            fix[k] = True
    k = np.flatnonzero(fix)
    x = np.r_[k - N, k, k + N]
    d = np.interp(np.arange(N), x, np.r_[d[k], d[k], d[k]])
    return z + d, fix * 1.0


def rx(d):
    a = np.radians(np.asarray(d, float) * np.ones(N))
    c, s_ = np.cos(a), np.sin(a)
    o = 0 * c
    return np.stack([np.stack([o + 1, o, o], -1), np.stack([o, c, -s_], -1), np.stack([o, s_, c], -1)], -2)


TRUNK = ('pelvis', 'spine', 'spine1', 'spine2', 'clavicle_L', 'clavicle_R')


def look_up(T, G, deg):
    for n, k in (('neck', 0.5), ('head', 1.0)):
        G[n] = rx(-deg * k) @ G[n]


def solve(T, G, P, limb, S, goal, pole):
    up, lo, en = {'arm': ('upper_arm', 'forearm', 'hand'), 'leg': ('thigh', 'calf', 'foot')}[limb]
    up += S
    lo += S
    en += S
    a = P[up]
    L1 = np.linalg.norm(T.P0[lo] - T.P0[up])
    L2 = np.linalg.norm(T.P0[en] - T.P0[lo])
    l = goal - a
    D = np.linalg.norm(l, axis=1)
    d = np.clip(D, abs(L1 - L2) + 0.02, (L1 + L2) * 0.995)
    u = unit(l)
    goal = a + u * d[:, None]
    al = (L1**2 - L2**2 + d * d) / (2 * d)
    mid = a + u * al[:, None] + across(pole, u) * np.sqrt(np.maximum(0, L1**2 - al**2))[:, None]
    old1, old2 = P[lo] - P[up], P[en] - P[lo]
    n0 = np.cross(old1, old2)
    n1 = np.cross(mid - a, goal - mid)
    G[up] = turn(old1, n0, mid - a, n1) @ G[up]
    G[lo] = turn(old2, n0, goal - mid, n1) @ G[lo]
    return D - d


def with_hand(T, G, S, H):
    old = G['hand' + S]
    for n in T.order:
        if n.endswith(S) and n.startswith('finger'):
            G[n] = H @ np.swapaxes(old, -1, -2) @ G[n]
    G['hand' + S] = H


def lowest(T, G, P, groups):
    f = T.f
    j = f.j
    jn = [f.names[i] for i in j['skins'][0]['joints']]
    A = np.stack([G[n] @ T.R0[n].T for n in jn], 1)
    B = np.stack([P[n] for n in jn], 1)
    B0 = np.stack([T.P0[n] for n in jn])
    O = {g: np.full(len(B), 9.0) for g in groups}
    for m in j['meshes']:
        for p in m['primitives']:
            if j['materials'][p['material']]['name'] not in ('body', 'head'):
                continue
            a = p['attributes']
            V = acc(j, f.B, a['POSITION']).astype(float)
            J = acc(j, f.B, a['JOINTS_0'])
            w = acc(j, f.B, a['WEIGHTS_0']).astype(float)
            main = np.array(jn)[J[np.arange(len(J)), w.argmax(1)]]
            for g, names in groups.items():
                k = np.isin(main, names)
                if not k.any():
                    continue
                X = np.einsum('fvkij,vkj->fvki', A[:, J[k]], V[k][:, None] - B0[J[k]]) + B[:, J[k]]
                O[g] = np.minimum(O[g], np.percentile((X * w[k][None, ..., None]).sum(2)[..., 1], 2, axis=1))
    return O


GROUPS = {'trunk': ['pelvis', 'spine', 'spine1', 'spine2']}
for S in ('_L', '_R'):
    GROUPS.update(
        {
            'hand' + S: ['hand' + S] + ['finger%d%s%s' % (k, i, S) for k in range(5) for i in ('', '1', '2')],
            'elbow' + S: ['forearm' + S, 'upper_arm' + S],
            'knee' + S: ['thigh' + S, 'calf' + S],
            'foot' + S: ['foot' + S, 'toe' + S],
        }
    )


def finish(T, G, P):
    """Local turns and places per joint of the file, one key more than frames to close the loop."""
    f = T.f
    keys = {}
    for n in T.bones:
        p = f.par[f.ix[n]]
        pn = f.names[p] if p >= 0 else None
        R = np.swapaxes(G[pn], -1, -2) @ G[n] if pn else G[n]
        q = m2q(R)
        for k in range(1, N):
            q[k] *= 1 if q[k] @ q[k - 1] >= 0 else -1
        keys[n, 'rotation'] = np.r_[q, q[:1] * (1 if q[0] @ q[-1] >= 0 else -1)]
        rest = T.P0[n] - T.P0[pn] if pn else None
        if n == 'pelvis' or n.startswith('clavicle') or n.startswith('thigh'):
            t = P[n] if not pn else np.einsum('nji,nj->ni', G[pn], P[n] - P[pn])
            keys[n, 'translation'] = np.r_[t, t[:1]]
    return keys


def slip(T, G, P, way):
    print(
        '   lowest [mm]:',
        {g: (int(1000 * v.min()), int(1000 * np.median(v))) for g, v in lowest(T, G, P, GROUPS).items()},
    )


def report(P, way, plant):
    for n, fix in plant.items():
        z = P[n][:, 2] + np.arange(N) / N * way
        v = np.diff(np.r_[z, z[0] + way])
        h = P[n][:, 0]
        k = (fix > 0) & (np.roll(fix, -1) > 0)
        print('   %-9s planted %2d/%d frames, slides %.1f mm per cycle' % (n, k.sum(), N, 1000 * np.abs(v[k]).sum()))


def prone(T, path):
    src = source_m2m(path, 120)
    m, rest, _, rp, wp, D = src
    way = 1.3055
    size = T.P0['pelvis'][1] / rp['pelvis'][1]
    far = lambda A, *n: sum(np.linalg.norm(A[a] - A[b]) for a, b in zip(n, n[1:]))
    r = 0.97 * far(T.P0, 'upper_arm_L', 'forearm_L', 'hand_L') / far(rp, 'upperarm_l', 'lowerarm_l', 'hand_l')
    g0, p0, s = resample(src[2], wp, wp['pelvis'][:, 2], way, 0.90)
    G = T.turns((m, rest, g0, rp, p0, D))
    way0 = way
    way *= r
    look_up(T, G, 20)
    pel = p0['pelvis'] * size
    pel[:, 2] = (p0['pelvis'][:, 2] - np.arange(N) / N * way0) * r
    pel[:, 2] -= pel[:, 2].mean()
    pel[:, 2] *= 0.4
    P = T.places(G, pel)
    low = lowest(T, G, P, GROUPS)['trunk']
    pel[:, 1] += 0.004 - sm(np.minimum(low, low), 1.5) * 1 + (pel[:, 1] - pel[:, 1].min()) * 0.0
    P = T.places(G, pel)
    plant = {}

    lift = {}
    for it in range(4):
        G2 = {k: v.copy() for k, v in G.items()}
        P2 = T.places(G2, pel)
        mis = {}
        for S, c in (('_L', 'l'), ('_R', 'r')):
            for limb, a, mid, en in (('arm', 'hand_', 'lowerarm_', 'hand'), ('leg', 'foot_', 'calf_', 'foot')):
                top = {'arm': 'upperarm_', 'leg': 'thigh_'}[limb] + c
                top_ = P[{'arm': 'upper_arm', 'leg': 'thigh'}[limb] + S]
                w = p0[a + c].copy()
                run = np.arange(N) / N * way0
                mid0 = (p0[top][:, 2] - run).mean()
                w[:, 2] = (
                    (w[:, 2] - run - mid0) * r
                    + top_[:, 2].mean()
                    - (
                        0
                        if limb == 'arm'
                        else far(T.P0, 'thigh_L', 'calf_L', 'foot_L') - r * far(rp, 'thigh_l', 'calf_l', 'foot_l')
                    )
                    + np.arange(N) / N * way
                )
                w[:, 0] = (w[:, 0] - p0[top][:, 0].mean()) * r + top_[:, 0].mean()
                h = w[:, 1]
                z, fix = planted(w[:, 2], way, h < (0.115 if limb == 'arm' else 9))
                plant[en + S] = fix
                goal = np.stack([w[:, 0], w[:, 1], z - np.arange(N) / N * way], 1)
                pass
                goal[:, 0] *= 1.0
                goal[:, 1] += lift.get(en + S, 0)
                pole = p0[mid + c] - 0.5 * (p0[a + c] + p0[('upperarm_' if limb == 'arm' else 'thigh_') + c])
                pole = unit(pole) + np.array([0, 1, 0]) * np.reshape(lift.get(mid + S, 0), (-1, 1))
                mis[en + S] = solve(T, G2, P2, limb, S, goal, sm(pole, 1.0))
        P3 = T.places(G2, pel)
        lo = lowest(T, G2, P3, GROUPS)
        for S in ('_L', '_R'):
            for g, k, q in (
                ('hand', 'hand', 1.0),
                ('foot', 'foot', 1.0),
                ('elbow', 'lowerarm_', 6.0),
                ('knee', 'calf_', 6.0),
            ):
                need = (
                    np.maximum(0, 0.002 - lo[g + S])
                    if k == 'hand'
                    else np.clip(0.004 - lo[g + S], -0.02, 1) * (0.6 if q > 1 else 1)
                )
                lift[k + S] = lift.get(k + S, 0) + sm(nd.maximum_filter1d(need, 3, mode='wrap'), 1.2) * q
    print(' prone way %.3f m' % way, 'out of reach mm', {k: int(1000 * v.max()) for k, v in mis.items()})
    slip(T, G2, P3, way)
    report(P3, way, plant)
    return finish(T, G2, P3), way, G2, P3


def crawl(T, path, K=1.2):
    src = source_cmu(path, 5.67, 6.80, 120)
    m, rest, _, rp, wp, D = src
    L = np.linalg.norm(T.P0['calf_L'] - T.P0['thigh_L'])
    wp = {k: v * L for k, v in wp.items()}
    way = (lambda z: z[-1] + (z[-1] - z[-4]) / 3 - z[0])(wp['Hips'][:, 2])
    g0, p0, s = resample(src[2], wp, wp['Hips'][:, 2], way, 0.93)
    t = np.arange(N) / N
    for k in g0:  # noise of the markers
        q = m2q(g0[k])
        for i in range(1, N):
            q[i] *= 1 if q[i] @ q[i - 1] >= 0 else -1
        e = 1 if q[0] @ q[-1] >= 0 else -1
        x = np.r_[q * e, q, q * e]
        g0[k] = q2m(unit(nd.gaussian_filter1d(x, 1.2, axis=0)[N : 2 * N]))
    G = T.turns((m, rest, g0, rp, p0, D))
    way2 = way * K
    look_up(T, G, 16)
    hip = p0['Hips'][:, 2] - t * way
    hip0 = hip.mean()
    sway = sm(p0['Hips'][:, 0] - p0['Hips'][:, 0].mean(), 1.5)
    pel = np.stack([sway, np.zeros(N), sm(hip - hip0, 1.5)], 1)
    plant = {}
    goals = {}
    P = T.places(G, pel)
    for S, c in (('_L', 'Left'), ('_R', 'Right')):
        for n, q in (('calf', 'Leg'), ('hand', 'Hand')):
            w = p0[c + q]
            z = w[:, 2] - t * way - hip0
            z = (
                (z - z.mean()) * K
                + P[{'calf': 'thigh', 'hand': 'upper_arm'}[n] + S][:, 2].mean()
                + {'calf': 0.0, 'hand': 0.05}[n]
            )
            h = w[:, 1]
            z, fix = planted(z + t * way2, way2, np.ones(N, bool))
            z = sm(z - t * way2, 0.0001)
            lift_ = sm(np.where(fix > 0, 0, 1.0), 1.0)
            rise = {'calf': 0.022, 'hand': 0.075}[n]
            side = {'calf': 0.125, 'hand': 0.20}[n] * (-1 if S == '_L' else 1)
            u = np.zeros(N)
            # one arch per step
            k0 = np.flatnonzero((fix > 0) & (np.roll(fix, -1) == 0))
            for a in k0:
                b = a + 1
                while fix[b % N] == 0:
                    b += 1
                for i in range(a, b):
                    u[i % N] = math.sin(math.pi * (i - a) / (b - a)) ** 1.3
            plant[n + S] = fix
            goals[n + S] = (np.stack([side + 0.25 * sm(w[:, 0] - w[:, 0].mean(), 1.5), u * rise, z], 1), u)
    knee, wrist = 0.062, 0.055
    # as high as the knees that carry allow
    # chest low enough for the arms to stand on the ground
    for it in range(3):
        P = T.places(G, pel)
        reach = 0.93 * (
            np.linalg.norm(T.P0['forearm_L'] - T.P0['upper_arm_L']) + np.linalg.norm(T.P0['hand_L'] - T.P0['forearm_L'])
        )
        h = 0.5 * (P['upper_arm_L'] + P['upper_arm_R']) - pel
        hipy = L * 0.965 + knee
        deg = np.degrees((h[:, 1] + hipy - (reach + wrist)).mean() / np.abs(h[:, 2]).mean())
        for n in TRUNK:
            G[n] = rx(deg) @ G[n]
    P = T.places(G, pel)
    need = []
    for S in ('_L', '_R'):
        for n, b, o in (('hand', 'upper_arm', 0.03), ('calf', 'thigh', 0)):
            g = goals[n + S][0]
            g[:, 2] += P[b + S][:, 2].mean() + o - g[:, 2].mean()
    for S in ('_L', '_R'):
        d = goals['calf' + S][0] - P['thigh' + S]
        need.append(
            (
                np.sqrt(np.maximum(0.01, L * L - d[:, 0] ** 2 - d[:, 2] ** 2)) + knee - (P['thigh' + S][:, 1]),
                plant['calf' + S] + 0.02,
            )
        )
    y = sum(a * w for a, w in need) / sum(w for a, w in need)
    pel[:, 1] = sm(y, 2.2)
    raise_ = {}
    for it in range(4):
        G2 = {k: v.copy() for k, v in G.items()}
        P2 = T.places(G2, pel)
        mis = {}
        for S, sg in (('_L', -1), ('_R', 1)):
            goal, u = goals['calf' + S]
            K_ = goal + np.array([0, knee, 0])
            K_[:, 1] += raise_.get('knee' + S, 0)
            a = P2['thigh' + S]
            d = K_ - a
            x = np.sqrt(np.maximum(0, L * L - d[:, 1] ** 2 - d[:, 2] ** 2))
            r = np.hypot(d[:, 1], d[:, 2])
            far = r > L
            d[:, 0] = np.where(far, 0, np.clip(x * sg, min(sg * 0.0, sg * 0.16), max(sg * 0.0, sg * 0.16)))
            K2 = a + unit(d) * L
            mis['calf' + S] = np.linalg.norm((K2 - K_)[:, 1:], axis=1)
            L2 = np.linalg.norm(T.P0['foot' + S] - T.P0['calf' + S])
            ay = 0.075 + raise_.get('foot' + S, 0) + 0.6 * goal[:, 1]
            dy = np.clip((ay - K2[:, 1]) / L2, -0.6, 0.6)
            c = np.sqrt(1 - dy**2)
            an = math.radians(4) * sg
            A = K2 + L2 * np.stack([c * math.sin(an) * -1, dy, -c * math.cos(an)], 1)
            fwd = np.tile([0, 0, 1.0], (N, 1))
            o1, o2 = P2['calf' + S] - P2['thigh' + S], P2['foot' + S] - P2['calf' + S]
            # knee cap forwards at rest: the way it looks turns along
            cap0 = G2['thigh' + S] @ T.R0['thigh' + S].T @ np.array([0, 0, 1.0])
            cap1 = np.stack([0 * c, 0 * c - 0.0, 0 * c + 1], 1)
            G2['thigh' + S] = turn(o1, cap0, K2 - a, cap1) @ G2['thigh' + S]
            shin0 = G2['calf' + S] @ T.R0['calf' + S].T @ np.array([0, 0, 1.0])
            G2['calf' + S] = turn(o2, shin0, A - K2, np.tile([0, -1.0, 0], (N, 1))) @ G2['calf' + S]
            toe = T.P0['toe' + S] - T.P0['foot' + S]
            b0 = T.R0['foot' + S]
            pitch = math.radians(-8)
            G2['foot' + S] = np.tile(
                turn(
                    toe,
                    np.array([1.0, 0, 0]),
                    np.array([-sg * 0.10, math.sin(pitch) - 0.12, -1.0]),
                    np.array([-1.0, 0, 0]),
                )
                @ b0,
                (N, 1, 1),
            )
            G2['toe' + S] = G2['foot' + S] @ b0.T @ T.R0['toe' + S]
            goal, u = goals['hand' + S]
            H = goal + np.array([0, wrist, 0])
            H[:, 1] += raise_.get('hand' + S, 0)
            c_ = dict(_L='Left', _R='Right')[S]
            pole = np.tile([sg * 0.55, 0.05, -1.0], (N, 1))
            mis['hand' + S] = solve(T, G2, P2, 'arm', S, H, pole)
            fing = T.P0['finger2' + S] - T.P0['hand' + S]
            wide = T.P0['finger1' + S] - T.P0['finger4' + S]
            tip = np.radians(-4 - 34 * u)
            yaw = math.radians(8) * sg
            Hn = (
                turn(
                    fing,
                    wide,
                    np.stack([np.cos(tip) * math.sin(yaw), np.sin(tip), np.cos(tip) * math.cos(yaw)], 1),
                    np.tile([-sg * 1.0, 0, 0], (N, 1)),
                )
                @ T.R0['hand' + S]
            )
            G2['hand' + S] = Hn
            for n in T.order:
                if n.startswith('finger') and n.endswith(S):
                    G2[n] = Hn @ T.R0['hand' + S].T @ T.R0[n]
        P3 = T.places(G2, pel)
        lo = lowest(T, G2, P3, GROUPS)
        for S in ('_L', '_R'):
            for g in ('hand', 'foot', 'knee'):
                fix = plant[{'hand': 'hand', 'foot': 'calf', 'knee': 'calf'}[g] + S] > 0
                off = 0.0 - np.median(lo[g + S][fix])
                raise_[g + S] = raise_.get(g + S, 0) + off
                raise_[g + S] = max(-0.012, raise_[g + S]) if g == 'knee' else raise_[g + S]
    print(
        ' crawl way %.3f m' % way2,
        'missed mm',
        {k: int(1000 * v.max()) for k, v in mis.items()},
        'pelvis',
        pel[:, 1].min().round(3),
        pel[:, 1].max().round(3),
    )
    slip(T, G2, P3, way2)
    report(P3, way2, plant)
    return finish(T, G2, P3), way2, G2, P3


def add(path, out, clips):
    """Loops of N steps: keys, way covered and seconds."""
    write(path, out, {k: (keys, N / seconds, {'strideM': round(way, 4)}) for k, (keys, way, seconds) in clips.items()})


def write(path, out, clips):
    """Clips by name: keys per joint, keys per second and extras. A joint that does not move has two keys."""
    j, B = read(path)
    B = bytearray(B[: j['buffers'][0]['byteLength']])
    j['animations'] = [a for a in j['animations'] if a['name'] not in clips]
    ix = {n.get('name'): i for i, n in enumerate(j['nodes'])}

    def put(a, bounds=False):
        a = np.asarray(a, '<f4')
        while len(B) % 4:
            B.append(0)
        j['bufferViews'].append({'buffer': 0, 'byteOffset': len(B), 'byteLength': a.nbytes})
        B.extend(a.tobytes())
        c = {
            'bufferView': len(j['bufferViews']) - 1,
            'componentType': 5126,
            'count': len(a),
            'type': 'SCALAR' if a.ndim == 1 else 'VEC%d' % a.shape[1],
        }
        if bounds:
            c.update(min=[float(a.min())], max=[float(a.max())])
        j['accessors'].append(c)
        return len(j['accessors']) - 1

    for name, (keys, rate, extras) in clips.items():
        count = max(len(v) for v in keys.values())
        t = put(np.arange(count) / rate, True)
        ends = put(np.array([0.0, (count - 1) / rate]), True) if any(len(v) != count for v in keys.values()) else t
        an = {'name': name, 'samplers': [], 'channels': [], 'extras': extras}
        for (n, p), v in keys.items():
            an['samplers'].append({'input': t if len(v) == count else ends, 'output': put(v), 'interpolation': 'LINEAR'})
            an['channels'].append({'sampler': len(an['samplers']) - 1, 'target': {'node': ix[n], 'path': p}})
        j['animations'].append(an)
    while len(B) % 4:
        B.append(0)
    j['buffers'][0]['byteLength'] = len(B)
    h = json.dumps(j, separators=(',', ':'), ensure_ascii=False).encode()
    h += b' ' * (-len(h) % 4)
    open(out, 'wb').write(
        struct.pack('<III', 0x46546C67, 2, 28 + len(h) + len(B))
        + struct.pack('<II', len(h), 0x4E4F534A)
        + h
        + struct.pack('<II', len(B), 0x4E4942)
        + bytes(B)
    )


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--cmu', required=True, help='133_01.bvh')
    parser.add_argument('--mesh2motion', required=True, help='crawl-rm.glb, without meshopt compression')
    parser.add_argument('figure')
    parser.add_argument('output')
    args = parser.parse_args()
    T = Target(args.figure)
    a = crawl(T, args.cmu)
    b = prone(T, args.mesh2motion)
    add(args.figure, args.output, {'crawl': (a[0], a[1], 1.0), 'prone': (b[0], b[1], 1.5)})
