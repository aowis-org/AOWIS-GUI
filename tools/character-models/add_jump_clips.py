"""Adds the clips "jump" (on the spot) and "leap", "leap_mirrored" (out of a run) to a figure.

Takes any GLB with the joint names of explorer.glb and recordings of the CMU
motion capture database as BVH, each with the seconds at which the feet leave
the ground and touch it again. The height of the flight is taken out, because
Render lifts the figure: what is left is how the body moves about its own way.
Render finds the moments of taking off and landing in the clips' extras. "leap"
takes off with the left foot and lands on the right one. README.md names the sources.

    python3 add_jump_clips.py --stand 13_41.bvh 1.50 2.04 --run 127_21.bvh 0.65 1.07 in.glb out.glb
"""

import argparse

import numpy as np
import scipy.ndimage as nd

import add_crawl_clips as base

RATE = 30.0
GRAVITY = 9.81
MIRROR = np.diag([-1.0, 1.0, 1.0])


def source(path, times, facing):
    """Turns and places of a recording at these seconds, facing +Z at one of them, mirrored into our axes."""
    names, R, P, P0, dt = base.cmu(path)
    R, P = R[1:], P[1:]  # the first frame is the rest pose
    ix = {n: i for i, n in enumerate(names)}
    at = np.clip(np.round(np.asarray(times) / dt).astype(int), 0, len(R) - 1)
    k = int(round(facing / dt))
    forwards = np.cross(P[k, ix['LeftUpLeg']] - P[k, ix['RightUpLeg']], [0, 1, 0])
    U = base.ry(np.array([-np.arctan2(forwards[0], forwards[2])]))[0]
    scale = 1 / np.linalg.norm(P0[ix['LeftLeg']] - P0[ix['LeftFoot']])
    floor = np.percentile(P[..., 1].min(1), 10)
    places = (P[at] - [0, floor, 0]) @ U.T * scale @ base.MIR
    turns = {n: base.mir(U @ R[at][:, ix[n]]) for n in names}
    rest = {n: np.eye(3) for n in names}
    return base.CMU, rest, turns, {n: P0[ix[n]] * scale @ base.MIR for n in names}, {n: places[:, ix[n]] for n in names}


def pitch(T, name, turns):
    """How far a joint leans forwards against the rest pose, in radians."""
    up = turns @ T.R0[name].T @ np.array([0.0, 1.0, 0.0])
    return np.arctan2(up[:, 2], up[:, 1])


def leaning(T, path, off, on, clip):
    """How much hips and head of the recorded person, markers included, lean further than the figure's in `clip`."""
    dt = base.cmu(path)[4]
    times = np.arange(0.0, (len(base.cmu(path)[2]) - 2) * dt, 0.05)
    m, rest, turns, rp, wp = source(path, times, 0.5 * (off + on))
    G = T.turns((m, rest, turns, rp, wp, None))
    shin = np.linalg.norm(T.P0['calf_L'] - T.P0['foot_L'])
    speed = np.linalg.norm(np.gradient(wp['Hips'], 0.05, axis=0), axis=1) * shin
    grounded = (times < off - 0.1) | (times > on + 0.1)
    if clip == 'idle':
        height = np.where(grounded & (speed < 0.4), wp['Hips'][:, 1], 0.0)
        use = height > 0.97 * height.max()
    else:
        use = grounded & (speed > 1.5)
    f = T.f
    W = f.world(clip, np.linspace(0.0, f.dur(clip), 20, endpoint=False))
    result = {}
    for n in ('pelvis', 'head'):
        own = W[:, f.ix[n], :3, :3] / np.linalg.norm(W[:, f.ix[n], :3, :3], axis=-2, keepdims=True)
        result[n] = np.median(pitch(T, n, G[n][use])) - np.median(pitch(T, n, own))
    print('   leans further by [deg]:', {n: round(float(np.degrees(a)), 1) for n, a in result.items()}, 'in', use.sum(), 'poses')
    return result


def mirrored(T, G, P):
    other = lambda n: n[:-1] + {'L': 'R', 'R': 'L'}[n[-1]] if n.endswith(('_L', '_R')) else n
    turned = {n: MIRROR @ G[other(n)] @ T.R0[other(n)].T @ MIRROR @ T.R0[n] for n in G}
    return turned, T.places(turned, P['pelvis'] @ MIRROR)


