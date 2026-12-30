#!/usr/bin/env python3
"""The session recording of ViceLua Tuner (fg_record=1, "Session Recording" on the page, src/vt/fg_rec.h) on a computer: fetches it, checks it and writes one report in plain English.

  python3 read_record.py fetch  IP[:6160] FOLDER [--which N]         fetches the newest one that is finished (or number N), piece by piece -> record-DATE.bin, .html, .json
  python3 read_record.py list   IP[:6160]                            what is on the console
  python3 read_record.py report record.bin [--against other.bin]     the report: record.html and record.json next to it (--out NAME: somewhere else). With another recording: the same streets in both
Also takes a trace of fg_measure (trace.bin): then without threads, heat, places and marks.

Only addresses of the local network are taken, and nothing is sent anywhere. Only the standard library, numpy and read_trace.py next to this file."""
import argparse, html, json, os, struct, sys, time, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import read_trace as lt

MAGIC, HEAD, ROOM = b'VGB1', 32, 8160
KIND = {1: 'text', 2: 'note', 3: 'set', 4: 'mark', 5: 'second', 6: 'frames', 7: 'image', 8: 'place', 9: 'queues', 10: 'map', 11: 'detail', 12: 'cpu', 13: 'name', 14: 'state', 15: 'clocks', 16: 'source', 17: 'change'}
PROOF = {'measured': 'checked, measured', 'held': 'checked, the game holds it', 'saved': 'saved', 'later': 'when the game is opened', 'unused': 'changes nothing now', 'no': 'did not take'}
SETTINGS = {'fg': 'Frame rate', 'fg_mode': 'Mode', 'reflex': 'Input lag', 'motion_blur': 'Motion blur', 'low_shadows': 'Shadows', 'low_reflections': 'Reflections',
            'low_volumetric': 'Clouds & fog', 'low_bvh': 'Ray tracing', 'lod_scale': 'Draw distance', 'dark_edges': 'Dark bands', 'preset': 'Color profile',
            'saturation': 'Saturation', 'exposure': 'Exposure', 'color_temp': 'Color temperature', 'bloom': 'Bloom', 'no_vignette': 'Vignette', 'res_pct': 'Internal resolution',
            'fps': 'Real FPS cap', 'fg_enhanced_hud': 'Extra HUD protection', 'fg_sharpness': 'Sharpness', 'fg_depth_fx': 'Depth effect',
            'fg_dof_focus': 'Focus distance', 'atw': 'Camera turn prediction', 'auto_fps': 'Dynamic draw distance', 'fg_copy': 'Ghosting reduction', 'fg_climb': 'Auto step-up',
            'fg_image': 'Enhanced image', 'fg_tune': 'Heavy-scene pacing', 'fg_queue': 'Fast GPU queue', 'fg_measure': 'Frame pacing monitor', 'shortcuts': 'Controller shortcuts',
            'tv_msgs': 'TV notifications', 'fg_ui': 'Sharp text and map', 'fg_record_grab': 'Save the frame data with every mark'}      # as vt_say.h calls them
GAIN = ['', 'ends sooner', 'ends later', 'less than 1 ms', 'the GPU was not the brake', 'not at rest', 'another road', 'too uneven', 'something else changed']      # enum gn_r in vt_gain.h
LEVELS = {'low_shadows': ['original', 'low', 'very low', 'minimum', 'no ray tracing']}
LEVEL = lambda k, v: (LEVELS.get(k, ['original', 'light'])[v:v + 1] or [str(v)])[0]
SOURCES = ['threads', 'names', 'cores', 'states', 'clocks', 'core clocks', 'power', 'heat']
SOURCE_NAMES = ['threads', 'names', 'allowed cores', 'waits', 'clocks', 'clocks of the cores', 'power', 'temperature']       # the same, as the report says them
FRAMES = [('execs', '<u2'), ('ix', '<u2'), ('exec_us', '<u4'), ('eop', '<u4')]
IMAGE = [('seq', '<u2'), ('rho', '<u2'), ('how', 'u1'), ('used', 'u1'), ('more', 'u1'), ('all', 'u1'), ('reticle', '<u4', 2), ('text', '<u4'), ('tell', '<u4', 4)]
PLACE = [('ms', '<u4'), ('at', '<f4', 3), ('to', '<i2', 3), ('deg', '<u2')]
DETAIL = [('ms', '<u4'), ('eop', '<u4'), ('buttons', '<u4'), ('ix', '<u2'), ('execs', '<u2'), ('done', '<u2'), ('seq', '<u2'), ('flips', '<u2'), ('held', 'u1'), ('look', 'u1')]
SECOND = [('ms', '<u4')] + [(k, '<u4') for k in 'ix pad_us execs dcb sf pads flips seq made skipped'.split()] + [('fps', '<u2'), ('height', '<u2')] + \
         [(k, 'u1') for k in 'world copies copies_state shaders masks trial queue pace focus how'.split()] + [('hour', 'u1', 3), ('sky_ok', 'u1'), ('sky', '<u4', 3), ('looks', '<u2'), ('reads', '<u2'),
          ('bytes', '<u4'), ('us', '<u4'), ('worst', '<u2'), ('gap', '<u2'), ('file', '<u4'), ('lost', '<u4')]
STATE = [('tid', '<u4'), ('stat', 'u1'), ('on', 'u1'), ('last', 'u1'), ('prio', 'u1'), ('waits', 'S6'), ('gave', '<u2'), ('lost', '<u2')]
USE = [('tid', '<u4'), ('all', '<u2'), ('sys', '<u2')]
STAT = {1: 'being born', 2: 'running', 3: 'waiting', 4: 'stopped', 6: 'waiting', 7: 'waiting for a lock'}
WHY = ['you turned it off', 'the game was closed', 'three hours', 'the limit of its size', 'the disk was nearly full', 'it could not be written', 'there was no game']
MARK_NOTE = ('momento', 'Recording: moment')    # the notice of a mark itself, as the console wrote it on the TV: versions up to 1.1 in Spanish, then fg_rec_bridge.h
TRIAL_NOTE = ('prueba', 'empieza')              # notices of a trial on the TV, from the versions that had trials (they wrote Spanish); later ones say it in the mark ("trial")
PACE, OURS, IDLE = 3, 4, 2
SLOW, FULL = lt.SLOW / 1000., .85               # ms per real frame from which a second counts as slow; share of a core from which a thread counts as full


# ---- the file ----
def blocks(b):
    """(seq, session, at_ms, kind, payload) of every block whose checksum is right; and how many bytes belong to none, and where"""
    o, bad, out = 0, [], []
    while o + HEAD <= len(b):
        if b[o:o + 4] == MAGIC:
            n, crc, seq, ses, at, kind, ver, lost = struct.unpack_from('<5I2HI', b, o + 4)
            if n <= ROOM and o + HEAD + n <= len(b) and zlib.crc32(b[o + HEAD:o + HEAD + n], zlib.crc32(b[o:o + 8] + bytes(4) + b[o + 12:o + HEAD])) == crc:
                out.append((seq, ses, at, kind, b[o + HEAD:o + HEAD + n], lost))
                o += HEAD + n
                continue
        p = b.find(MAGIC, o + 1)
        p = len(b) if p < 0 else p
        bad.append((o, p))
        o = p
    if o < len(b):
        bad.append((o, len(b)))
    return out, bad


