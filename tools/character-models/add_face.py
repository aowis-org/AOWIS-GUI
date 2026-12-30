"""Gives a figure made from a Rocketbox avatar a face that can move.

Joints for eyes, lids, brows, jaw and corners of the mouth (see
map_globe_character_face.h in Render), eyeballs with cornea, iris and white of
their own, the shade below the lids and the line of tears. The figure must have
the avatar's texture layout for the head and no turned eyes yet: run it once,
after add_crawl_clips.py.

    blender -b -P face_shares.py -- Male_Adult_05.fbx shares.npz
    python3 add_face.py --shares shares.npz --eyes explorer in.glb out.glb
"""

import argparse, io, json, math, struct

import numpy as np
from PIL import Image
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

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


class Head:
    def __init__(s, path, dump):
        s.F = F = Fig(path)
        j = F.j
        D = np.load(dump)
        s.mi = next(
            i for i, p in enumerate(j['meshes'][0]['primitives']) if j['materials'][p['material']]['name'] == 'head'
        )
        s.p = p = j['meshes'][0]['primitives'][s.mi]
        a = p['attributes']
        s.P = acc(j, F.B, a['POSITION']).astype(float)
        s.N = acc(j, F.B, a['NORMAL']).astype(float)
        s.U = acc(j, F.B, a['TEXCOORD_0']).astype(float)
        s.I = acc(j, F.B, p['indices']).ravel().reshape(-1, 3).astype(int)
        s.J = acc(j, F.B, a['JOINTS_0']).astype(int)
        s.W = acc(j, F.B, a['WEIGHTS_0']).astype(float)
        k = D['mat'] == [i for i, m in enumerate(D['mats']) if 'head' in m][0]
        T = D['uv'][k]
        V = D['V'][D['tri'][k]]
        S = D['S'][D['tri'][k]]
        s.names = [n[6:] for n in D['face']]
        s.at = dict(zip(s.names, D['at']))
        # shares of the facial bones, by place in the texture
        O = np.zeros((len(s.P), len(s.names)))
        M = T.mean(1)
        tree = cKDTree(M)
        _, near = tree.query(s.U, k=40)
        best = np.full(len(s.P), 9e9)
        for c in range(40):
            t = T[near[:, c]]
            e1, e2, q = t[:, 1] - t[:, 0], t[:, 2] - t[:, 0], s.U - t[:, 0]
            det = e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]
            det = np.where(abs(det) < 1e-12, 1e-12, det)
            b = (q[:, 0] * e2[:, 1] - q[:, 1] * e2[:, 0]) / det
            c_ = (e1[:, 0] * q[:, 1] - e1[:, 1] * q[:, 0]) / det
            B = np.stack([1 - b - c_, b, c_], 1)
            out = np.maximum(0, -B.min(1))
            B = np.clip(B, 0, 1)
            B /= B.sum(1, keepdims=True)
            at = np.einsum('nk,nkj->nj', B, V[near[:, c]])
            far = np.linalg.norm(at - s.P, axis=1)
            cost = out * 50 + far * 20
            ok = (cost < best) & (far < 0.03)
            best = np.where(ok, cost, best)
            O[ok] = np.einsum('nk,nkj->nj', B, S[near[:, c]])[ok]
        s.S = O
        key = {}
        s.w = np.array([key.setdefault(tuple(np.round(q, 5)), len(key)) for q in s.P])
        s.nv = len(key)
        s.Q = np.zeros((s.nv, 3))
        s.Q[s.w] = s.P
        J = s.w[s.I]
        J = J[(J[:, 0] != J[:, 1]) & (J[:, 1] != J[:, 2]) & (J[:, 0] != J[:, 2])]
        s.T = J
        E = np.r_[J[:, [0, 1]], J[:, [1, 2]], J[:, [2, 0]]]
        s.E = E
        s.lab = connected_components(coo_matrix((np.ones(len(E)), (E[:, 0], E[:, 1])), (s.nv, s.nv)), directed=False)[1]
        s.eye = {}
        for l in range(s.lab.max() + 1):
            q = s.lab == l
            if 40 < q.sum() < 400 and abs(s.Q[q, 0].mean()) > 0.02 and np.ptp(s.Q[q, 1]) < 0.05:
                s.eye['R' if s.Q[q, 0].mean() > 0 else 'L'] = q
        s.eyes = {}
        for S, q in s.eye.items():
            X = s.Q[q]
            A = np.c_[2 * X, np.ones(len(X))]
            c = np.linalg.lstsq(A, (X**2).sum(1), rcond=None)[0]
            s.eyes[S] = (c[:3], np.sqrt(c[3] + c[:3] @ c[:3]))

    def loops(s):
        e = {}
        for a, b in s.E:
            e[(a, b)] = e.get((a, b), 0) + 1
        B = {a: b for (a, b) in e if (b, a) not in e}
        R = []
        while B:
            a = next(iter(B))
            l = [a]
            while l[-1] in B:
                l.append(B.pop(l[-1]))
            R.append(l)
        return R