def motion(T, path, off, on, before, after, spot, upright):
    """Poses from `before` seconds ahead of taking off until `after` seconds past landing."""
    frames = int(round((before + on - off + after) * RATE)) + 1
    times = off - before + np.arange(frames) / RATE
    m, rest, turns, rp, wp = source(path, times, 0.5 * (off + on))
    shin = np.linalg.norm(T.P0['calf_L'] - T.P0['foot_L'])
    wp = {n: p * shin for n, p in wp.items()}
    G = T.turns((m, rest, turns, rp, wp, None))
    for n, R in G.items():  # noise of the markers
        q = base.m2q(R)
        for i in range(1, frames):
            q[i] *= 1 if q[i] @ q[i - 1] >= 0 else -1
        G[n] = base.q2m(base.unit(nd.gaussian_filter1d(q, 0.6, axis=0, mode='nearest')))
    lean = leaning(T, path, off, on, 'idle' if spot else 'run')
    for n, which, share in (('pelvis', 'pelvis', 1.0), ('spine', 'pelvis', 1.0), ('neck', 'head', 0.5), ('head', 'head', 1.0)):
        G[n] = base.rx(-np.degrees(lean[which]) * share * upright)[:1] @ G[n]
    pelvis = wp['Hips'].copy()
    flying = np.clip((times - off) / (on - off), 0.0, 1.0)
    if spot:
        # The feet stay below him where they stand.
        feet = 0.5 * (wp['LeftFoot'] + wp['RightFoot'])
        start = np.array([np.interp(off, times, feet[:, k]) for k in (0, 2)])
        end = np.array([np.interp(on, times, feet[:, k]) for k in (0, 2)])
        pelvis[:, [0, 2]] -= start + (end - start) * flying[:, None]
    else:
        k = (times >= off) & (times <= on)
        for axis in (0, 2):
            line = np.polyfit(times[k], pelvis[k, axis], 1)
            pelvis[:, axis] -= np.polyval(line, times)
            pelvis[:, axis] = np.clip(pelvis[:, axis], -0.12, 0.12)
    air = on - off
    pelvis[:, 1] -= 0.5 * GRAVITY * (air / 2) ** 2 * 4 * flying * (1 - flying)
    # On the ground the lowest foot stands on it; the correction changes evenly in between.
    low = base.lowest(T, G, T.places(G, pelvis), base.GROUPS)
    low = np.minimum(low['foot_L'], low['foot_R'])
    ground = (times <= off + 0.5 / RATE) | (times >= on - 0.5 / RATE)
    pelvis[:, 1] -= nd.gaussian_filter1d(np.interp(times, times[ground], low[ground]), 0.8, mode='nearest')
    P = T.places(G, pelvis)
    low = base.lowest(T, G, P, base.GROUPS)
    low = np.minimum(low['foot_L'], low['foot_R'])
    print('   %s: %d poses, feet [mm] on the ground %d..%d, in the air %d..%d' % (path, frames, *(1000 * np.array(
        [low[ground].min(), low[ground].max(), low[~ground].min(), low[~ground].max()]))))
    return G, P


def keys(T, G, P):
    """Local turns and places per joint of the file; fingers as they are when he stands."""
    f = T.f
    standing = f.local('idle', np.array([0.0]))[1][0]
    result = {}
    for n in T.bones:
        parent = f.par[f.ix[n]]
        above = f.names[parent] if parent >= 0 else None
        q = base.m2q(np.swapaxes(G[above], -1, -2) @ G[n] if above else G[n])
        if n.startswith('finger'):
            q = np.tile(standing[f.ix[n]], (len(q), 1))
        for i in range(1, len(q)):
            q[i] *= 1 if q[i] @ q[i - 1] >= 0 else -1
        if n.startswith('finger'):
            q = q[[0, -1]]
        result[n, 'rotation'] = q
        if n == 'pelvis' or n.startswith(('clavicle', 'thigh')):
            result[n, 'translation'] = np.einsum('nji,nj->ni', G[above], P[n] - P[above]) if above else P[n]
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name, text in (('--stand', 'a jump on the spot'), ('--run', 'a jump out of a run, from the left foot to the right one')):
        parser.add_argument(name, nargs=3, required=True, metavar=('BVH', 'OFF', 'ON'), help=text)
    parser.add_argument('--run-upright', type=float, default=1.0, help='share of the recorded lean of the hips to take out of the run')
    parser.add_argument('figure')
    parser.add_argument('output')
    args = parser.parse_args()
    T = base.Target(args.figure)
    clips = {}
    for name, (path, off, on), before, after in (('jump', args.stand, 0.30, 0.60), ('leap', args.run, 0.10, 0.25)):
        off, on = float(off), float(on)
        G, P = motion(T, path, off, on, before, after, name == 'jump', 1.0 if name == 'jump' else args.run_upright)
        extras = {'takeoffS': before, 'landingS': round(before + on - off, 4)}
        clips[name] = (keys(T, G, P), extras)
        if name == 'leap':
            clips['leap_mirrored'] = (keys(T, *mirrored(T, G, P)), extras)
    base.write(args.figure, args.output, {n: (k, RATE, e) for n, (k, e) in clips.items()})