class Record:
    def __init__(self, data):
        self.name, self.R, self.pieces, self.gaps, self.bad = '', {k: [] for k in KIND.values()}, [], 0, []
        self.begin, self.bytes, self.lost, self.old = 0, len(data), 0, False
        if data[:4] == struct.pack('<I', lt.MAGIC):    # a trace of fg_measure alone
            self.old = True
            self.S = lt.read(data)
            self.begin = self.S[-1].id if self.S else 0
            self.S = self.S[-1:]
            return
        B, self.bad = blocks(data)
        if not B:
            sys.exit('there is nothing in this file that can be read')
        self.begin, last, piece = B[0][1], 0, None
        for seq, ses, at, kind, p, lost in B:
            if ses != self.begin:                       # what an older file left behind its end
                continue
            self.gaps += seq != last + 1
            last, self.lost = seq, lost
            if kind == 1:
                o = 0
                while o + 8 <= len(p):
                    t, _, n, ms = struct.unpack_from('<2BHI', p, o)
                    if n < 8 or o + n > len(p):
                        break
                    if t in KIND:
                        self.R[KIND[t]].append((ms, p[o + 8:o + n]))
                    o += n
            elif kind == 2:
                tseq, off, tses, build, begin, ix, us, fl, flus, tms = struct.unpack_from('<4Ii5I', p, 0)
                body = p[56:]
                if piece and piece['key'] == (tses, tseq) and piece['off'] == off:
                    piece['b'] += body
                else:
                    if off == 0:
                        body = bytearray(body)
                    elif p[40]:                         # in the middle of a piece: it is told where it stands
                        body = bytearray(32) + struct.pack('<7I', 0x41, ix, us, fl, flus, tms, tses + tms // 1000) + p[40:56] + body
                    else:
                        continue
                    whole = piece is not None and off == 0 and piece['key'] == (tses, tseq - 1)
                    piece = dict(key=(tses, tseq), v=(piece['v'] if piece else 0) + (1 if whole else 2), begin=begin, build=build, b=bytearray(body))
                    self.pieces.append(piece)
                piece['off'] = off + len(p) - 56
        was = lt.pieces
        lt.pieces = lambda d: d
        try:
            self.S = lt.read([(t['v'], t['key'][0], 0, t['build'], bytes(t['b'])) for t in self.pieces])
        finally:
            lt.pieces = was
        self.S = [s for s in self.S if len(s.F)]

    def table(self, k, dt, joined=False):
        """records of one kind as one array; joined: each holds many entries"""
        if joined:
            b = b''.join(p for _, p in self.R[k])
            return np.frombuffer(b[:len(b) // np.dtype(dt).itemsize * np.dtype(dt).itemsize], dt)
        n = np.dtype(dt).itemsize - 4
        return np.frombuffer(b''.join(struct.pack('<I', ms) + p for ms, p in self.R[k] if len(p) == n), dt)

    def json(self, k):
        out = []
        for ms, p in self.R[k]:
            try:
                out.append((ms, json.loads(p)))
            except ValueError:
                pass
        return out

    def notes(self):
        return [(ms, p.decode('utf8', 'replace')) for ms, p in self.R['note']]


# ---- second by second ----
def seconds(r):
    """Everything on one axis: seconds since the recording began. Returns a dict of arrays, one entry per second, and the frames and flips with their times."""
    sec = r.table('second', SECOND)
    F, S, shift = [], [], []
    for s in r.S:
        F.append((s, s.F)); S.append(s.S)
    if len(sec) and r.S:                                 # the clock of the pad reads against that of the recording: the newest pad read was 0 to 40 ms old, so the smallest distance is the best
        ref = r.S[0].F['rel'][0]
        up = lambda us: ref + (us - ref + 2. ** 31) % 2. ** 32 - 2. ** 31
        ok = (sec['ix'] > 0) & (sec['how'] & 1 > 0)
        x, y, acc = [], [], None
        for ms, us in zip(sec['ms'][ok], sec['pad_us'][ok]):
            v = up(float(us))
            if acc is not None:
                v = acc + (v - acc + 2. ** 31) % 2. ** 32 - 2. ** 31
            acc = v
            x.append(ms * 1000.); y.append(v)
        off = np.percentile(np.array(x) - np.array(y), 5) if x else 0.
    else:
        off = -r.S[0].F['rel'][0] if r.S else 0.
        if r.S and r.pieces:
            m = r.S[0].marks[0]
            off = (r.pieces[0]['begin'] + m[5]) * 1000. - r.S[0].F['rel'][0]
    t = np.concatenate([(f['rel'] + off) / 1e6 for _, f in F]) if F else np.zeros(0)
    n = int(max([t.max() + 1 if len(t) else 0] + [ms / 1000 + 1 for k in ('second', 'cpu', 'note') for ms, _ in r.R[k][-1:]]) + 1)
    n = max(1, min(n, 6 * 3600))
    q = dict(n=n, off=off, t=t)
    bins = lambda x: np.clip(x.astype(int), 0, n - 1)
    sum_ = lambda i, w=None: np.bincount(i, w, n).astype(float)
    mean = lambda i, v: (lambda c: np.where(c > 0, np.bincount(i, v, n) / np.maximum(c, 1), np.nan))(np.bincount(i, None, n))
    if len(t):
        f = np.concatenate([x for _, x in F])
        q['F'] = f
        i = bins(t)
        world = f['lock']
        dt = np.concatenate([[np.nan], np.diff(f['rel'])])
        okd = np.concatenate([[False], (np.diff(f['ix']) == 1) & world[1:] & world[:-1]]) & (dt > 0) & (dt < 250000)
        q['frames'] = sum_(i[world])
        q['ms'] = mean(i[okd], dt[okd] / 1000)
        lag = world & np.isfinite(f['lag']) & (f['lag'] < 300000)
        q['lag'] = mean(i[lag], f['lag'][lag] / 1000)
        both = world & np.isfinite(f['done']) & np.isfinite(f['sub'])
        q['after'] = mean(i[both], (f['done'] - f['sub'])[both] / 1000)     # the GPU ends so long after the last commands
        q['sub'] = mean(i[both], f['sub'][both] / 1000)                     # pad read to last commands
        q['wait'] = mean(i[world & np.isfinite(f['wait'])], f['wait'][world & np.isfinite(f['wait'])] / 1000)
        pas = world & np.isfinite(f['pass'])
        q['pass'] = mean(i[pas], f['pass'][pas] / 1000)
        s = np.concatenate(S)
        ts = (s['t'] + off) / 1e6
        k = bins(ts)
        rep, vb = lt.repeats(s)
        q['repeats'], q['freezes'] = sum_(k, rep), sum_(k, lt.frozen(s).astype(float))
        real = (s['buf'] <= 1) & (s['n'] > 0)
        tr, pr = ts[real], s['part'][real]
        d = np.diff(tr) * 1000
        good = (np.diff(pr) == 0) & (d < 100)
        off9 = good & (np.abs(d - 2 * lt.VBR / 1000) > 9)
        q['uneven'] = sum_(bins(tr[1:][off9]))
        g = [x for z in r.S for x in z.G]
        if g:
            g = np.array(g, lt.G_DT)
            w = np.isfinite(g['run'])
            q['run'] = mean(bins((g['t'][w] + off) / 1e6), g['run'][w] / 1000)
            q['G'] = g
    for k in ('frames', 'ms', 'lag', 'after', 'sub', 'wait', 'pass', 'repeats', 'freezes', 'uneven', 'run'):
        q.setdefault(k, np.full(n, np.nan))
    q['play'] = q['frames'] >= 10
    q['slow'] = q['play'] & (q['ms'] >= SLOW)
    q['fast'] = q['play'] & (q['ms'] < 33.8)
    q['sec'] = sec
    return q


# ---- the threads ----
def threads(r, q):
    """per second: share of every listed thread; load of the cores; who is who"""
    who = {}
    for _, p in r.R['name']:
        if len(p) == 52:
            tid, pid, what, cores, ok = struct.unpack_from('<2IB3xII', p, 0)
            who[tid] = dict(tid=tid, pid=pid, what=what, cores=cores if ok else who.get(tid, {}).get('cores'), name=p[20:].split(b'\0')[0].decode('utf8', 'replace'))
    T = dict(who=who, share={}, busy=np.full((q['n'], 16), np.nan), full=[None] * q['n'], call=[], ours=np.full(q['n'], np.nan), threads=0)
    for ms, p in r.R['cpu']:
        if len(p) < 44:
            continue
        wall, n, call, k, units, pid_ok, game = struct.unpack_from('<IHH4B', p, 0)
        s = min(q['n'] - 1, max(0, int((ms - wall / 2000.) / 1000)))
        busy = np.frombuffer(p, '<u2', 16, 12).astype(float)
        T['busy'][s] = np.where(busy > 10000, np.nan, busy / 10000)
        u = np.frombuffer(p, USE, k, 44)
        T['call'].append(call); T['threads'] = max(T['threads'], n)
        mine = 0.
        for j, x in enumerate(u):
            a = T['share'].setdefault(int(x['tid']), np.full(q['n'], np.nan))
            a[s] = x['all'] / 10000.
            mine += x['all'] / 10000. if who.get(int(x['tid']), {}).get('what') == OURS else 0.
        T['ours'][s] = mine
        if game:
            T['full'][s] = (int(u[0]['tid']), u[0]['all'] / 10000.)
    T['states'] = {}
    for ms, p in r.R['state']:
        if len(p) >= 8:
            for x in np.frombuffer(p, STATE, min(p[4], (len(p) - 8) // 18), 8):
                T['states'].setdefault(int(x['tid']), []).append((ms / 1000., int(x['stat']), int(x['last']), x['waits'].decode('latin1').strip(), int(x['gave']), int(x['lost'])))
    return T


def thread_name(T, tid):
    w = T['who'].get(tid, {})
    return w.get('name') or f'thread {tid}'


def brake(q, T):
    """What held each slow second back: a word, and for the processor which thread"""
    out = {}
    for s in np.flatnonzero(q['slow']):
        a, f, b = q['after'][s], T['full'][s], T['busy'][s]
        load = np.nanmean(b[:13]) if np.isfinite(b[:13]).any() else np.nan
        if np.isfinite(a) and a > 4.:
            out[s] = ('graphics card', None)
        elif f and f[1] >= FULL:
            out[s] = ('one thread full', f[0])
        elif np.isfinite(load) and load > .92:
            out[s] = ('the whole processor full', None)
        elif f:
            out[s] = ('the game waits, no thread full', f[0])
        elif np.isfinite(a):
            out[s] = ('processor, thread not known', None)
        else:
            out[s] = ('not known', None)
    return out


# ---- the places ----
def places(r, q, side=50.):
    p = r.table('place', PLACE, True)
    if not len(p):
        return None
    s = np.clip((p['ms'] / 1000.).astype(int), 0, q['n'] - 1)
    at = np.full((q['n'], 3), np.nan); to = np.zeros((q['n'], 3))
    at[s] = p['at']; to[s] = p['to'] / 32000.
    ok = np.isfinite(at[:, 0]) & q['play'] & np.isfinite(q['ms'])
    cell = np.full((q['n'], 3), -9999)
    cell[ok, :2] = np.floor(at[ok, :2] / side)
    cell[ok, 2] = np.round(np.arctan2(to[ok, 1], to[ok, 0]) / (np.pi / 2)).astype(int) % 4        # which way he looks: four quarters
    step = np.linalg.norm(np.diff(at, axis=0), axis=1)
    speed = np.concatenate([[np.nan], step])
    return dict(at=at, ok=ok, cell=cell, speed=np.where(speed < 150, speed, np.nan), side=side)


def against(qa, la, qb, lb):
    """The same streets, looking the same way, in both: the difference of each cell counts once. b less a, ms per real frame"""
    if not la or not lb:
        return None
    def by(q, l):
        d = {}
        for s in np.flatnonzero(l['ok']):
            d.setdefault(tuple(int(v) for v in l['cell'][s]), []).append((q['ms'][s], q['repeats'][s], q['lag'][s]))
        return {k: np.nanmean(np.array(v), axis=0) for k, v in d.items() if len(v) >= 3}
    a, b = by(qa, la), by(qb, lb)
    both = sorted(set(a) & set(b))
    if len(both) < 5:
        return dict(cells=len(both))
    d = np.array([b[k] - a[k] for k in both])
    m, e = np.nanmean(d, axis=0), np.nanstd(d, axis=0, ddof=1) / np.sqrt(len(d))
    return dict(cells=len(both), ms=[float(m[0]), float(e[0])], repeats_s=[float(m[1]), float(e[1])], lag_ms=[float(m[2]), float(e[2])], a_ms=float(np.mean([a[k][0] for k in both])), b_ms=float(np.mean([b[k][0] for k in both])))


# ---- all of it as numbers ----
def num(x, n=2):
    x = float(x)
    return round(x, n) if np.isfinite(x) else None


def avg(a, w, n=2):
    v = a[w & np.isfinite(a)] if len(a) else a
    return num(v.mean(), n) if len(v) else None


def figures(r, other=None):
    q = seconds(r)
    T = threads(r, q)
    L = places(r, q)
    fr = brake(q, T)
    play, slow, fast = q['play'], q['slow'], q['fast']
    o = dict(file=r.name, began=r.begin, seconds=q['n'], playing_s=int(play.sum()), slow_s=int(slow.sum()), bytes=r.bytes, gaps=r.gaps, damaged=len(r.bad), lost_blocks=r.lost)
    b = r.json('text')
    o['console'] = next((v for _, v in b if v.get('what') == 'begin'), {})
    end = next((v for _, v in b if v.get('what') == 'end'), None)
    o['end'] = WHY[end['why']] if end and end['why'] < len(WHY) else 'the file ends abruptly (power cut, or ViceLua Tuner was closed)' if not r.old else 'trace alone'
    o['total'] = {k: avg(q[a], play) for k, a in (('ms_per_frame', 'ms'), ('real_s', 'frames'), ('lag_ms', 'lag'), ('pad_to_commands_ms', 'sub'), ('gpu_after_commands_ms', 'after'), ('pass_ms', 'pass'), ('pass_gpu_ms', 'run'))}
    per = max(1, play.sum()) / 60.
    o['total'].update(repeats_min=num(np.nansum(q['repeats'][play]) / per, 1), freezes=int(np.nansum(q['freezes'][play])), uneven_steps_min=num(np.nansum(q['uneven'][play]) / per, 1))
    o['minutes'] = []
    for m in range((q['n'] + 59) // 60):
        w = np.zeros(q['n'], bool); w[m * 60:(m + 1) * 60] = True
        w &= play
        if w.sum() < 5:
            continue
        f = w.sum() / 60.
        o['minutes'].append(dict(minute=m, playing_s=int(w.sum()), real_s=avg(q['frames'], w, 1), ms=avg(q['ms'], w), repeats_min=num(np.nansum(q['repeats'][w]) / f, 1), freezes=int(np.nansum(q['freezes'][w])),
                                 lag_ms=avg(q['lag'], w, 1), uneven_min=num(np.nansum(q['uneven'][w]) / f, 1), slow_s=int((slow & w).sum())))
    # what held it back
    c = {}
    for s, (w, tid) in fr.items():
        c.setdefault((w, thread_name(T, tid) if tid else None, tid is not None and T['who'].get(tid, {}).get('what') in (PACE, OURS)), []).append(s)
    o['brake'] = [dict(what=k[0], thread=k[1], ours=k[2], seconds=len(v), share=num(len(v) / max(1, len(fr)))) for k, v in sorted(c.items(), key=lambda x: -len(x[1]))]
    # and what is not in this recording: on the first evening the threads and the heat are read only behind the last trial
    seen_ = [s for s in range(q['n']) if T['full'][s]]
    o['coverage'] = dict(threads_from_s=seen_[0] if seen_ else None, slow_with_threads=sum(1 for s in np.flatnonzero(slow) if T['full'][s]), clocks_from_s=min((ms // 1000 for ms, p in r.R['clocks'] if len(p) == 136), default=None), alone=r.old)
    rows = []
    has = np.isfinite(np.array([x[1] if x else np.nan for x in T['full']]))
    for tid, a in T['share'].items():
        w = T['who'].get(tid, {})
        if w.get('what') == IDLE:
            continue
        seen = np.where(np.isfinite(a), a, 0.)
        st = [x for x in T['states'].get(tid, []) if int(x[0]) < q['n']]
        z = lambda sel: [x for x in st if sel[int(x[0])]]
        def says(sel):
            v = z(sel)
            if not v:
                return None
            d = {}
            for x in v:
                k = 'running or ready' if x[1] == 2 else (STAT.get(x[1], '?') + (f' ({x[3]})' if x[3] else ''))
                d[k] = d.get(k, 0) + 1
            return {k: num(n / len(v)) for k, n in sorted(d.items(), key=lambda y: -y[1])[:3]}
        cores = {}
        for x in st:
            cores[x[2]] = cores.get(x[2], 0) + 1
        rows.append(dict(thread=thread_name(T, tid), tid=tid, of={PACE: 'ours, in the game', OURS: 'ours, apart'}.get(w.get('what'), 'the game' if w.get('pid') == o['console'].get('pid') else 'the console' if w else 'not known'),
                         slow=num(seen[slow & has].mean(), 3) if (slow & has).any() else None, fast=num(seen[fast & has].mean(), 3) if (fast & has).any() else None, max=num(np.nanmax(a), 3),
                         may_run_on=w.get('cores'), cores={str(k): v for k, v in sorted(cores.items(), key=lambda y: -y[1])[:4]}, wait_slow=says(slow), wait_fast=says(fast)))
    rows.sort(key=lambda x: -(x['slow'] if x['slow'] is not None else x['max'] or 0))
    o['threads'] = rows[:24] + [x for x in rows[24:] if x['of'].startswith('ours')]
    o['cores'] = [dict(core=k, slow=avg(T['busy'][:, k], slow), fast=avg(T['busy'][:, k], fast)) for k in range(16) if np.isfinite(T['busy'][:, k]).any()]
    pace = next((x for x in rows if x['thread'] == 'fg_pace'), None)
    top = next((x for x in rows if x['of'] == 'the game'), None)
    if pace and top and pace['cores'] and top['cores']:
        a, b_ = int(next(iter(pace['cores']))), int(next(iter(top['cores'])))
        o['fg_pace'] = dict(use_slow=pace['slow'], core=a, fullest_thread=top['thread'], its_core=b_, same=a == b_)
    # clocks and heat
    ck = [(ms / 1000., struct.unpack_from('<32H16H2H8II', p, 0)) for ms, p in r.R['clocks'] if len(p) == 136]
    o['clocks'] = [dict(s=num(t, 0), gpu_mhz=v[20] if v[58] & 1 else None, cpu_mhz=max(v[32:48]) if v[58] & 2 else None, watts=num(sum(v[50:58]) / 1000., 1) if v[58] & 4 else None, cpu_c=v[48] or None, soc_c=v[49] or None) for t, v in ck]
    if ck:
        ts = np.clip([int(t) for t, _ in ck], 0, q['n'] - 1)
        near = np.array([slow[max(0, t - 5):t + 5].sum() >= 5 for t in ts]); calm = np.array([fast[max(0, t - 5):t + 5].sum() >= 8 for t in ts])
        pick = lambda k, w: num(np.mean([x[k] for x, y in zip(o['clocks'], w) if y and x[k]]), 1) if any(y and x[k] for x, y in zip(o['clocks'], w)) else None
        o['clocks_slow_fast'] = {k: [pick(k, near), pick(k, calm)] for k in ('gpu_mhz', 'cpu_mhz', 'watts', 'cpu_c', 'soc_c')}
    # what the game sends
    Q = {}
    for ms, p in r.R['queues']:
        s, dt = min(q['n'] - 1, ms // 1000), struct.unpack_from('<I', p, 0)[0]
        for k in range(4, len(p) - 3, 4):
            Q.setdefault(p[k], np.zeros(q['n']))[s] += struct.unpack_from('<H', p, k + 2)[0] * 1000. / max(1, dt)
    got = np.zeros(q['n'], bool)
    got[[min(q['n'] - 1, ms // 1000) for ms, _ in r.R['queues']]] = True
    fpf = np.maximum(q['frames'], 1)
    o['queues'] = [dict(queue=f'{k:02x}', per_frame_slow=avg(v / fpf, slow & got), per_frame_fast=avg(v / fpf, fast & got)) for k, v in sorted(Q.items())]
    # our image
    I = r.table('image', IMAGE, True)
    if len(I):
        how = I['how'] >> 2 & 3
        full = I['all'] > 0
        tell = I['tell'][:, 0]
        o['image'] = dict(images=len(I), normal=num((how == 1).mean(), 4), flash=int((how == 2).sum()), cut=int((how == 3).sum()), no_sign=num((how == 0).mean(), 4), mask_used=num((I['used'] & 2 > 0).mean(), 4),
                          hints=num((I['used'] & 16 > 0).mean(), 4), copies_not_together=int(((I['rho'] & 0x7fff) >= 16384).sum()), with_reticle=num((I['reticle'][:, 0] != 0x70007000).mean(), 4), with_subtitles=num((I['more'] & 1 > 0).mean(), 4),
                          interface_points=num((tell[full] & 0xfff).mean() / 2048, 4) if full.any() else None)
    if 'G' in q:
        g = q['G']
        o['passes'] = {lt.G_WHY[k]: int((g['why'] == k).sum()) for k in range(len(lt.G_WHY)) if (g['why'] == k).any()}
    # where
    if L:
        o['path_km'] = num(np.nansum(L['speed']) / 1000, 1)
        big = {}
        for s in np.flatnonzero(L['ok']):
            big.setdefault(tuple(int(v) for v in np.floor(L['at'][s, :2] / 200)), []).append(q['ms'][s])
        o['places'] = [dict(x=k[0] * 200 + 100, y=k[1] * 200 + 100, seconds=len(v), ms=num(np.mean(v))) for k, v in sorted(big.items(), key=lambda z: -np.mean(z[1])) if len(v) >= 5][:12]
    # his marks
    o['marks'] = []
    det = r.table('detail', DETAIL, True)
    for ms, v in r.json('mark'):
        s = min(q['n'] - 1, ms // 1000)
        w = np.zeros(q['n'], bool); w[max(0, s - 10):s + 1] = True
        w &= play
        d = det[(det['ms'] <= ms) & (det['ms'] + 10500 > ms)]
        top = max(((T['share'][t][w][np.isfinite(T['share'][t][w])].mean(), thread_name(T, t)) for t in T['share'] if np.isfinite(T['share'][t][w]).any() and T['who'].get(t, {}).get('what', 1) == 1), default=None)
        note = [x for t, x in r.notes() if ms - 10000 <= t <= ms + 1000 and not any(k in x for k in MARK_NOTE)]
        o['marks'].append(dict(n=v.get('n'), s=s, by='pad' if v.get('pad') else 'page', ms=avg(q['ms'], w), repeats=int(np.nansum(q['repeats'][w])), freezes=int(np.nansum(q['freezes'][w])), uneven=int(np.nansum(q['uneven'][w])),
                               lag_ms=avg(q['lag'], w, 1), brake=next((fr[z] for z in range(s, max(-1, s - 11), -1) if z in fr), (None,))[0], thread=[top[1], num(top[0])] if top else None,
                               place=[num(x, 0) for x in L['at'][s]] if L and np.isfinite(L['at'][s, 0]) else None, on_trial=v.get('trial') not in (None, 0) or any(k in x for x in note for k in TRIAL_NOTE), looks=len(d), notes=note[:6]))
    # what changed, and what was said
    was, o['changes'] = None, []
    for ms, v in r.json('set'):
        if was is not None:
            ch = {k: [was.get(k), v[k]] for k in v if v[k] != was.get(k)}
            if ch:
                o['changes'].append(dict(s=ms // 1000, change=ch))
        else:
            o['settings'] = v
        was = v
    o['tv_notices'] = [dict(s=t // 1000, text=x[4:].replace('\n', ' ')) for t, x in r.notes() if x.startswith('TV:')]
    o['checked'] = [dict(s=ms // 1000, setting=v.get('key'), value=v.get('value'), proof=v.get('proof'), his=bool(v.get('his')), pad=bool(v.get('pad')), back=bool(v.get('back')), took_ms=v.get('ms'), says=v.get('why')) for ms, v in r.json('change')]
    o['measured'] = [dict(s=ms // 1000, setting=v['key'], **{'from': v['from']}, to=v['to'], alone=not v['sets'] & (v['sets'] - 1), how=v['how'], ms=num(v['diff_us'] / 1000, 1), at_least=bool(v.get('least')), error_ms=num(v['err_us'] / 1000, 1), before=v['before'], after=v['after'])
                     for ms, v in r.json('text') if v.get('what') == 'gain']
    # the short line in front of the GPU (src/vt/fg_keep.h): its state once a second in the slow places, and every pair of turns with it and without it
    k = [(ms, v) for ms, v in r.json('text') if v.get('what') in ('keep', 'keep_pair')]
    pairs = [v for _, v in k if v['what'] == 'keep_pair']
    rows_ = [v for _, v in k if v['what'] == 'keep']
    with_ = [v['early_us'] for v in rows_ if v['byte'] and not v.get('off')]
    without = [v['early_us'] for v in rows_ if not v['byte'] and not v['with'] and not v.get('off')]
    o['short_line'] = dict(state={0: 'measuring', 1: 'stays', 2: 'off'}.get(k[-1][1]['state'], '?') if k else 'not seen', pairs=len(pairs), pairs_in_all=pairs[-1]['n'] if pairs else 0,
                           ms_per_frame=num(pairs[-1]['sum_t'] / pairs[-1]['n'] / 1000, 2) if pairs else None, lag_ms=num(pairs[-1]['sum_lag'] / pairs[-1]['n'] / 1000, 1) if pairs else None,
                           error_ms_per_frame=num(np.std([v['t_us'] for v in pairs], ddof=1) / len(pairs) ** .5 / 1000, 2) if len(pairs) > 1 else None,
                           error_lag_ms=num(np.std([v['lag_us'] for v in pairs], ddof=1) / len(pairs) ** .5 / 1000, 1) if len(pairs) > 1 else None,
                           seconds_seen=len(rows_), seconds_on=len(with_), early_with_ms=num(np.mean(with_) / 1000, 1) if with_ else None, early_without_ms=num(np.mean(without) / 1000, 1) if without else None, off_for_repeats=max([v['outs'] for v in rows_], default=0),
                           each_pair=[dict(s=ms // 1000, ms_per_frame=num(v['t_us'] / 1000, 2), lag_ms=num(v['lag_us'] / 1000, 1)) for ms, v in k if v['what'] == 'keep_pair'])
    # what a notice on the TV costs: the looks at the game wait for it
    tv = [dict(s=ms // 1000, n=v.get('n', 0), us=v.get('us', 0), all_us=v.get('all_us'), refused=v.get('rc', 0) != 0) for ms, v in r.json('text') if v.get('what') == 'tv']
    before = next((v for _, v in r.json('text') if v.get('what') == 'tv_before'), None)
    one = [x['us'] for x in tv if x['n'] == 1]
    whole = [x['all_us'] for x in tv if x['all_us'] is not None]
    o['notice_cost'] = dict(notices=sum(x['n'] for x in tv), us_median=num(np.median(one), 0) if one else None, us_max=max(one) if one else None, with_log_us_median=num(np.median(whole), 0) if whole else None,
                            with_log_us_max=max(whole) if whole else None, refused=sum(x['refused'] for x in tv), before=dict(notices=before['n'], us=before['us'], us_max=before['worst_us']) if before else None, each=tv[:200])
    o['sources'] = []
    for ms, p in r.R['source']:
        if len(p) >= 8:
            k, c, us, err = struct.unpack_from('<BcHi', p, 0)
            o['sources'].append(dict(s=ms // 1000, what=SOURCE_NAMES[k] if k < 8 else '?', how={'y': 'works', 'e': 'gave errors', 's': 'was slow', 'h': 'did not come back'}.get(c.decode('latin1'), '?'), us=us, error=err))
    s = q['sec']
    if len(s):
        o['cost'] = dict(reads_s=num(s['reads'].mean(), 0), bytes_s=num(s['bytes'].mean(), 0), us_s=num(s['us'].mean(), 0), worst_us=int(s['worst'].max()), longest_gap_ms=int(s['gap'].max()), file_bytes_s=num(r.bytes / max(1, q['n']), 0),
                         our_program=avg(T['ours'], np.ones(q['n'], bool), 4), thread_list_us=int(max(T['call'])) if T['call'] else None)
    if other is not None:
        qb = seconds(other)
        o['comparison'] = dict(**{'with': other.name}, **(against(q, L, qb, places(other, qb)) or dict(cells=0)), total_other={'ms_per_frame': avg(qb['ms'], qb['play']), 'lag_ms': avg(qb['lag'], qb['play']), 'repeats_min': num(np.nansum(qb['repeats'][qb['play']]) * 60 / max(1, qb['play'].sum()), 1)})
    return o, q, T, L


# ---- the page ----
CSS = """:root{--bg:#fbfaf8;--sf:#fff;--ln:#dedad3;--tx:#1f1d1a;--mu:#6a655d;--ac:#a8501a}
@media(prefers-color-scheme:dark){:root{--bg:#171615;--sf:#201f1d;--ln:#3b3834;--tx:#eeeae4;--mu:#aaa49a;--ac:#e39a5f}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);font:16px/1.5 -apple-system,"Segoe UI",Roboto,sans-serif}
main{max-width:960px;margin:0 auto;padding:32px 16px 64px}h1{font-size:26px;margin:0 0 4px}h2{font-size:20px;margin:40px 0 8px}h3{font-size:16px;margin:24px 0 4px}p{margin:8px 0;max-width:72ch}
.mu{color:var(--mu)}.tw{overflow-x:auto}table{border-collapse:collapse;width:100%;font-size:14px;font-variant-numeric:tabular-nums}th{font-weight:600;color:var(--mu)}th,td{padding:8px 12px 8px 0;text-align:right;border-bottom:1px solid var(--ln);vertical-align:top}
th:first-child,td:first-child,.l{text-align:left}summary{cursor:pointer;padding:8px 0}svg{display:block;width:100%;height:auto;margin:0 0 16px;background:var(--sf);touch-action:pan-y}svg text{font:12px -apple-system,sans-serif;fill:var(--mu)}
.g{stroke:var(--ln);stroke-width:1}.d{fill:none;stroke:var(--ac);stroke-width:2;stroke-linejoin:round;stroke-linecap:round}.m{stroke:var(--tx);stroke-width:1;stroke-dasharray:3 3}.x{stroke:var(--mu);stroke-width:1}ul{padding-left:20px;margin:8px 0}li{margin:4px 0}"""
JS = """document.querySelectorAll('svg[data-v]').forEach(s=>{const v=JSON.parse(s.dataset.v),l=s.querySelector('.x'),t=s.querySelector('.tt'),W=900,A=48,B=884;
const go=e=>{const r=s.getBoundingClientRect(),x=(e.clientX-r.left)/r.width*W,i=Math.round((x-A)/(B-A)*(v.y.length-1));if(i<0||i>=v.y.length){l.setAttribute('visibility','hidden');t.textContent='';return;}
const X=A+i/(Math.max(1,v.y.length-1))*(B-A),m=i*v.p;l.setAttribute('x1',X);l.setAttribute('x2',X);l.setAttribute('visibility','visible');t.textContent=Math.floor(m/60)+':'+String(Math.floor(m%60)).padStart(2,'0')+'  '+(v.y[i]==null?'no data':v.y[i]+' '+v.u);};
s.onpointermove=go;s.onpointerleave=()=>{l.setAttribute('visibility','hidden');t.textContent='';};});"""
E = html.escape


def show(x, u='', n=None):
    """a number as the page writes it"""
    if x is None:
        return 'no data'
    if isinstance(x, float):
        x = f'{x:.{n if n is not None else 1 if abs(x) >= 10 else 2}f}'
    return f'{x}{" " + u if u else ""}'


def pct(x):
    return 'no data' if x is None else f'{100 * x:.1f}%' if x < .1 else f'{100 * x:.0f}%'


def clock(s):
    return f'{int(s) // 60}:{int(s) % 60:02d}'


def html_table(head, rows, left=1):
    c = lambda i: ' class="l"' if i < left else ''
    return '<div class="tw"><table><thead><tr>' + ''.join(f'<th{c(i)}>{E(h)}</th>' for i, h in enumerate(head)) + '</tr></thead><tbody>' + \
        ''.join('<tr>' + ''.join(f'<td{c(i)}>{E(str(v))}</td>' for i, v in enumerate(f)) + '</tr>' for f in rows) + '</tbody></table></div>'


def line_chart(title, y, u, marks, step, zero=False):
    """one measure against the time: a line, a grid of three, his marks"""
    y = [None if v is None or not np.isfinite(v) else float(v) for v in y]
    v = [z for z in y if z is not None]
    if len(v) < 2:
        return ''
    lo, hi = min(v), float(np.percentile(v, 99.5))
    lo = 0. if zero or lo > 0 and lo < .3 * hi else lo
    pad = (hi - lo) * .08 or max(1., abs(hi) * .05)
    lo, hi = (lo if lo == 0 else lo - pad), hi + pad
    X = lambda i: 48 + i / max(1, len(y) - 1) * 836
    Y = lambda z: 148 - (min(max(z, lo), hi) - lo) / (hi - lo) * 116
    d, on = [], False
    for i, z in enumerate(y):
        if z is not None:
            d.append(f'{"L" if on else "M"}{X(i):.1f} {Y(z):.1f}')
        on = z is not None
    dig = 0 if hi - lo > 20 else 1 if hi - lo > 2 else 2
    g = ''.join(f'<line class="g" x1="48" x2="884" y1="{Y(z):.1f}" y2="{Y(z):.1f}"/><text x="42" y="{Y(z) + 4:.1f}" text-anchor="end">{E(show(float(z), n=dig))}</text>' for z in (lo + pad if lo else 0., (lo + hi) / 2, hi - pad))
    total = (len(y) - 1) * step
    every = next(k for k in (60, 300, 600, 1200, 1800, 3600, 7200) if total / k <= 10)
    g += ''.join(f'<text x="{48 + s / max(1, total) * 836:.0f}" y="166" text-anchor="middle">{s // 60} min</text>' for s in range(0, int(total) + 1, every))
    g += ''.join(f'<line class="m" x1="{48 + s / max(1, total) * 836:.1f}" x2="{48 + s / max(1, total) * 836:.1f}" y1="30" y2="148"/><text x="{48 + s / max(1, total) * 836 + 4:.1f}" y="42">{n}</text>' for n, s in marks if s <= total)
    data = E(json.dumps(dict(y=[None if z is None else round(z, 2) for z in y], u=u, p=step)))
    return f'<svg viewBox="0 0 900 174" role="img" aria-label="{E(title)}" data-v="{data}"><text x="48" y="18" style="fill:var(--tx);font-weight:600">{E(title + (", " + u if u else ""))}</text><text class="tt" x="884" y="18" text-anchor="end"></text>{g}<path class="d" d="{" ".join(d)}"/><line class="x" y1="26" y2="148" visibility="hidden"/></svg>'


def group(a, step, f=np.nanmean):
    out = []
    for i in range(0, len(a), step):
        v = a[i:i + step]
        v = v[np.isfinite(v)]
        out.append(float(f(v)) if len(v) else None)
    return out


def cores(m):
    return 'no data' if m is None else 'all' if m & 0x1fff == 0x1fff else ', '.join(str(k) for k in range(16) if m >> k & 1) or 'none'


def missing(o):
    """what the recording has no reading of, said before anybody takes a missing number for a good one"""
    c, p = o['coverage'], []
    if c['alone']:
        return ['This is a measurement alone: it has no threads, heat, places or marks.']
    if c['threads_from_s'] is None:
        p.append('The threads were not read, so it cannot be told which one is the brake.')
    elif c['threads_from_s'] > 30 or c['slow_with_threads'] < .9 * o['slow_s']:
        p.append(f"The threads were read from minute {clock(c['threads_from_s'])} on" + (f": in {c['slow_with_threads']} of the {o['slow_s']} slow seconds." if o['slow_s'] else '.'))
    if c['clocks_from_s'] is None:
        p.append('The heat and the clocks were not read, so it is not known whether the console slowed itself down.')
    elif c['clocks_from_s'] > 30:
        p.append(f"The heat and the clocks, from minute {clock(c['clocks_from_s'])} on.")
    last = {x['what']: x['how'] for x in o['sources']}
    bad = [f"{k} ({v})" for k, v in last.items() if v != 'works']
    if bad:
        p.append('The console did not let these be read: ' + ', '.join(bad) + '.')
    if o['gaps'] or o['damaged'] or o['lost_blocks']:
        p.append('Parts of the file are missing.')
    return p


def verdict(o):
    t = o['total']
    if not o['playing_s']:
        return ['There is no second of play in this recording that can be measured: it says nothing about how smooth the game was.'] + missing(o)
    m = round(o['playing_s'] / 60)
    p = [(f"{o['playing_s']} seconds" if m < 2 else f'{m} minutes') + f" of play: {show(t['real_s'])} real frames per second, {show(t['ms_per_frame'])} ms each, {show(t['repeats_min'])} repeated images per minute, {show(t['lag_ms'])} ms from the pad to the video output."]
    n = o['slow_s']
    if not n:
        p.append('There was no slow second.')
    elif o['brake']:
        def what(f):
            of = f"our thread {f['thread']}" if f.get('ours') else f"the game's thread {f['thread']}"
            return {'graphics card': 'the graphics card', 'one thread full': f'{of}, which filled a whole core', 'the whole processor full': 'the whole processor', 'the game waits, no thread full': f"a wait, with no thread full (the busiest, {f['thread']})",
                    'processor, thread not known': 'the processor, thread not known', 'not known': 'something that could not be measured'}[f['what']]
        no = ('processor, thread not known', 'not known')
        v = sorted(o['brake'], key=lambda f: (f['what'] in no, -f['seconds']))       # what is known first; how much is not known stands behind it, with its seconds
        known, unknown = [f for f in v if f['what'] not in no], [f for f in v if f['what'] in no]
        more = sum(f['seconds'] for f in known[3:])
        p.append(f"{n} slow seconds (more than {show(SLOW)} ms per frame): " + '; '.join(f"{f['seconds']} from {what(f)}" for f in known[:3] + unknown) + (f'; {more} from other causes' if more else '') + '.')
    p += missing(o)
    z = o.get('fg_pace')
    if z:
        p.append(f"Our thread fg_pace runs nearly always on core {z['core']}, " + (f"the same as {z['fullest_thread']}: it may take room from it." if z['same'] else f"and {z['fullest_thread']} on core {z['its_core']}: they are not in each other's way."))
    return p


def page(o, q, T, L):
    m = [(x['n'], x['s']) for x in o['marks']]
    step = max(1, q['n'] // 420)
    H = ['<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>ViceLua Tuner recording</title><style>' + CSS + '</style></head><body><main>',
         f"<h1>Recording of {time.strftime('%Y-%m-%d, %H:%M', time.localtime(o['began']))}</h1><p class=\"mu\">{E(o['file'])}, {clock(o['seconds'])} min, {show(o['bytes'] / 1e6, 'MB', 1)}. End: {E(o['end'])}." +
         (f" Pieces are missing: {o['gaps']} gaps, {o['damaged']} damaged parts." if o['gaps'] or o['damaged'] else ' It is complete.') + '</p>']
    H += [f'<p>{E(x)}</p>' for x in verdict(o)]
    H.append('<h2>Over the session</h2>' + ('<p class="mu">The vertical lines with a number are your marks.</p>' if m else ''))
    H.append(line_chart('Time per real frame', group(np.where(q['play'], q['ms'], np.nan), step), 'ms', m, step))
    H.append(line_chart('From the pad to the video output', group(np.where(q['play'], q['lag'], np.nan), step), 'ms', m, step))
    H.append(line_chart('Repeated images per second', group(np.where(q['play'], q['repeats'], np.nan), step), '', m, step, True))
    if o['clocks']:
        def series(k):
            a = np.full(q['n'], np.nan)
            for x in o['clocks']:
                if x[k] is not None:
                    a[int(x['s']):min(q['n'], int(x['s']) + 11)] = x[k]
            return group(a, step)
        H.append(line_chart('Temperature of the processor', series('cpu_c'), '°C', m, step) + line_chart('Clock of the graphics card', series('gpu_mhz'), 'MHz', m, step) + line_chart('Power of the chip', series('watts'), 'W', m, step))
    H.append('<details><summary>Minute by minute</summary>' + html_table(['Minute', 'Real/s', 'ms per frame', 'Repeats', 'Freezes', 'Lag, ms', 'Uneven steps', 'Slow seconds'],
             [[x['minute'], show(x['real_s']), show(x['ms']), show(x['repeats_min']), x['freezes'], show(x['lag_ms']), show(x['uneven_min']), x['slow_s']] for x in o['minutes']]) + '<p class="mu">Repeats and uneven steps, per minute. An uneven step is a real frame that was seen more than 9 ms sooner or later than an even pace would have it. A freeze lasts 100 ms or more.</p></details>')
    if o['marks']:
        H.append('<h2>Your marks</h2>')
        for x in o['marks']:
            H.append(f"<h3>Mark {x['n']}, minute {clock(x['s'])}</h3><p>In the 10 seconds before: {show(x['ms'])} ms per frame, {x['repeats']} repeats, {x['freezes']} freezes, {x['uneven']} uneven steps, {show(x['lag_ms'])} ms of lag." +
                     (f" Brake: {E(x['brake'])}." if x['brake'] else ' No slow seconds.') + (f" Busiest thread: {E(x['thread'][0])}, {pct(x['thread'][1])}." if x['thread'] else '') + (f" Place: {x['place'][0]:.0f}, {x['place'][1]:.0f}." if x['place'] else '') + (' Something was on trial.' if x['on_trial'] else '') + '</p>')
            if x['notes']:
                H.append('<details><summary>What ViceLua Tuner did then</summary><ul>' + ''.join(f'<li>{E(a[:300])}</li>' for a in x['notes']) + '</ul></details>')
    if o['measured']:
        H.append('<h2>What each graphics setting gave</h2><p class="mu">Measured with the camera still, just before and just after the change. These are the milliseconds by which the graphics card ends behind the last commands of each frame.</p>' +
                 html_table(['Setting', 'Second', 'Before', 'After', 'Change', 'Result'], [[f"{SETTINGS.get(x['setting'], x['setting'])}, {LEVEL(x['setting'], x['from'])} to {LEVEL(x['setting'], x['to'])}" + ('' if x['alone'] else ' and others'), x['s'],
                            *([show(x['before'][1] / 1000), show(x['after'][1] / 1000), f"{show(x['ms'])} ± {show(x['error_ms'])}"] if x['after'][0] else ['', '', '']), (GAIN[x['how']] if x['how'] < len(GAIN) else '?') + (' (that or more)' if x['at_least'] else '')] for x in o['measured']]))
    H.append('<h2>What held the slow seconds back</h2>')
    H.append(html_table(['Brake', 'Thread', 'Seconds', 'Share'], [[x['what'], x['thread'] or '', x['seconds'], pct(x['share'])] for x in o['brake']], 2) if o['brake'] else '<p>There were no slow seconds.</p>')
    if o['threads']:
        H.append('<h3>The threads: slow seconds against fast seconds</h3><p class="mu">100% is a whole core. A thread of the game that is near 100% in the slow ones only is the brake.</p>')
        w = lambda d: ', '.join(f'{k} {pct(v)}' for k, v in d.items()) if d else ''
        H.append(html_table(['Thread', 'Whose', 'Slow', 'Fast', 'Maximum', 'Runs on', 'May run on', 'What it does in the slow ones'], [[x['thread'], x['of'], pct(x['slow']), pct(x['fast']), pct(x['max']), ', '.join(x['cores']) or 'no data', cores(x['may_run_on']), w(x['wait_slow'])] for x in o['threads'][:20]], 2))
    if o['cores']:
        H.append('<details><summary>Load of each core</summary>' + html_table(['Core', 'Slow', 'Fast'], [[x['core'], pct(x['slow']), pct(x['fast'])] for x in o['cores']]) + '</details>')
    if o.get('clocks_slow_fast'):
        n = dict(gpu_mhz='Clock of the graphics card, MHz', cpu_mhz='Clock of the processor, MHz', watts='Power of the chip, W', cpu_c='Processor, °C', soc_c='Chip, °C')
        H.append('<h2>Heat and clocks</h2><p class="mu">If a clock goes down in the slow seconds, the console is slowing itself down.</p>' + html_table(['', 'Slow', 'Fast'], [[n[k], show(v[0]), show(v[1])] for k, v in o['clocks_slow_fast'].items()]))
    t = o['total']
    H.append('<h2>The way of a frame</h2>' + html_table(['Stretch', 'Slow, ms', 'Fast, ms'], [[n, show(avg(q[k], q['slow'])), show(avg(q[k], q['fast']))] for n, k in (('From the pad read to the last commands', 'sub'), ('From the last commands to the end on the graphics card', 'after'), ('Our wait before the pad read', 'wait'), ('Our pass, as the game measured it', 'pass'), ('Our pass, by the clock of the graphics card', 'run'))]))
    if o['queues']:
        H.append('<details><summary>Work the game sends to the graphics card, per queue</summary>' + html_table(['Queue', 'Slow, per frame', 'Fast, per frame'], [[x['queue'], show(x['per_frame_slow']), show(x['per_frame_fast'])] for x in o['queues']]) + '</details>')
    if o.get('image'):
        x = o['image']
        H.append('<h2>How our image came out</h2>' + html_table(['', 'Value'], [['Images generated', x['images']], ['Normal motion', pct(x['normal'])], ['Flashes', x['flash']], ['Scene cuts', x['cut']], ['With the mask of the interface', pct(x['mask_used'])], ['With hints of what moved in the interface', pct(x['hints'])],
                 ['Interface on the screen, share of the points', pct(x['interface_points'])], ['With a reticle', pct(x['with_reticle'])], ['With subtitles', pct(x['with_subtitles'])], ['Copies that did not belong together', x['copies_not_together']]]))
    if o.get('passes'):
        H.append('<details><summary>Where the passes lost time</summary>' + html_table(['Cause', 'Passes'], [[k, v] for k, v in o['passes'].items()]) + '</details>')
    if o.get('places'):
        H.append(f"<h2>The heaviest places</h2><p class=\"mu\">You went about {show(o['path_km'])} km. Squares of 200 metres, by the position of the camera.</p>" + html_table(['Place (x, y)', 'Seconds', 'ms per frame'], [[f"{x['x']}, {x['y']}", x['seconds'], show(x['ms'])] for x in o['places']]))
    c = o.get('comparison')
    if c:
        H.append('<h2>Comparison on the same streets</h2>')
        if c.get('ms'):
            clear = lambda v: abs(v[0]) > 2 * v[1]
            H.append(f"<p>{c['cells']} stretches of 50 metres, looking the same way, are in both recordings. The other one ({E(c['with'])}) is {show(abs(c['ms'][0]))} ms per frame {'slower' if c['ms'][0] > 0 else 'faster'}" + (', and the difference is certain.' if clear(c['ms']) else ', but that may be chance.') + '</p>')
            H.append(html_table(['The other less this one', 'Difference', 'Margin'], [['ms per real frame', show(c['ms'][0]), '± ' + show(2 * c['ms'][1])], ['Repeats per second', show(c['repeats_s'][0]), '± ' + show(2 * c['repeats_s'][1])], ['Lag, ms', show(c['lag_ms'][0]), '± ' + show(2 * c['lag_ms'][1])]]))
        else:
            H.append(f"<p>Only {c['cells']} stretches are in both recordings; it takes 5. They cannot be compared by places.</p>")
    x = o['short_line']
    if x['seconds_seen']:
        H.append('<h2>The response in heavy zones</h2>' + html_table(['', 'Value'], [['State', x['state']], ['Pairs of turns, with it and without', x['pairs_in_all']]] + ([['Lag, with less without', f"{show(x['lag_ms'])} ms"], ['Time per frame, with less without', f"{show(x['ms_per_frame'])} ms"]] if x['pairs_in_all'] else [])))
    H.append('<h2>What happened meanwhile</h2>')
    ev = [(x['s'], 'TV: ' + x['text']) for x in o['tv_notices']] + [(x['s'], 'Change: ' + ', '.join(f'{SETTINGS.get(k, k)}, from {v[0]} to {v[1]}' for k, v in x['change'].items())) for x in o['changes']] + \
         [(x['s'], f"Result: {SETTINGS.get(x['setting'], x['setting'])}, {x['value']}: {PROOF.get(x['proof'], x['proof'])}. {x['says']}") for x in o['checked'] if x['his'] or x['proof'] == 'no' or x['back']]
    H.append(html_table(['Minute', 'What'], [[clock(s), x] for s, x in sorted(ev)[:200]], 2) if ev else '<p>No change and no notice.</p>')
    if o.get('cost'):
        x = o['cost']
        H.append('<details><summary>What the recording cost</summary>' + html_table(['', ''], [['Reads of the game for the recording, per second', show(x['reads_s'], n=0)], ['Time of the recording, µs per second', show(x['us_s'], n=0)], ['The longest time, µs', x['worst_us']], ['Longest gap between two looks, ms', x['longest_gap_ms']],
                 ['Our whole program, of one core', pct(x['our_program'])], ['The list of threads, the longest time, µs', show(x['thread_list_us'])], ['File, bytes per second', show(x['file_bytes_s'], n=0)], ['One notice on the TV, µs (the middle one and the longest)', f"{show(o['notice_cost']['us_median'], n=0)} and {show(o['notice_cost']['us_max'], n=0)}"],
                  ['The same with its line of the log', f"{show(o['notice_cost']['with_log_us_median'], n=0)} and {show(o['notice_cost']['with_log_us_max'], n=0)}"]]) + '</details>')
    if o['sources']:
        H.append('<details><summary>New readings of the console</summary>' + html_table(['Minute', 'Reading', 'Result', 'µs', 'Error'], [[clock(x['s']), x['what'], x['how'], x['us'], x['error'] or ''] for x in o['sources']], 3) + '</details>')
    H.append('<script>' + JS + '</script></main></body></html>')
    return '\n'.join(x for x in H if x)


# ---- the network ----
def listing(base):
    from read_capture import get_url
    return json.loads(get_url(base + '/api/registro'))


def fetch(base, folder, which):
    from read_capture import get_url
    e = listing(base)
    f = [x for x in e['files'] if not x['open'] and (which is None or x['n'] == which)]
    if not f:
        sys.exit('there is no finished recording on the console' + (': turn the session recording off first' if any(x['open'] for x in e['files']) else ''))
    f = max(f, key=lambda x: x['from'])
    n, size, t0 = e['part'], f['bytes'], time.time()

    def piece(i):
        want = min(n, size - i * n)
        for tries in range(5):
            try:
                b = get_url(f"{base}/api/registro/{f['n']}/{i}")
                if len(b) == want:
                    return b
            except OSError:
                pass
            time.sleep(.2 + tries)
        sys.exit(f'piece {i} does not come through')
    P = [piece(i) for i in range((size + n - 1) // n)]
    for _ in range(2):                                  # every block has its checksum: what is wrong is fetched again. What stays wrong is so on the console
        bad = sorted({k for a, b in blocks(b''.join(P))[1] for k in range(a // n, (b - 1) // n + 1)})
        if not bad:
            break
        for i in bad:
            P[i] = piece(i)
    data = b''.join(P)
    os.makedirs(folder, exist_ok=True)
    out = os.path.join(folder, time.strftime('record-%Y%m%d-%H%M%S.bin', time.localtime(f['from'])))
    with open(out, 'wb') as q:
        q.write(data)
    bad = blocks(data)[1]
    print(f'{out}: {len(data) / 1e6:.1f} MB in {time.time() - t0:.1f} s, ' + ('all checksums right' if not bad else f'{len(bad)} parts damaged on the console already; the rest is good'))
    return out


def open_record(f):
    with open(f, 'rb') as q:
        r = Record(q.read())
    r.name = os.path.basename(f)
    return r


def report(f, other=None):
    o, q, T, L = figures(open_record(f), open_record(other) if other else None)
    base = os.path.splitext(f)[0]
    return o, page(o, q, T, L), base


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('what', choices=['fetch', 'list', 'report'])
    a.add_argument('where')
    a.add_argument('folder', nargs='?', default='.')
    a.add_argument('--which', type=int)
    a.add_argument('--against')
    a.add_argument('--out', help='where the .html and .json go, without the ending')
    x = a.parse_args()
    f = x.where
    if x.what != 'report':
        from read_capture import site
        base = site(x.where)
        if x.what == 'list':
            for y in listing(base)['files']:
                print(f"{y['n']}: {time.strftime('%Y-%m-%d %H:%M', time.localtime(y['from']))}, {y['bytes'] / 1e6:.1f} MB{', recording' if y['open'] else ''}")
            return
        f = fetch(base, x.folder, x.which)
    o, h, base = report(f, x.against)
    base = x.out or base
    with open(base + '.html', 'w', encoding='utf8') as q:
        q.write(h)
    with open(base + '.json', 'w', encoding='utf8') as q:
        json.dump(o, q, ensure_ascii=False, indent=1)
    print('\n'.join(verdict(o)))
    print(base + '.html'); print(base + '.json')


if __name__ == '__main__':
    main()