CLOSE, CLOSE_LOW = 40.0, 10.0  # turn of lid_top and lid_bottom that Render means by shut
SPAN = math.radians(70)  # of the eyeball from its axis to the edge of the texture
IRIS = 5.9e-3
BULGE = 0.25e-3
soft = lambda x, a, b: (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b - a), 0, 1))


def gauss(a, s):
    import scipy.ndimage as nd

    return nd.gaussian_filter1d(a, s, mode='nearest')


class Eye:
    """The opening between the lids as seen from the front, along x."""

    def __init__(s, H, S):
        s.S = S
        s.c, s.r = H.eyes[S]
        c, r = s.c, s.r
        ball = H.eye[S]
        step = 2e-4
        s.x = np.arange(-0.022, 0.022, step)
        ys = np.arange(-0.014, 0.014, step)
        X, Yg = np.meshgrid(s.x, ys, indexing='ij')
        Z = np.full(X.shape, -9.0)
        who = np.zeros(X.shape, int)
        Q = H.Q - c
        for t in H.T:
            q = Q[t]
            if (
                q[:, 0].max() < s.x[0]
                or q[:, 0].min() > s.x[-1]
                or q[:, 1].max() < ys[0]
                or q[:, 1].min() > ys[-1]
                or q[:, 2].max() < 0
            ):
                continue
            i0, i1 = np.searchsorted(s.x, [q[:, 0].min(), q[:, 0].max()])
            k0, k1 = np.searchsorted(ys, [q[:, 1].min(), q[:, 1].max()])
            a, b = q[1, :2] - q[0, :2], q[2, :2] - q[0, :2]
            d = a[0] * b[1] - a[1] * b[0]
            if abs(d) < 1e-14 or i0 >= i1 or k0 >= k1:
                continue
            px, py = X[i0:i1, k0:k1] - q[0, 0], Yg[i0:i1, k0:k1] - q[0, 1]
            u = (px * b[1] - py * b[0]) / d
            v = (a[0] * py - a[1] * px) / d
            ok = (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
            z = q[0, 2] + u * (q[1, 2] - q[0, 2]) + v * (q[2, 2] - q[0, 2])
            w = ok & (z > Z[i0:i1, k0:k1])
            Z[i0:i1, k0:k1][w] = z[w]
            who[i0:i1, k0:k1][w] = 2 if ball[t[0]] else 1
        open_ = who == 2
        n = open_.sum(1)
        on = n >= 2
        first = np.where(on)[0]
        s.lo_, s.hi_ = s.x[first[0]], s.x[first[-1]]
        up = np.array([ys[np.where(o)[0][-1]] if f else np.nan for o, f in zip(open_, on)])
        dn = np.array([ys[np.where(o)[0][0]] if f else np.nan for o, f in zip(open_, on)])
        k = np.arange(len(s.x))
        up = np.interp(k, k[on], up[on])
        dn = np.interp(k, k[on], dn[on])
        mid = (up + dn) / 2
        out = ~on
        up[out] = dn[out] = mid[out]
        phi = lambda y: np.arctan2(y, np.sqrt(np.maximum(1e-9, r * r - s.x**2 - y * y)))
        s.U = gauss(phi(up), 3)
        s.L = gauss(phi(dn), 3)
        gap = np.maximum(0, s.U - s.L)
        over = math.radians(2.5) * soft(gap, 0, 0.12)
        s.top = gauss(gap * 0.88 + over, 3)
        s.low = gauss(gap * 0.12, 3)
        s.gap = gap
        print(
            '  eye',
            S,
            'centre',
            c.round(4),
            'radius %.1f mm' % (r * 1e3),
            'opening %.1f x %.1f mm' % ((s.hi_ - s.lo_) * 1e3, np.nanmax(up - dn) * 1e3),
            'lid turns %.1f deg' % np.degrees(s.top.max()),
        )

    def at(s, x, a):
        return np.interp(x, s.x, a)

    def shares(s, P):
        """How much of the shut position each point takes part in: upper, lower lid (1 is CLOSE degrees)."""
        q = P - s.c
        x = q[:, 0]
        d = np.linalg.norm(q, axis=1)
        phi = np.arctan2(q[:, 1], q[:, 2])
        U, L = s.at(x, s.U), s.at(x, s.L)
        m = (U + L) / 2
        front = (q[:, 2] > -0.002) & (np.abs(x) < 0.0215)
        reach = np.maximum(math.radians(38), 1.5 * s.at(x, s.top))
        t = np.clip((phi - U) / reach, 0, 1)
        f = 1 - t * (0.55 + 0.45 * t)
        f = np.maximum(0, f) * (1 - soft(d - s.r, 0.0035, 0.0085))
        a = np.where(front & (phi >= m), s.at(x, s.top) * f, 0) / math.radians(CLOSE)
        t = np.clip((L - phi) / math.radians(26), 0, 1)
        b = np.where(
            front & (phi < m), s.at(x, s.low) * (1 - t) ** 1.3 * (1 - soft(d - s.r, 0.0035, 0.0075)), 0
        ) / math.radians(CLOSE_LOW)
        return a, b


def lid_weights(a, S):
    a = np.clip(a, 0, 1)
    return {'lid_fold_' + S: np.where(a < 0.5, 2 * a, 2 - 2 * a), 'lid_top_' + S: np.maximum(0, 2 * a - 1)}


def iris(size, outer, inner, dark, pupil, seed):
    """Iris and white of the eye, seen along the axis."""
    import scipy.ndimage as nd

    R = np.random.default_rng(seed)
    n = size
    v, u = (np.mgrid[0:n, 0:n] + 0.5) / n * 2 - 1
    ang = np.hypot(u, v) * SPAN
    th = np.arctan2(v, u)
    iw = s_iris = IRIS_ANGLE
    q = ang / iw

    def ring(count, lo, hi, warp=0):  # noise that runs outwards
        a = R.normal(size=(24, count))
        a = nd.gaussian_filter(a, (2.2, 0.7), mode=('nearest', 'wrap'))
        a /= a.std()
        return nd.map_coordinates(
            a, [np.clip((q - lo) / (hi - lo), 0, 1) * 23, ((th + warp) / (2 * np.pi) % 1) * count], order=1, mode='wrap'
        )

    bend = 0.10 * ring(14, 0, 1)
    f1 = ring(150, 0.2, 1, bend)
    f2 = ring(340, 0.2, 1, bend * 0.6)
    f3 = ring(60, 0.2, 1)
    fib = 0.55 * f1 + 0.45 * f2
    edge = 0.47 + 0.055 * ring(46, 0, 1) + 0.02 * f1  # where the inner ring frays out
    w = 1 - soft(q, edge - 0.12, edge + 0.17)
    col = np.array(outer) * (1 - w[..., None]) + np.array(inner) * w[..., None]
    light = 1 + 0.30 * fib + 0.12 * f3
    light *= 0.86 + 0.26 * soft(q, 0.55, 0.85)
    light *= 1 - 0.35 * np.exp(-(((q - edge - 0.02) / 0.035) ** 2)) * soft(f1, -0.2, 1.2)
    pits = np.clip(ring(26, 0.3, 1) - 1.3, 0, 1) * np.exp(-(((q - 0.70) / 0.13) ** 2))
    light *= 1 - 0.55 * np.clip(pits, 0, 1)
    col = col * np.clip(light, 0.25, 2.1)[..., None]
    rim = soft(q, 0.72, 0.99)
    col = col * (1 - 0.80 * rim[..., None]) + np.array(dark) * (0.80 * rim[..., None])
    pu = 1 - soft(q, pupil - 0.035, pupil + 0.03)
    col = col * (1 - pu[..., None]) + 0.004 * pu[..., None]
    white = np.array([0.37, 0.355, 0.345])
    sc = np.ones((n, n, 3)) * white
    sc *= (
        1
        - (
            0.10
            * nd.gaussian_filter(R.normal(size=(n, n)), n / 40)
            / nd.gaussian_filter(R.normal(size=(n, n)), n / 40).std()
            * 0.35
        )[..., None]
    )
    pink = soft(ang, 0.62, 1.12)
    sc = sc * (1 - pink[..., None] * np.array([0.16, 0.34, 0.33]))
    # veins from the corners inwards
    veins = np.zeros((n, n))
    for k in range(70):
        a0 = R.choice([0, np.pi]) + R.normal() * 0.55
        r_ = 1.15
        x, y = r_ * math.cos(a0), r_ * math.sin(a0)
        d = a0 + np.pi + R.normal() * 0.35
        s0 = R.uniform(0.25, 1)
        for i in range(R.integers(60, 190)):
            d += R.normal() * 0.30
            x += 0.0036 * math.cos(d)
            y += 0.0036 * math.sin(d)
            g = math.hypot(x, y)
            if g < iw * 1.12:
                break
            i_, j_ = int((y / SPAN + 1) / 2 * n), int((x / SPAN + 1) / 2 * n)
            if 0 <= i_ < n and 0 <= j_ < n:
                veins[i_, j_] = max(veins[i_, j_], s0 * (1 - i / 200))
    veins = nd.gaussian_filter(veins, n / 620) * 5.0
    veins = np.clip(veins, 0, 1) * 0.24
    sc = sc * (1 - veins[..., None] * np.array([0.15, 0.72, 0.70]))
    # the tear duct: moist flesh in the inner corner (left of the picture)
    duct = soft(-u * SPAN + 0.20 * v, DUCT - 0.05, DUCT + 0.16)
    flesh = (
        np.array([0.36, 0.17, 0.145])
        * (1 + 0.22 * nd.gaussian_filter(R.normal(size=(n, n)), n / 150) * n / 60)[..., None]
    )
    sc = sc * (1 - duct[..., None]) + np.clip(flesh, 0.05, 0.8) * duct[..., None]
    lim = soft(q, 0.955, 1.075)
    sc_ = sc * (1 - 0.35 * (1 - soft(q, 1.0, 1.28)))[..., None]
    out = col * (1 - lim[..., None]) + sc_ * lim[..., None]
    s_ = np.clip(out, 0, 1)
    s_ = np.where(s_ <= 0.0031308, s_ * 12.92, 1.055 * s_ ** (1 / 2.4) - 0.055)
    return Image.fromarray((s_ * 255 + 0.5).astype(np.uint8))


def eyeball(E):
    """Sphere with cornea: places, normals, texture places, triangles."""
    r = E.r - 1e-4
    rings = np.r_[np.linspace(0, IRIS_ANGLE * 1.25, 15), np.linspace(IRIS_ANGLE * 1.25, math.radians(76), 13)[1:]]
    m = 48
    P, N, U = [], [], []
    h = lambda a: BULGE * np.where(
        a < IRIS_ANGLE * 1.15, np.cos(np.clip(a / (IRIS_ANGLE * 1.15), 0, 1) * np.pi / 2) ** 1.5, 0
    )
    for a in rings:
        slope = (h(a + 1e-4) - h(max(0, a - 1e-4))) / (1e-4 + min(a, 1e-4)) / r
        for k in range(m):
            t = 2 * np.pi * k / m
            d = np.array([math.sin(a) * math.cos(t), math.sin(a) * math.sin(t), math.cos(a)])
            o = np.array([math.cos(a) * math.cos(t), math.cos(a) * math.sin(t), -math.sin(a)])
            n = d - o * slope * 4.6
            P.append(E.c + d * (r + h(a)))
            N.append(n / np.linalg.norm(n))
            side = 1 if E.S == 'R' else -1
            # the tear duct is on the left of the picture: towards the nose
            U.append((0.5 + 0.5 * a / SPAN * math.cos(t) * side, 0.5 - 0.5 * a / SPAN * math.sin(t)))
    T = []
    for i in range(len(rings) - 1):
        for k in range(m):
            a, b, c, d = i * m + k, i * m + (k + 1) % m, (i + 1) * m + k, (i + 1) * m + (k + 1) % m
            T += [[a, c, d]] + ([[a, d, b]] if i else [])
    return np.array(P), np.array(N), np.array(U), np.array(T)


def strip(E, rows, up, lift):
    """A band along a lid on the eyeball; rows: angles from its edge towards the opening (negative: under the lid), v of each."""
    xs = np.linspace(E.lo_ - 0.0006, E.hi_ + 0.0006, 41)
    P, N, U, X = [], [], [], []
    for x in xs:
        e = E.at(x, E.U if up else E.L)
        room = max(0, E.at(x, E.gap))
        for a, v in rows:
            p = e - (a if a < 0 else min(a, room * 0.95)) * (1 if up else -1)
            rr = math.sqrt(max(1e-9, (E.r + lift) ** 2 - x * x))
            d = np.array([x, rr * math.sin(p), rr * math.cos(p)])
            P.append(E.c + d)
            N.append(d / np.linalg.norm(d))
            U.append((0.02 + 0.96 * (x - xs[0]) / (xs[-1] - xs[0]), 0.02 + 0.96 * v))
            X.append(x)
    m = len(rows)
    T = []
    for i in range(len(xs) - 1):
        for k in range(m - 1):
            a, b, c, d = i * m + k, i * m + k + 1, (i + 1) * m + k, (i + 1) * m + k + 1
            T += [[a, c, d], [a, d, b]]
    return np.array(P), np.array(N), np.array(U), np.array(T), np.array(X)


def build(path, dump, out, look):
    global IRIS_ANGLE, DUCT
    H = Head(path, dump)
    F = H.F
    j = F.j
    B = bytearray(F.B[: j['buffers'][0]['byteLength']])
    sk = j['skins'][0]
    slot = {F.names[n]: i for i, n in enumerate(sk['joints'])}
    head = slot['head']
    E = {S: Eye(H, S) for S in 'RL'}
    r = E['R'].r
    IRIS_ANGLE = look.get('iris', IRIS) / r
    nose = min(-E['R'].lo_, E['L'].hi_)
    DUCT = math.asin(min(0.99, (nose - 0.0036) / r))
    at = {'jaw': H.at['MJaw']}
    for S in 'RL':
        e = E[S]
        for n in ('eye_', 'lid_top_', 'lid_fold_', 'lid_bottom_'):
            at[n + S] = e.c
        at['brow_inner_' + S] = H.at[S + 'InnerEyebrow']
        at['brow_outer_' + S] = H.at[S + 'OuterEyebrow']
        at['mouth_corner_' + S] = H.at[S + 'MouthCorner']
    names = list(at)
    W0 = np.linalg.inv(acc(j, F.B, sk['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1).astype(float))
    hn = sk['joints'][head]
    Hm = W0[head]

    def put(a, kind=None, target=None):
        a = np.ascontiguousarray(a)
        while len(B) % 4:
            B.append(0)
        v = {'buffer': 0, 'byteOffset': len(B), 'byteLength': a.nbytes}
        B.extend(a.tobytes())
        j['bufferViews'].append(v)
        ty = {np.dtype('<f4'): 5126, np.dtype('u1'): 5121, np.dtype('<u4'): 5125}[a.dtype]
        c = {
            'bufferView': len(j['bufferViews']) - 1,
            'componentType': ty,
            'count': len(a),
            'type': {1: 'SCALAR', 2: 'VEC2', 3: 'VEC3', 4: 'VEC4', 16: 'MAT4'}[1 if a.ndim == 1 else a.shape[1]],
        }
        if kind == 'P':
            c.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        j['accessors'].append(c)
        return len(j['accessors']) - 1

    ib = [acc(j, F.B, sk['inverseBindMatrices']).astype('<f4')]
    for n in names:
        q = m2q(Hm[:3, :3].T)
        t = Hm[:3, :3].T @ (at[n] - Hm[:3, 3])
        j['nodes'].append({'name': n, 'translation': t.tolist(), 'rotation': q.tolist()})
        j['nodes'][hn].setdefault('children', []).append(len(j['nodes']) - 1)
        sk['joints'].append(len(j['nodes']) - 1)
        slot[n] = len(sk['joints']) - 1
        M = np.eye(4)
        M[:3, 3] = -at[n]
        ib.append(M.T.reshape(1, 16).astype('<f4'))
    sk['inverseBindMatrices'] = put(np.concatenate(ib))

    def four(base_J, base_W, share):
        """Shares of facial joints instead of the head's; the strongest four."""
        n = len(base_J)
        A = np.zeros((n, len(slot)))
        np.add.at(A, (np.arange(n)[:, None], base_J), base_W)
        hs = A[:, head].copy()
        tot = sum(share.values()) if share else 0
        over = np.maximum(1, tot)
        for k, w in share.items():
            A[:, slot[k]] += hs * w / over
        A[:, head] = hs * (1 - tot / over)
        o = np.argsort(-A, axis=1)[:, :4]
        w = np.take_along_axis(A, o, 1)
        w /= w.sum(1, keepdims=True)
        return np.where(w > 0, o, 0).astype('u1'), w.astype('<f4')

    s = lambda *n: sum(H.S[:, H.names.index(q)] * f for q, f in n)

    def features():
        sh = {}
        jaw = s(
            ('MJaw', 1),
            ('MBottomLip', 1),
            ('MTongue', 1),
            ('LMouthBottom', 1),
            ('RMouthBottom', 1),
            ('LMouthCorner', 0.45),
            ('RMouthCorner', 0.45),
            ('LMasseter', 0.35),
            ('RMasseter', 0.35),
        )
        sh['jaw'] = np.clip(jaw, 0, 1)
        for S in 'RL':
            half = soft((1 if S == 'R' else -1) * H.P[:, 0], -0.008, 0.008)
            sh['brow_inner_' + S] = s((S + 'InnerEyebrow', 1)) + s(('MMiddleEyebrow', 1)) * half
            sh['brow_outer_' + S] = s((S + 'OuterEyebrow', 1))
            sh['mouth_corner_' + S] = 0.55 * s((S + 'MouthCorner', 1)) + s((S + 'Caninus', 0.6), (S + 'Cheek', 0.3))
        return sh

    sh = features()
    lids = {}
    for S in 'RL':
        a, b = E[S].shares(H.P)
        skin = ~(H.eye['R'] | H.eye['L'])[H.w]
        a, b = a * skin, b * skin
        lids[S] = (a, b)
        keep = 1 - np.clip(sum(lid_weights(a, S).values()) + b, 0, 1)
        for k in sh:
            sh[k] = sh[k] * keep
        sh.update(lid_weights(a, S))
        sh['lid_bottom_' + S] = b
    J, W = four(H.J, H.W, sh)
    p = H.p
    gone = (H.eye['R'] | H.eye['L'])[H.w]
    I = H.I[~gone[H.I].any(1)]
    used = np.unique(I)
    new = np.zeros(len(H.P), int)
    new[used] = np.arange(len(used))
    for k, i in list(p['attributes'].items()):
        p['attributes'][k] = put(acc(j, F.B, i)[used], 'P' if k == 'POSITION' else None)
    p['attributes']['JOINTS_0'] = put(J[used])
    p['attributes']['WEIGHTS_0'] = put(W[used])
    p['indices'] = put(new[I].ravel().astype('<u4'))
    tree = cKDTree(H.P[used])
    for q in j['meshes'][0]['primitives']:
        nm = j['materials'][q['material']]['name']
        if nm not in ('lashes', 'stud'):
            continue
        a = q['attributes']
        P = acc(j, F.B, a['POSITION']).astype(float)
        J0, W0_ = acc(j, F.B, a['JOINTS_0']).astype(int), acc(j, F.B, a['WEIGHTS_0']).astype(float)
        if nm == 'stud':
            k = np.full(len(P), tree.query(P.mean(0))[1])
            a['JOINTS_0'] = put(J[used][k])
            a['WEIGHTS_0'] = put(W[used][k])
            continue
        sh = {}
        for S in 'RL':
            e = E[S]
            x = P[:, 0] - e.c[0]
            mine = (P[:, 0] > 0) == (S == 'R')
            phi = np.arctan2(P[:, 1] - e.c[1], P[:, 2] - e.c[2])
            up = phi > (e.at(x, e.U) + e.at(x, e.L)) / 2
            a_ = np.where(mine & up, e.at(x, e.top) / math.radians(CLOSE), 0)
            sh.update(lid_weights(a_, S))
            sh['lid_bottom_' + S] = np.where(mine & ~up, e.at(x, e.low) / math.radians(CLOSE_LOW), 0)
        a['JOINTS_0'], a['WEIGHTS_0'] = map(put, four(J0, W0_, sh))
    # winding like the skin's
    T = H.I[::7]
    g = np.cross(H.P[T[:, 1]] - H.P[T[:, 0]], H.P[T[:, 2]] - H.P[T[:, 0]])
    way = np.sign((g * H.N[T[:, 0]]).sum())

    def add(name, parts, material):
        P = np.concatenate([q[0] for q in parts])
        N = np.concatenate([q[1] for q in parts])
        U = np.concatenate([q[2] for q in parts])
        T = []
        o = 0
        for q in parts:
            t = q[3]
            g = np.cross(q[0][t[:, 1]] - q[0][t[:, 0]], q[0][t[:, 2]] - q[0][t[:, 0]])
            f = np.sign((g * q[1][t[:, 0]]).sum())
            T.append((t if f == way else t[:, ::-1]) + o)
            o += len(q[0])
        J_ = np.concatenate([q[4] for q in parts])
        W_ = np.concatenate([q[5] for q in parts])
        j['materials'].append(dict(material, name=name))
        j['meshes'][0]['primitives'].append(
            {
                'attributes': {
                    'POSITION': put(P.astype('<f4'), 'P'),
                    'NORMAL': put(N.astype('<f4')),
                    'TEXCOORD_0': put(U.astype('<f4')),
                    'JOINTS_0': put(J_.astype('u1')),
                    'WEIGHTS_0': put(W_.astype('<f4')),
                },
                'indices': put(np.concatenate(T).ravel().astype('<u4')),
                'material': len(j['materials']) - 1,
            }
        )

    def texture(im):
        b = io.BytesIO()
        im.save(b, 'PNG')
        b = b.getvalue()
        while len(B) % 4:
            B.append(0)
        j['bufferViews'].append({'buffer': 0, 'byteOffset': len(B), 'byteLength': len(b)})
        B.extend(b)
        j['images'].append({'bufferView': len(j['bufferViews']) - 1, 'mimeType': 'image/png'})
        j['textures'].append({'source': len(j['images']) - 1, 'sampler': 0})
        return {'index': len(j['textures']) - 1}

    balls = []
    for S in 'RL':
        q = eyeball(E[S])
        n = len(q[0])
        jj = np.zeros((n, 4), int)
        jj[:, 0] = slot['eye_' + S]
        ww = np.zeros((n, 4))
        ww[:, 0] = 1
        balls.append((*q, jj, ww))
    pic = iris(1024, look['outer'], look['inner'], look['dark'], look['pupil'], 7)
    add(
        'eye',
        balls,
        {
            'pbrMetallicRoughness': {'baseColorTexture': texture(pic), 'metallicFactor': 0, 'roughnessFactor': 0.15},
            'extras': {'eye': {'iris': round(0.5 * IRIS_ANGLE / SPAN, 4)}},
        },
    )
    d = math.radians

    def on_lid(e, x, up):
        n = len(x)
        base = np.full((n, 4), 0)
        base[:, 0] = head
        w = np.zeros((n, 4))
        w[:, 0] = 1
        S = e.S
        return four(
            base,
            w,
            lid_weights(e.at(x, e.top) / d(CLOSE), S) if up else {'lid_bottom_' + S: e.at(x, e.low) / d(CLOSE_LOW)},
        )

    parts = []
    for S in 'RL':
        for up, rows in (
            (True, [(d(-7), 0), (0, 0.12), (d(3), 0.3), (d(7), 0.52), (d(13), 0.76), (d(21), 1)]),
            (False, [(d(-5), 0.30), (0, 0.42), (d(2.5), 0.62), (d(5), 0.8), (d(8), 1)]),
        ):
            q = strip(E[S], rows, up, 3.4e-4)
            parts.append((*q[:4], *on_lid(E[S], q[4], up)))
    n = 64
    v = (np.arange(n) + 0.5) / n
    a = 0.88 * (1 - soft(v, -0.1, 0.97)) ** 0.9
    im = np.zeros((n, n, 4), np.uint8)
    im[..., :3] = (26, 12, 10)
    u = (np.arange(n) + 0.5) / n
    im[..., 3] = (
        255 * np.clip(a[:, None] * np.minimum(1, 0.8 + 0.2 * soft(np.minimum(u, 1 - u), 0, 0.12))[None, :], 0, 1)
    ).astype(np.uint8)
    add(
        'eye shade',
        parts,
        {
            'alphaMode': 'BLEND',
            'doubleSided': True,
            'pbrMetallicRoughness': {
                'baseColorTexture': texture(Image.fromarray(im)),
                'metallicFactor': 0,
                'roughnessFactor': 1,
            },
            'extras': {'eyeShade': True},
        },
    )
    parts = []
    for S in 'RL':
        q = strip(E[S], [(d(-2), 0), (d(0.6), 0.35), (d(1.9), 0.7), (d(3.4), 1)], False, 4.2e-4)
        N = q[1].copy()
        v = q[2][:, 1]
        N[:, 1] += 0.9 * (1 - v)
        N /= np.linalg.norm(N, axis=1, keepdims=True)
        parts.append((q[0], N, q[2], q[3], *on_lid(E[S], q[4], False)))
    im = np.zeros((n, n, 4), np.uint8)
    im[..., :3] = (214, 176, 168)
    v = (np.arange(n) + 0.5) / n
    im[..., 3] = (255 * (0.30 * (1 - soft(v, 0.45, 1)))[:, None] * np.ones(n)).astype(np.uint8)
    add(
        'tear',
        parts,
        {
            'alphaMode': 'BLEND',
            'doubleSided': True,
            'pbrMetallicRoughness': {
                'baseColorTexture': texture(Image.fromarray(im)),
                'metallicFactor': 0,
                'roughnessFactor': 0.10,
            },
        },
    )
    while len(B) % 4:
        B.append(0)
    j['buffers'][0]['byteLength'] = len(B)
    # leave out what is no longer used
    use = set()
    for m in j['meshes']:
        for q in m['primitives']:
            use |= set(q['attributes'].values()) | {q['indices']}
    for a in j['animations']:
        for q in a['samplers']:
            use |= {q['input'], q['output']}
    use.add(sk['inverseBindMatrices'])

    def refs(o):
        if isinstance(o, dict):
            for k, v in o.items():
                if k in ('POSITION', 'JOINTS_0', 'WEIGHTS_0', 'FREEDOM') and isinstance(v, int):
                    use.add(v)
                else:
                    refs(v)
        elif isinstance(o, list):
            for v in o:
                refs(v)

    refs(sk.get('extras', {}))
    views = sorted({j['accessors'][i]['bufferView'] for i in use} | {i['bufferView'] for i in j['images']})
    C = bytearray()
    vm = {}
    for i in views:
        v = j['bufferViews'][i]
        o = v.get('byteOffset', 0)
        while len(C) % 4:
            C.append(0)
        vm[i] = len(vm)
        nv = dict(v, byteOffset=len(C))
        C.extend(B[o : o + v['byteLength']])
        v['new'] = nv
    ac = sorted(use)
    am = {i: k for k, i in enumerate(ac)}
    A = [dict(j['accessors'][i], bufferView=vm[j['accessors'][i]['bufferView']]) for i in ac]

    def fix(o):
        if isinstance(o, dict):
            for k, v in o.items():
                if k in ('POSITION', 'JOINTS_0', 'WEIGHTS_0', 'FREEDOM') and isinstance(v, int):
                    o[k] = am[v]
                else:
                    fix(v)
        elif isinstance(o, list):
            for v in o:
                fix(v)

    for m in j['meshes']:
        for q in m['primitives']:
            q['attributes'] = {k: am[v] for k, v in q['attributes'].items()}
            q['indices'] = am[q['indices']]
    for a in j['animations']:
        for q in a['samplers']:
            q['input'], q['output'] = am[q['input']], am[q['output']]
    sk['inverseBindMatrices'] = am[sk['inverseBindMatrices']]
    fix(sk.get('extras', {}))
    for i in j['images']:
        i['bufferView'] = vm[i['bufferView']]
    j['bufferViews'] = [j['bufferViews'][i]['new'] for i in views]
    j['accessors'] = A
    while len(C) % 4:
        C.append(0)
    j['buffers'][0]['byteLength'] = len(C)
    h = json.dumps(j, separators=(',', ':'), ensure_ascii=False).encode()
    h += b' ' * (-len(h) % 4)
    open(out, 'wb').write(
        struct.pack('<III', 0x46546C67, 2, 28 + len(h) + len(C))
        + struct.pack('<II', len(h), 0x4E4F534A)
        + h
        + struct.pack('<II', len(C), 0x004E4942)
        + bytes(C)
    )
    print(' ', out, len(sk['joints']), 'joints', round((28 + len(h) + len(C)) / 1e6, 2), 'MB')


# Colours in linear light: outer part of the iris, ring around the pupil, rim; pupil as a share of the iris.
EYES = {
    'lady': dict(outer=(0.056, 0.064, 0.063), inner=(0.125, 0.074, 0.024), dark=(0.010, 0.012, 0.014), pupil=0.40),
    'explorer': dict(outer=(0.072, 0.084, 0.052), inner=(0.092, 0.074, 0.030), dark=(0.012, 0.014, 0.010), pupil=0.33),
}
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--shares', required=True, help='written by face_shares.py from the avatar')
    parser.add_argument('--eyes', choices=sorted(EYES), required=True)
    parser.add_argument('figure')
    parser.add_argument('output')
    args = parser.parse_args()
    build(args.figure, args.shares, args.output, EYES[args.eyes])
