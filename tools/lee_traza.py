#!/usr/bin/env python3
"""Reads the trace of fg_measure=1 (http://<PS5-IP>:6160/api/trace) on a computer.

  python3 lee_traza.py traza.bin                    table per minute, freezes ('parones') and the clock of the game
  python3 lee_traza.py traza.bin --cuadros c.csv    every frame with its times, us
  python3 lee_traza.py traza.bin --simulador s.txt  stage times per frame, for the pacing simulator
  python3 lee_traza.py traza.bin --pasos p.csv      the game's own step, every record as it was read (nothing moved or judged)
  python3 lee_traza.py traza.bin --vecinos          what lies around the game's clock in its memory
  python3 lee_traza.py traza.bin --pases g.csv      where every long pass lost its time (and one in eight of the others)
  options: --sesion N (default: the last one, 0 = all), --desde S --hasta S (seconds of the session)

Only the standard library and numpy. The format of the file is described in src/vt/fg_trace.h."""
import argparse, struct, sys
import numpy as np

CHUNK, MAGIC, VB, NONE = 32768, 0x31525456, 16683, 0xffff
VBR = 16683.35
WHY = ['start', 'piece', 'time', 'lost', 'pause', 'flips', 'again']
SETS = ['fg', 'mode', 'reflex', 'copy', 'shaders', 'shaders_open', 'early', 'atw', 'shadows', 'reflections', 'volumetric', 'bvh', 'lod', 'runtime', 'hz120']
MORE_SETS = ['even', 'follow']   # what is at work of fg_even (the bits above the first one of 'early') and fg_follow (the low half of the first byte)
SLOW = 34560.                   # us per real frame: from here on fg_even does something (FG_EVEN_SLOW_US)
CLOCKS = ['after', 'before', 'smooth3', 'smooth3_before', 'smooth5', 'smooth5_before', 'equal', 'late']
OWN = 'game'                    # the step the game itself wrote down (records T)
FITS = 250.                     # us between the steps and a clock, on average, at most for a name; fg_world.h says why
MORE = ['vblanks', 'vblanks_before', 'flip', 'flip_before']      # the page has no name for these: it says that none fits
CLOCK_ES = dict(after='tiempo real', before='tiempo real (antes)', smooth3='media de 3', smooth3_before='media de 3 (antes)', smooth5='media de 5',
                smooth5_before='media de 5 (antes)', equal='pasos iguales', late='un cuadro tarde', vblanks='refrescos enteros', vblanks_before='refrescos enteros (antes)',
                flip='ultima imagen', flip_before='ultima imagen (antes)', game='su propio paso')
FAMILY = dict(after=1, before=1, smooth3=2, smooth3_before=2, smooth5=2, smooth5_before=2, equal=3, late=4, vblanks=5, vblanks_before=5, flip=6, flip_before=6)
WHY_NOT = dict(few='sin datos: hacen falta 60 parejas, y fg_shaders con el 1 y sin el 16',
               calm='aun no se sabe: faltan cuadros parejos (una zona tranquila) para ver cuanto ruido tiene la medida',
               none='ninguno encaja, o hay demasiado ruido',
               loose='aun no se sabe: la medida no da senales de seguir al juego, y asi "pasos iguales" no significa nada',
               unsure='aun no se sabe: hay dos que encajan casi igual')
STILL = 6                       # vblanks: an image that stands for so long (100 ms) is a freeze and not a repeat

F_DT = [('ix', 'i8'), ('rel', 'f8'), ('wait', 'f8'), ('sub', 'f8'), ('gate', 'f8'), ('done', 'f8'), ('slack', 'f8'), ('lag', 'f8'), ('pass', 'f8'),
        ('rho', 'f8'), ('margin', 'f8'), ('kind', 'u1'), ('hist', '?'), ('b', '?'), ('lock', '?'), ('sure', '?'), ('gpu', '?'), ('aside', '?'),
        ('late', '?'), ('direct', '?'), ('set', 'i4'), ('part', 'i4')]
S_DT = [('t', 'f8'), ('n', 'i4'), ('vb', 'i4'), ('buf', 'u1'), ('arg', 'u1'), ('part', 'i4')]       # buf 255: from a mark, see read()
T_DT = [('n', 'i8'), ('ix', 'i8'), ('step', 'f8'), ('clk', 'f8'), ('since', 'u1'), ('miss', '?'), ('floor', '?'), ('old', '?'), ('part', 'i4')]
G_DT = [('t', 'f8'), ('why', 'u1'), ('queue', 'u1'), ('label', 'i4'), ('before', 'f8'), ('held', 'f8'), ('run', 'f8'), ('unseen', 'f8'), ('ok', 'u1')]
G_WHY = ['normal', 'enviado tarde (imagen aun en pantalla)', 'en espera antes de empezar', 'lento en la GPU', 'terminado a tiempo, visto tarde', 'abandonado']
P_DT = [('ix', 'i8'), ('kind', 'u1'), ('new', '?'), ('hist', '?'), ('b', '?'), ('took', 'f8')]


def stretched(S):
    """Times of the real frames that were stretched: a real flip that follows two generated flips one refresh apart (the images at 1/3 and 2/3).
    The kind of the frame does not say it: with the shaders of December a stretched frame is kind 3, and kind 2 never comes."""
    S = S[S['buf'] != 255]
    if len(S) < 3:
        return np.zeros(0)
    g = (S['buf'] == 2) | (S['buf'] == 3)
    d = np.diff(S['t'])
    one = (d > VBR * .5) & (d < VBR * 1.5)
    hit = ~g[2:] & g[1:-1] & g[:-2] & one[1:] & one[:-1]
    return S['t'][2:][hit]


def pieces(data):
    """Pieces of the file, oldest first: (seq, session, at_s, build, bytes)."""
    out = []
    for o in range(0, len(data) - 31, CHUNK):
        magic, seq, ses, at, build, flen, _, _ = struct.unpack_from('<8I', data, o)
        if magic == MAGIC and seq and flen == 22 and (seq - 1) % 64 == o // CHUNK:
            out.append((seq, ses, at, build, data[o:o + CHUNK]))
    return sorted(out, key=lambda p: p[0])


class Session:
    """One game session (or one stretch with fg_measure on)."""
    def __init__(self, sid, build):
        self.id, self.build = sid, build
        self.F, self.S, self.P, self.T, self.W, self.sets, self.marks, self.G, self.Q, self.lost, self.broken = [], [], [], [], [], [], [], [], [], 0, 0
        self.K = {}                 # frame: right stick x, y (-128..127); vector x, y (texels of the vector image); 1 = of the far things, 0 = the one at (1600, 1000)

    def done(self):
        self.F = np.array(self.F, F_DT); self.S = np.array(self.S, S_DT); self.P = np.array(self.P, P_DT); self.T = np.array(self.T, T_DT)
        self.G = np.array(self.G, G_DT)
        return self


def read(data):
    """The sessions in a trace file."""
    ses, cur, last_seq, part = [], None, 0, 0
    for seq, sid, at, build, b in pieces(data):
        if cur is None or cur.id != sid:
            cur = Session(sid, build); ses.append(cur); base = None; ms0 = None; flips = None
        if seq != last_seq + 1:
            part += 1; flips = None         # pieces are missing: what was between is not a freeze
        last_seq = seq
        o, ix, rel = 32, None, 0.
        flt = 0. if flips is None else flt
        while o < len(b) and b[o]:
            tag, low = b[o] & 0xf0, b[o] & 15
            n = {0x10: 22, 0x20: 6, 0x30: 4, 0x40: 28, 0x50: 16, 0x60: 10, 0x70: 528, 0x80: 8, 0x90: 18, 0xa0: 120}.get(tag)
            if n is None or o + n > len(b) or (ix is None and tag != 0x40):      # len(b): the last piece of a cut download
                cur.broken += 1
                break
            if tag == 0x40:
                lost, mix, mrel, cnt, ft, ms, _ = struct.unpack_from('<HIIIIII', b, o + 2)
                if base is None:
                    base, ms0 = mrel, ms
                    full = float(mrel)
                else:                       # the clock of the game has 32 bits here: 71 minutes
                    full = mrel + 2. ** 32 * round((base + (ms - ms0) * 1000. - mrel) / 2. ** 32)
                rel, ix = full, mix
                was, flt = flt, full + ((ft - mrel + 2 ** 31) % 2 ** 32 - 2 ** 31)
                # flips that no record S tells of: the mark took their place, because the image had stood for more than 15
                # vblanks, or because a new piece began just then
                n_ = 0 if flips is None or low in (0, 6) else (cnt - flips) % 2 ** 32
                if 0 < n_ < 100000 and flt > was:
                    cur.S.append((flt, n_, max(n_, int(round((flt - was) / VB))), 255, 0, part))
                flips = cnt if cnt and ft else None         # none was seen yet: nothing to count from
                cur.lost += lost
                part += low in (3, 4, 6)
                cur.marks.append((WHY[low] if low < len(WHY) else '?', lost, ix, rel, cnt, ms))
            elif tag == 0x50:
                v = dict(zip(SETS, b[o + 1:o + 16]))
                v['even'], v['early'], v['follow'] = v['early'] >> 1, v['early'] & 1, low
                if not cur.sets or cur.sets[-1][1] != v:
                    cur.sets.append((rel, v))
            elif tag == 0x10:
                d, wait, sub, gate, dn = struct.unpack_from('<5H', b, o + 2)
                slack, = struct.unpack_from('<h', b, o + 12)
                lag, pas, rho = struct.unpack_from('<3H', b, o + 14)
                ix += 1; rel += d * 4
                if (ix & 15) != b[o + 1] >> 4:
                    cur.broken += 1
                    break
                t = lambda v: v * 4. if v != NONE else np.nan
                im = b[o + 21]
                cur.F.append((ix, rel, t(wait), t(sub), t(gate), t(dn), slack * 4. if slack != -32768 else np.nan, t(lag), t(pas),
                              (rho & 0x7fff) / 4096. if rho != NONE else np.nan, b[o + 20] * 64., im & 3, bool(im & 4), bool(im & 8),
                              bool(low & 1), bool(low & 2), bool(low & 4), bool(low & 8), bool(b[o + 1] & 1), bool(b[o + 1] & 2), len(cur.sets) - 1, part))
            elif tag == 0x60:                   # the number of the frame and the pad read: the low 8 bits, near the last ones
                near = lambda low8, last: last + (low8 - last + 128) % 256 - 128
                step, clk = struct.unpack_from('<HI', b, o + 4)
                at = near(b[o + 2], ix)
                was_n, was_at = (cur.T[-1][0], cur.T[-1][1]) if cur.T else (b[o + 1], at)
                if cur.T:                       # 32 bits of us: goes round every 71 minutes
                    clk = cur.T[-1][3] + (int(clk - cur.T[-1][3]) + 2 ** 31) % 2 ** 32 - 2 ** 31
                cur.T.append((near(b[o + 1], was_n + at - was_at), at, step * 4. if step != NONE else np.nan, float(clk), b[o + 3],
                              bool(low & 1), bool(low & 2), bool(low & 4), part))
            elif tag == 0x70:
                va, = struct.unpack_from('<I', b, o + 4)
                cur.W.append((rel, va, struct.unpack_from('<2f', b, o + 8), b[o + 16:o + 528]))
            elif tag == 0x80:
                stick, v = struct.unpack_from('<2b', b, o + 1), struct.unpack_from('<2h', b, o + 4)
                cur.K[ix] = [float(x) if low & 1 else np.nan for x in stick] + [x / 16. if low & 2 and x != -32768 else np.nan for x in v] + [float(low >> 2 & 1) if low & 2 else np.nan]
            elif tag == 0x90:                   # on the clock of the pad reads
                label, sent, before, held, run, unseen, ok = struct.unpack_from('<HI5H', b, o + 2)
                t = lambda v: v * 4. if v != NONE else np.nan
                cur.G.append((rel + (sent - rel + 2 ** 31) % 2 ** 32 - 2 ** 31, low, b[o + 1], label, t(before), t(held), t(run), t(unseen), ok))
            elif tag == 0xa0:
                cur.Q.append((rel, b[o + 1], struct.unpack_from('<HI', b, o + 2), np.frombuffer(b, '<u2', 56, o + 8).astype(int)))
            elif tag == 0x20:
                took, low16 = struct.unpack_from('<2H', b, o + 2)
                full = ix - ((ix - low16 + 32768) % 65536 - 32768)
                cur.P.append((full, low & 7, bool(b[o + 1] & 2), bool(b[o + 1] & 1), bool(low & 8), took * 4. if took != NONE else np.nan))
            else:
                n_, vb = b[o + 1] >> 4, b[o + 1] & 15
                flt += vb * VB + struct.unpack_from('<b', b, o + 2)[0] * 8
                flips = None if flips is None else (flips + n_) % 2 ** 32       # the recording began before the first flip was known
                cur.S.append((flt, n_, vb, low, b[o + 3], part))
            o += n
    return [s.done() for s in ses]


# ---- what was on the screen -----------------------------------------------------------------------------------------
def screen(s):
    """Every image in order: t (us), c (frame it shows: 12 = real frame 12, 12.5 = half way to 13), what, seen (False: reckoned from
    the runtime's own numbers because the game did not ask for the flips just then). And when each real frame was shown."""
    F = s.F
    ok = ~np.isnan(F['done']) & (F['lag'] > 0)       # 0: the runtime had just let go of the pad read (a menu), so it is not known
    due = F['rel'] + F['lag'] + np.where(F['kind'] == 2, VBR, 0.)
    shown = np.full(len(F), np.nan)
    real = s.S[s.S['buf'] <= 1]
    if len(real) and ok.any():
        i = np.flatnonzero(ok)
        k = np.clip(np.searchsorted(real['t'], due[i]), 1, max(1, len(real) - 1))
        k = np.where(np.abs(real['t'][k - 1] - due[i]) < np.abs(real['t'][np.minimum(k, len(real) - 1)] - due[i]), k - 1, np.minimum(k, len(real) - 1))
        near = np.abs(real['t'][k] - due[i]) < VBR / 2
        shown[i[near]] = real['t'][k[near]]
    seen = ~np.isnan(shown)
    shown = np.where(ok & ~seen, due, shown)
    ev = []
    third = {1: ((1, .5),), 2: ((2, 2 / 3), (1, 1 / 3)), 3: ((1, 1 / 3),), 0: ()}
    for f, t, sn in zip(F, shown, seen):
        if np.isnan(t):
            continue
        if not f['direct']:
            for v, back in third[int(f['kind'])]:
                ev.append((t - v * VBR, f['ix'] - back, 'stretched' if f['kind'] == 2 else 'generated', sn, f['part']))
        ev.append((t, float(f['ix']), 'real', sn, f['part']))
    ev.sort(key=lambda e: e[0])
    # fills: generated images that are none of those above
    gen = s.S[(s.S['buf'] == 2) | (s.S['buf'] == 3)]
    if len(ev) and len(gen):
        et = np.array([e[0] for e in ev])
        k = np.clip(np.searchsorted(et, gen['t']), 1, len(et) - 1)
        free = np.minimum(np.abs(et[k] - gen['t']), np.abs(et[k - 1] - gen['t'])) > VBR / 2
        fill = {}
        for p in s.P[(s.P['kind'] == 1) | (s.P['kind'] == 2)]:
            fill.setdefault(int(p['ix']), []).append(p)
        add, used = [], {}
        for g, kk in zip(gen[free], k[free]):
            r = kk - 1
            while r > 0 and ev[r][2] != 'real':
                r -= 1
            n = int(ev[r][1])
            m = used.get(n, 0)
            used[n] = m + 1
            p = fill.get(n, [])
            new = p[m]['new'] if m < len(p) else True
            add.append((g['t'], n + ((1 / 3 if new else .25) if m == 0 else .5), 'fill', True, ev[r][4]))
        ev = sorted(ev + add, key=lambda e: e[0])
    # flips to the game's own buffers that belong to no frame above: the last real frame came back, or the game drew without us
    return ev, shown, seen


def repeats(S):
    """Vblanks that showed the same image again, and vblanks, per flip that was seen. Without the freezes: they are apart."""
    n = (S['n'] > 0) & ~frozen(S)
    return np.where(n, S['vb'] - S['n'], 0), np.where(n, S['vb'], 0)


def still(S):
    """For how many vblanks an image had stood when this flip came. Several flips in one record: the others were one vblank apart."""
    return S['vb'] - np.maximum(S['n'], 1) + 1


def frozen(S):
    """The flips that ended a freeze. Many flips in one record: ViceLua Tuner was not looking, and only the average is known."""
    return (S['n'] > 0) & (still(S) >= STILL) & ((S['n'] <= 3) | (S['vb'] >= STILL * S['n']))


# ---- from the pad read to the screen, with generation on and off -------------------------------------------------------
SETTLE = 1.5e6                  # after a change of settings: the frames under way belong to neither


def lags(s):
    """(time, lag, index of the setting, sure) of every real image that was seen, us. The game counts its frames in the flipArg, of
    which the file has the low 8 bits. While images are generated the runtime knows which frame is which, so the distance between
    that count and the number of the pad read is known, and it stays the same when generation is off. sure: the same distance was
    found before and after (or before, when nothing came after)."""
    F, S = s.F, s.S
    none = np.zeros(0, [('t', 'f8'), ('lag', 'f8'), ('set', 'i4'), ('sure', '?')])
    real = S[(S['buf'] <= 1) & (S['n'] > 0)]
    if len(F) < 10 or len(real) < 10:
        return none
    # the distance, wherever the runtime knew
    i = np.flatnonzero(F['sure'] & F['lock'] & np.isfinite(F['done']) & np.isfinite(F['lag']))
    if not len(i):
        return none
    due = F['rel'][i] + F['lag'][i] + np.where(F['kind'][i] == 2, VBR, 0.)
    o = np.argsort(due)
    i, due = i[o], due[o]
    k = np.clip(np.searchsorted(real['t'], due), 1, len(real) - 1)
    k = np.where(np.abs(real['t'][k - 1] - due) < np.abs(real['t'][k] - due), k - 1, k)
    near = np.abs(real['t'][k] - due) < VBR / 2
    at, d = real['t'][k[near]], (real['arg'][k[near]].astype(int) - F['ix'][i[near]]) % 256
    if len(at) < 10:
        return none
    # the distance as most of 15 in a row see it; a menu may move it
    w = np.lib.stride_tricks.sliding_window_view(np.pad(d, 7, mode='edge'), 15)
    d = np.array([np.bincount(x).argmax() for x in w])
    b = np.searchsorted(at, real['t'], side='right') - 1
    before, after = d[np.maximum(b, 0)], d[np.minimum(b + 1, len(d) - 1)]
    known = b >= 0
    rel, ix = F['rel'], F['ix']
    out = []
    j = np.searchsorted(rel, real['t'], side='right') - 1       # the newest pad read then
    for q in np.flatnonzero(known):
        m = j[q]
        while m >= 0 and real['t'][q] - rel[m] < 400000 and (ix[m] + before[q] - int(real['arg'][q])) % 256:
            m -= 1
        if m >= 0 and 10000 < real['t'][q] - rel[m] < 400000 and F['lock'][m]:
            out.append((real['t'][q], real['t'][q] - rel[m], F['set'][m], before[q] == after[q]))
    return np.array(out, none.dtype)


def lag_lines(s, out=sys.stdout):
    """One line per stretch with the same settings, and the comparison. Returns the stretches."""
    L = lags(s)
    if not len(L) or not s.sets:
        print('retraso del mando: no se pudo medir por las imagenes de la pantalla', file=out)
        return []
    F, S = s.F, s.S
    name = lambda v: ('sin cuadros generados' if not v['fg'] else {3: 'Motion x2', 1: 'Suave x2', 0: 'Baja latencia x2'}.get(v['mode'], 'otro modo'))
    gen = lambda v: 0 if not v['fg'] else 1 if v['mode'] else 2       # 2: Low latency generates images too, but it is not what is compared
    same = lambda v: (gen(v), v['mode'], v['reflex'], v['copy'])
    t0, last = F['rel'][0], max(F['rel'][-1], S['t'][-1])
    cut_, rows, follow = [], [], {}
    for n, (t, v) in enumerate(s.sets):
        end = s.sets[n + 1][0] if n + 1 < len(s.sets) else last
        l = L[(L['t'] >= max(t, t0) + SETTLE) & (L['t'] < end)]
        if v['fg'] and v['mode'] and len(l):
            follow.setdefault(v.get('follow', 0), []).append(l['lag'])
        if cut_ and same(cut_[-1][2]) == same(v):               # only fg_follow or something without effect here changed
            cut_[-1][1] = end
        else:
            cut_.append([max(t, t0), end, v])
    print("\nretraso, de la lectura del mando a la imagen real en la pantalla (medido igual con y sin cuadros generados; sin la tele):", file=out)
    print(f"{'desde':>7}{'dura':>7}  {'':24}{'reales/s':>9}{'imagenes/s':>11}{'media':>9}{'8 de cada 10':>16}", file=out)
    for a, b, v in cut_:
        a += SETTLE
        l = L[(L['t'] >= a) & (L['t'] < b)]
        if len(l) < 60:
            continue
        sure = l['sure'].mean() > .5
        w = (S['t'] >= a) & (S['t'] < b)
        vb = S['vb'][w].sum() * VBR / 1e6
        f = F[(F['rel'] >= a) & (F['rel'] < b)]
        dt = np.diff(f['rel'])[(np.diff(f['ix']) == 1) & f['lock'][1:] & f['lock'][:-1]]       # a menu reads the pad more often
        real = int((f['lock'] & (f['rel'] < b - 4e5)).sum())       # the ones that are missed are not just any: those that stood longer are seen more often
        few = len(l) < .9 * real
        rows.append((gen(v), v, len(l), l['lag'].mean() / 1000, sure and not few))
        print(f"{(a - t0) / 1e6:6.0f}s{(b - a) / 1e6:6.0f}s  {name(v):24}{1e6 / dt[dt < 250000].mean():9.1f}{S['n'][w].sum() / vb if vb else float('nan'):11.1f}{l['lag'].mean() / 1000:6.1f} ms"
              f"{np.percentile(l['lag'], 10) / 1000:8.0f} a {np.percentile(l['lag'], 90) / 1000:.0f} ms" + ('' if sure else '   dudoso: las cuentas del juego cambiaron en medio') + (f'   dudoso: solo se vieron {len(l)} de {real} cuadros' if few else ''), file=out)
    mean = lambda on: (lambda r: sum(x[2] * x[3] for x in r) / sum(x[2] for x in r) if r else None)([x for x in rows if x[0] == on and x[4]])
    on, off = mean(1), mean(0)
    if on is not None and off is not None:
        print(f"  con cuadros generados {on:.1f} ms, sin ellos {off:.1f} ms: {abs(on - off):.1f} ms {'mas' if on > off else 'menos'} con ellos. "
              "La imagen generada ensena la mitad de cada cuadro 16.7 ms antes que la real", file=out)
    elif on is not None:
        print("  falta un rato sin cuadros generados (L1 + R1 + abajo, 2 segundos) en el mismo sitio para poder comparar", file=out)
    if len(follow) > 1:
        print("  segun fg_follow: " + ', '.join(f"{k}: {np.concatenate(v).mean() / 1000:.1f} ms ({sum(map(len, v))} cuadros)" for k, v in sorted(follow.items()) if sum(map(len, v)) >= 60), file=out)
    return rows


# ---- the clock of the game ------------------------------------------------------------------------------------------
REAL = ['after', 'before', 'smooth3', 'smooth3_before', 'smooth5', 'smooth5_before', 'vblanks', 'vblanks_before']


def apart(T):
    """For every T: the game's number of the frame less that of its pad read, as most looks near it saw them."""
    off, out = T['n'] - T['ix'], np.zeros(len(T), 'i8')
    cuts = [0]                                  # in a menu the game counts frames without a pad read, or the other way round
    for i in range(20, len(off), 20):
        if abs(np.median(off[i:i + 20]) - np.median(off[cuts[-1]:i])) >= 2:
            cuts.append(i)
    for a, b in zip(cuts, cuts[1:] + [len(off)]):
        v, c = np.unique(off[a:b], return_counts=True)
        out[a:b] = v[c.argmax()] if len(c) else 0
    return out


def own(s):
    """The step of the game's world for every frame of s.F, us (nan = not known), as the game wrote it down, and what it is:
    (steps, clock or None, mean error in us, that of the next answer, frames compared, by how many frames the two counts would have to
    be moved for it, the clock that fits best, {frames moved: how much the clock less the pad read jumps about, us}).
    Which T belongs to which F: the game's number of the frame less that of the pad read hardly ever changes, so the steps stand where
    most looks saw them. Moving them is only tried, never done: the game may write its clock on another thread and not together with
    the pad read, and then a wrong clock, or the frame next to it, can fit as well as the right one or better. So there is no name
    above FITS, nor when another answer comes near, nor when the frames would have to be moved."""
    F, T = s.F, s.T
    out = np.full(len(F), np.nan)
    if len(T) < 30 or len(F) < 30:
        return out, None, np.nan, np.nan, 0, 0, None, {}
    pos = {int(x): i for i, x in enumerate(F['ix'])}
    at = T['n'] - apart(T)                      # the pad read it belongs to
    st = steps(F)
    least = max([w[2][1] for w in s.W if 0 < w[2][1] < .2] or [0.]) * 1e6 if T['floor'].any() else 0.
    cl = {k: np.maximum(st[k], least) for k in REAL}
    cl['equal'] = np.where(F['lock'] & F['sure'], np.nanmedian(T['step']), np.nan)
    low = np.min(list(cl.values()), axis=0)
    known = np.isfinite(low)
    best = []
    def place(side, what=T['step']):
        g = np.full(len(F), np.nan)
        for x, d in zip(at + side, what):
            i = pos.get(int(x))
            if i is not None:
                g[i] = d
        return g
    def jumps(side):                            # the 5 to 95 % of clock less pad read, about its middle over 31 frames
        d = place(side, T['clk']) - F['rel']
        if len(d) < 60:
            return np.nan
        q = np.lib.stride_tricks.sliding_window_view(d, 31)
        ok = np.isfinite(q).all(1)
        if ok.sum() < 30:
            return np.nan
        e = q[ok, 15] - np.median(q[ok], axis=1)
        return float(np.subtract(*np.percentile(e, [95, 5])))
    def fit(g):
        ok = known & np.isfinite(g)
        with np.errstate(invalid='ignore'):
            held = ok & (g < .5 * low)          # the game held its clock back: that says nothing about which clock it is
        if held.sum() < .3 * ok.sum():
            ok &= ~held
        return {k: float(np.minimum(np.abs(g[ok] - v[ok]), 8000.).mean()) if ok.sum() >= 30 else np.inf for k, v in cl.items()}, int(ok.sum())
    G = {side: place(side) for side in range(-3, 4)}
    for side, g in G.items():
        e, n = fit(g)
        best += [(e[k], k, side, n) for k in e]
    best.sort(key=lambda b: b[0])
    e, k, side, n = best[0]
    if not np.isfinite(e):
        return out, None, np.nan, np.nan, 0, 0, None, {}
    nxt = min([b[0] for b in best if FAMILY[b[1]] != FAMILY[k] or (b[2] != side and k != 'equal')] or [np.inf])
    if k == 'equal':                            # nothing tells one constant from another
        side = 0
    sure = side == 0 and e <= FITS and nxt >= 2 * e + 60 and n >= 150
    jump = {z: jumps(z) for z in range(-2, 3)}
    g = G[0]                                    # as they were seen
    return g, k if sure else None, e, nxt, n, side, k, jump


def shown_by(F, g):
    """Is the picture of a frame the one its step belongs to? RHO, the ratio of the motion of two frames, against the ratio of the
    steps, with the steps moved by -2 to 2 frames: {move: (mean error, pairs)}."""
    r, out = F['rho'], {}
    use = (r > .5) & (r < 2) & (r != 1) & F['hist'] & F['lock'] & F['sure']
    for m in range(-2, 3):
        a = np.full(len(F), np.nan)
        x = np.full(len(F), np.nan)
        i = np.arange(max(1, 1 - m), min(len(F), len(F) - m))
        near = (F['ix'][i + m] - F['ix'][i] == m) & (F['ix'][i + m] - F['ix'][i + m - 1] == 1)
        with np.errstate(invalid='ignore', divide='ignore'):
            x[i] = np.where(near, np.log(g[i + m - 1] / g[i + m]), np.nan)
            a[use] = np.log(r[use])
        out[m] = (a, x)
    ok = np.all([np.isfinite(a) & np.isfinite(x) & (np.abs(x) < 1.2) for a, x in out.values()], axis=0)
    spread = np.max([np.where(ok, x, 0.) for _, x in out.values()], axis=0) - np.min([np.where(ok, x, 0.) for _, x in out.values()], axis=0)
    ok &= spread > .08
    return {m: (float(np.minimum(np.abs(a[ok] - x[ok]), .3).mean()) if ok.any() else np.nan, int(ok.sum())) for m, (a, x) in out.items()}


def around(s, out=sys.stdout):
    """What lies around the block of the clock: other clocks of the same make, and every number that goes with the step."""
    if not s.W:
        print('la traza no guarda lo que rodea al reloj', file=out)
        return []
    found = []
    w = [np.frombuffer(x[3], '<u4') for x in s.W]
    f = [np.frombuffer(x[3], '<f4') for x in s.W]
    print(f"alrededor del reloj del juego ({len(w)} fotos de 512 bytes; paso mas pequeno que permite: {s.W[-1][2][1] * 1000:.2f} ms, y el numero de antes: {s.W[-1][2][0] * 1000:.2f} ms)", file=out)
    own_ = np.array([x[64 + 3] for x in f], 'f8')
    for i in range(128 - 6):
        ok = sum(bool(0 < x[i + 3] < 1 and abs(x[i + 3] * x[i + 5] - 1) < 1e-3 and 0 <= x[i + 6] < 1.001 and y[i + 1] and int(y[i]) - int(y[i + 2]) - int(y[i + 4]) in (-1, 0, 1, 2))
                 for x, y in zip(f, w))
        if ok >= .8 * len(w):
            d = np.array([x[i + 3] for x in f], 'f8')
            with np.errstate(all='ignore'):
                q = d / own_
            found.append(i * 4 - 256)
            print(f"  {i * 4 - 256:+5d}: otro reloj igual" + (' (este)' if i == 64 else '') + f", paso {np.median(d) * 1000:.2f} ms, respecto a este {np.nanmin(q):.3f} a {np.nanmax(q):.3f}", file=out)
    for i in range(128):
        d = np.array([x[i] for x in f], 'f8')
        with np.errstate(all='ignore'):
            if any(0 <= i * 4 - 256 - o < 28 for o in found) or not np.isfinite(d).all() or not ((d > 1e-4) & (d < 1000)).all() or np.ptp(d) == 0 or np.ptp(own_) == 0:
                continue
            c = np.corrcoef(d, own_)[0, 1]
        if abs(c) > .9:
            print(f"  {i * 4 - 256:+5d}: un numero que va con el paso, {np.median(d):.5g} (relacion {c:+.2f})", file=out)
    return found


def steps(F, real=None):
    """How far the game moved on in every frame, us, for each clock that is possible. nan = not known. real: when each real
    frame came to the screen, in order; with it there is also the clock that goes by the last of them before the pad read."""
    rel, top = F['rel'], F['rel'] - F['wait']
    out = {}
    ok = F['lock'] & F['sure']
    for name, t, n in (('after', rel, 1), ('before', top, 1), ('smooth3', rel, 3), ('smooth3_before', top, 3), ('smooth5', rel, 5), ('smooth5_before', top, 5)):
        d = np.full(len(F), np.nan)
        if len(F) > n:
            good = (F['ix'][n:] - F['ix'][:-n] == n) & ok[n:] & ok[:-n]
            d[n:] = np.where(good, (t[n:] - t[:-n]) / n, np.nan)
        d[(d < 8000) | (d > 120000)] = np.nan
        out[name] = d
    out['equal'] = np.where(ok, 33367., np.nan)
    late = np.full(len(F), np.nan)
    if len(F) > 1:
        late[1:] = np.where(np.diff(F['ix']) == 1, out['after'][:-1], np.nan)
    out['late'] = late
    for name, of in (('vblanks', 'after'), ('vblanks_before', 'before')):
        out[name] = np.maximum(1., np.floor(out[of] / VB + .5)) * VB
    if real is not None and len(real) > 10:
        for name, t, of in (('flip', rel, 'after'), ('flip_before', top, 'before')):
            k = np.searchsorted(real, np.where(np.isnan(t), -np.inf, t), side='right') - 1
            last = np.where(k >= 0, real[np.maximum(k, 0)], np.nan)
            d = np.full(len(F), np.nan)
            d[1:] = np.where(np.isfinite(out[of][1:]), np.maximum(8000., np.diff(last)), np.nan)
            out[name] = d
    return out


def clock(F, real=None, clip=.3, apart=.08, even=.02):
    """The same reckoning as fg_clock.h, over the whole stretch, and with the clocks of MORE as possible answers:
    (name or None, standard errors, pairs, mean error per clock, why there is no name, more numbers)."""
    if len(F) < 10:
        return None, 0., 0, {}, 'few', {}
    st = steps(F, real)
    y = np.full(len(F), np.nan)
    r = F['rho']
    use = (r > .5) & (r < 2) & (r != 1) & F['hist'] & F['lock'] & F['sure']
    y[use] = np.log(r[use])
    names = [c for c in CLOCKS + MORE if c in st]
    X = []
    for c in names:
        x = np.full(len(F), np.nan)
        with np.errstate(invalid='ignore', divide='ignore'):
            x[1:] = np.where(np.diff(F['ix']) == 1, np.log(st[c][:-1] / st[c][1:]), np.nan)
        X.append(x)
    X = np.array(X)
    base = X[:len(CLOCKS)]                          # these say which pairs count, as on the console
    known = ~np.isnan(y) & ~np.isnan(X).any(0)
    known[known] &= (np.abs(base[:, known]) < 1.2).all(0)
    lo, hi = base.min(0), base.max(0)
    with np.errstate(invalid='ignore'):
        good, calm = known & (hi - lo >= apart), known & (hi < even) & (lo > -even)
    n, nc = int(good.sum()), int(calm.sum())
    # pairs in a row: a measurement that follows the game leaves a mark there, noise does not
    q = np.clip(y, -clip, clip)
    row = np.flatnonzero(~np.isnan(q[1:]) & ~np.isnan(q[:-1]) & (np.diff(F['ix']) == 1)) + 1
    pr = q[row] * q[row - 1]
    link = float((pr.sum() - len(row) * np.nanmean(q) ** 2) / np.sqrt((pr ** 2).sum() + 1e-12)) if len(row) else 0.
    more = dict(calm=nc, noise=float(np.minimum(np.abs(y[calm]), clip).mean()) if nc else float('nan'), link=link)
    if n < 60:
        return None, 0., n, {}, 'few', more
    e = np.minimum(np.abs(y[good] - X[:, good]), clip)
    m = e.mean(1)
    b = int(m.argmin())
    z = [(e[k] - e[b]).mean() / (((e[k] - e[b]).std() + 1e-6) / n ** .5) if m[k] - m[b] >= .005 else 0. for k in range(len(names)) if FAMILY[names[k]] != FAMILY[names[b]]]
    sure = float(min(z))
    why = ('none' if m[b] > clip / 2 else 'calm' if nc < 20 else 'none' if m[b] > 1.25 * more['noise'] + .005 else
           'loose' if names[b] == 'equal' and (len(row) < 20 or abs(link) < 5) else 'unsure' if sure < 5 else None)
    return None if why else names[b], sure, n, dict(zip(names, (float(v) for v in m))), why, more


def judder(s, ev, a, b, lim=(4000., 9000.), g=None):
    """Steps on the screen against the steps of the game: per clock (rms error in ms, errors over 4 and over 9 ms, images).
    g: the game's own steps, from own()."""
    F = s.F
    if not len(ev) or len(F) < 3:
        return {}
    ix0 = int(F['ix'][0])
    size = int(F['ix'][-1]) - ix0 + 2
    if size > 5_000_000:
        return {}
    t = np.array([e[0] for e in ev]); c = np.array([e[1] for e in ev]); part = np.array([e[4] for e in ev])
    w = (t >= a) & (t < b)
    t, c, part = t[w], c[w], part[w]
    out = {}
    clocks = steps(F, np.array([e[0] for e in ev if e[2] == 'real']))
    if g is not None and np.isfinite(g).sum() > 30:
        clocks[OWN] = np.where(F['lock'] & F['sure'], g, np.nan)
    for name, d in clocks.items():
        g = np.full(size, np.nan)               # step of frame ix0 + i
        g[F['ix'] - ix0] = d
        good = ~np.isnan(g)
        pos = np.concatenate([[0.], np.cumsum(np.where(good, g, 0.))])
        bad = np.concatenate([[0], np.cumsum(~good)])
        q = c - ix0
        i = np.floor(q + 1e-6).astype(int)
        fr = q - i
        inside = (i >= 0) & (i + 1 < size)
        i = np.clip(i, 0, size - 2)
        # a fill moves on by the last step, an image between two frames by the step to the next one
        nxt = np.where(good[i + 1], g[i + 1], g[i])
        p = pos[i + 1] + fr * np.where(np.isnan(nxt), 0., nxt)
        dt = np.diff(t)
        ok = inside[1:] & inside[:-1] & (bad[i[1:] + 1] == bad[i[:-1] + 1]) & (part[1:] == part[:-1]) & (dt < 200000) & (dt > 4000)
        e = np.diff(p)[ok] - dt[ok]
        out[name] = (float(np.sqrt((e ** 2).mean())) / 1000 if len(e) else float('nan'), int((np.abs(e) > lim[0]).sum()), int((np.abs(e) > lim[1]).sum()), len(e))
    return out


def own_lines(s, own_, out):
    g, kind, err, nxt, n, side, near, jump = own_
    F, T = s.F, s.T
    st = steps(F)
    moved = f', con las cuentas de cuadros movidas {side:+d}' if side else ', con las cuentas de cuadros como se vieron'
    if kind:
        print(f"reloj del juego, leido de su memoria: {CLOCK_ES[kind]}{moved} ({n} cuadros, se aparta {err / 1000:.2f} ms de media; la siguiente respuesta, {nxt / 1000:.2f} ms)", file=out)
    elif near:
        print(f"reloj del juego, leido de su memoria: no se sabe ({n} cuadros). Lo que menos se aparta es {CLOCK_ES[near]}{moved}: {err / 1000:.2f} ms de media, y la siguiente respuesta {nxt / 1000:.2f} ms. "
              f"Para darlo por bueno hacen falta {FITS / 1000:.2f} ms o menos sin mover las cuentas, y la siguiente al doble", file=out)
        if n >= 150 and (err > FITS or side):
            print("  o el juego no lo escribe a la vez que lee el mando, o avanza con otra cosa: con esto no se cambia nada en ViceLua Tuner", file=out)
    else:
        print('reloj del juego, leido de su memoria: no se sabe, faltan cuadros', file=out)
    if any(np.isfinite(v) for v in jump.values()):
        print("  lo que baila el reloj respecto a la lectura del mando (90 % de los cuadros), segun los cuadros que se muevan las cuentas: "
              + ', '.join(f'{z:+d}: {v / 1000:.2f} ms' for z, v in jump.items() if np.isfinite(v)), file=out)
    if len(T) >= 100:                           # how often a look came between the two
        off = apart(T)
        early = int((T['n'] - T['ix'] > off).sum())
        late = int((T['old'][1:] & (T['n'][:-1] - T['ix'][1:] < off[1:])).sum())
        ms = late / len(T) * float(np.median(T['since']))
        print(f"  una mirada vio la lectura del mando y todavia el reloj anterior en {late} de {len(T)} cuadros, y el reloj nuevo antes que la lectura en {early}: "
              + ('se escribe antes de la lectura o casi a la vez' if late < .05 * len(T) else f'se escribe unos {ms:.0f} ms despues de la lectura, de media' if late < .8 * len(T) else f'se escribe {ms:.0f} ms despues de la lectura, o mas'), file=out)
    d = g[np.isfinite(g)]
    if len(d) < 30:
        return
    even = np.abs(d - np.median(d)) < 1000
    held = np.isfinite(g) & (g < .6 * st['after']) & (g < .6 * st['before'])
    off = (np.diff(T['clk']) - T['step'][1:])[~T['miss'][1:]] if len(T) > 1 else np.zeros(0)
    off = off[np.isfinite(off)]
    print(f"  paso del mundo: mediana {np.median(d) / 1000:.2f} ms, de {np.percentile(d, 1) / 1000:.1f} a {np.percentile(d, 99) / 1000:.1f} (98 % de los cuadros), el mayor {d.max() / 1000:.1f}, parejo (1 ms) el {even.mean() * 100:.0f} %, "
          f"de mas de 41,7 ms {(d > 41700).sum() / max(1e-9, d.sum() / 6e7):.0f} por minuto; leidos {len(T)}, saltados {int(T['miss'].sum()) - 1 if len(T) else 0}", file=out)
    if held.any():
        t = F['rel'][held]
        runs = 1 + int((np.diff(t) > 500000).sum())
        print(f"  el juego freno su reloj en {int(held.sum())} cuadros, {runs} veces (el primero a los {(t[0] - F['rel'][0]) / 1e6:.0f} s): ahi el mundo va lento de verdad, no es cosa de las imagenes", file=out)
    if len(off) and np.percentile(np.abs(off), 95) > 64:
        print(f"  ojo: el reloj no avanza lo que dice el paso (se aparta {np.median(np.abs(off)) / 1000:.2f} ms): el paso esta suavizado o recortado, y el reloj no", file=out)
    v = shown_by(F, g)
    m = min(v, key=lambda k: v[k][0] if np.isfinite(v[k][0]) else 9.)
    if v[m][1] >= 200:
        rest = min(v[k][0] for k in v if k != m)
        say = 'no se sabe de que cuadro es cada imagen' + ('' if kind else ', porque no se sabe de cual es cada paso') if not kind or rest < v[m][0] * 1.15 else 'cada imagen es del cuadro que ViceLua Tuner cree' if m == 0 else f'OJO: cada imagen lleva el paso de {abs(m)} cuadro(s) {"despues" if m > 0 else "antes"}: ViceLua Tuner empareja mal'
        print(f"  {say} ({v[m][1]} parejas, error {v[m][0]:.3f}, el siguiente {rest:.3f})", file=out)


# ---- output ---------------------------------------------------------------------------------------------------------
def med(x):
    x = x[~np.isnan(x)]
    return float(np.median(x)) if len(x) else float('nan')


def table(s, each=60., out=sys.stdout):
    F, S = s.F, s.S
    if len(F) < 2:
        print('menos de dos cuadros en esta parte', file=out)
        return
    ev, shown, seen = screen(s)
    mem = own(s)
    g, kind = mem[:2]
    mine = np.isfinite(g).sum() > 30
    names = dict(CLOCK_ES, **({} if kind else {OWN: 'su propio paso (cuadro sin confirmar)'}))
    t0 = F['rel'][0]
    end = F['rel'][-1]
    print(f"{'min':>4}{'reales/s':>9}{'pantalla/s':>11}{'repite':>8}{'parones':>9}{'el mayor':>10}{'rellenos':>9}{'estira':>7}{'tarde':>6}{'retraso':>8}{'pase':>6}{'holgura':>8}{'espera':>7}   "
          f"saltos de mas de 9 ms por minuto segun el reloj: " + (f"{names[OWN]} / " if mine else '')
          + f"{CLOCK_ES['after']} / {CLOCK_ES['before']} / {CLOCK_ES['smooth3']} / {CLOCK_ES['equal']}", file=out)
    rp, vb = repeats(S)
    fz, ms = frozen(S), still(S) * VBR / 1000
    st_t = stretched(S)
    et = np.array([e[0] for e in ev]) if ev else np.zeros(0)
    fills = np.array([e[2] == 'fill' for e in ev]) if ev else np.zeros(0, bool)
    k, rows = 0, []
    while t0 + k * each * 1e6 < end:
        a, b = t0 + k * each * 1e6, t0 + (k + 1) * each * 1e6
        f = F[(F['rel'] >= a) & (F['rel'] < b)]
        w = (S['t'] >= a) & (S['t'] < b)
        cov = vb[w].sum() * VBR / 6e7           # minutes that the flips cover, without the freezes
        hold = ms[w & fz]
        dt = np.diff(f['rel'])[np.diff(f['ix']) == 1] if len(f) > 1 else np.zeros(0)
        dt = dt[dt < 250000]
        fps = 1e6 / dt.mean() if len(dt) else float('nan')
        j = judder(s, ev, a, b, g=g)
        per = lambda n: n / cov if cov > .02 else float('nan')
        q = [j[c][2] / (j[c][3] / 3596.) if c in j and j[c][3] else float('nan') for c in ((OWN,) if mine else ()) + ('after', 'before', 'smooth3', 'equal')]
        row = (k, fps, S['n'][w & ~fz].sum() / (cov * 60) if cov > .02 else float('nan'), per(rp[w].sum()), len(hold), hold.max() if len(hold) else 0., per(fills[(et >= a) & (et < b)].sum() if len(et) else 0),
               per(((st_t >= a) & (st_t < b)).sum() if len(S) else (f['kind'] == 2).sum()), per(f['late'].sum()), med(f['lag'][f['sure']]) / 1000, med(f['pass']) / 1000, med(f['slack']) / 1000, med(f['wait']) / 1000)
        rows.append(row + tuple(q))
        print(f"{row[0]:4d}{row[1]:9.2f}{row[2]:11.2f}{row[3]:8.1f}{row[4]:9d}{row[5]:7.0f} ms{row[6]:9.1f}{row[7]:7.1f}{row[8]:6.1f}{row[9]:8.1f}{row[10]:6.2f}{row[11]:8.1f}{row[12]:7.1f}   "
              + ' / '.join(f'{x:.0f}' for x in q), file=out)
        k += 1
    # the pass waits for work of the next frame: seen on the console only while the commands of that one came soon after the GPU was done
    long_ = F['pass'] > 6000
    eop, ready = F['rel'] + F['done'] - F['pass'], F['rel'] + F['sub'] - F['gate']
    gap = np.where(np.diff(F['ix']) == 1, ready[1:] - eop[:-1], np.nan)
    free = np.append(gap >= 28000, False)
    name, sure, n, m, why, more = clock(F, np.array([e[0] for e in ev if e[2] == 'real']))
    got = np.isfinite(F['wait']).mean() * 100
    print(f"\n{len(F)} cuadros, {s.lost} perdidos | espera propia conocida en el {got:.1f} % | cuadros con su imagen vista en pantalla: "
          f"{seen.sum() * 100. / max(1, np.isfinite(shown).sum()):.1f} % (el resto, calculada)", file=out)
    print(f"parones (la misma imagen {STILL * VBR / 1000:.0f} ms o mas; no cuentan en 'repite'): {int(fz.sum())}"
          + (f", el mayor de {ms[fz].max():.0f} ms, {ms[fz].sum() / 1000:.1f} s en total, {int((S['vb'] - S['n'])[fz].sum())} repeticiones" if fz.any() else ''), file=out)
    print(f"pases de mas de 6 ms: {int(long_.sum())} | cuadros tarde: {int(F['late'].sum())}, de ellos {int((F['late'] & long_).sum())} con un pase asi | "
          f"sin cola en la GPU: {free.sum() * 100. / len(F):.0f} % de los cuadros, con {int((F['late'] & free).sum())} tarde", file=out)
    lag_lines(s, out)
    print(file=out)
    if any(not v['fg'] for _, v in s.sets):
        print("en los ratos sin cuadros generados cada imagen sale dos veces: 'repite' y 'pantalla/s' de la tabla cuentan eso tambien", file=out)
    if s.broken:
        print(f'{s.broken} trozos del archivo no se pudieron leer hasta el final', file=out)
    if len(s.T):
        own_lines(s, mem, out)
    print(f"reloj del juego{', por la imagen' if len(s.T) else ''}: {CLOCK_ES[name] if name else WHY_NOT[why]} ({n} parejas" + (f", {sure:.1f} errores tipicos respecto al siguiente, {more['calm']} parejas en calma"
          + (f" con un ruido de {more['noise']:.3f}" if more['calm'] else '') if m else '') + ')', file=out)
    if name == 'late':
        print("  cuidado: 'un cuadro tarde' tambien sale cuando ViceLua Tuner atribuye cada lectura del mando al cuadro siguiente. No basta para cambiar nada.", file=out)
    if m:
        print('  error medio: ' + ', '.join(f'{CLOCK_ES[c]} {v:.3f}' for c, v in sorted(m.items(), key=lambda z: z[1])), file=out)
    j = judder(s, ev, -1e18, 1e18, g=g)
    for c in [OWN] + CLOCKS + MORE:
        if c in j and j[c][3]:
            print(f"  si el juego avanza con {names[c]:25} error por imagen {j[c][0]:5.2f} ms, mas de 4 ms {j[c][1] * 3596. / j[c][3]:5.0f} por minuto, mas de 9 ms {j[c][2] * 3596. / j[c][3]:5.0f}", file=out)
    return rows


def slow(F):
    """The mean time between finished frames as the runtime keeps it, and where it is a slow zone."""
    e, m, out = F['rel'] + F['done'], 33367., np.zeros(len(F))
    for i in range(1, len(F)):
        d = e[i] - e[i - 1]
        if 0 < d < 100000:
            m = (m * 7 + d) / 8
        out[i] = m
    return out >= SLOW


def compare(s, out=sys.stdout):
    """fg_even and fg_follow are switched while playing, by the user or by the daemon, which measures what they do: what the screen
    showed with each of them, only in slow zones, where they act. Steps are those of the world by the pad reads, one per vblank."""
    F = s.F
    if len(F) < 300 or not s.sets:
        return []
    ev, shown, _ = screen(s)
    n = len(F)
    rep, bad, sq, vb = np.zeros(n), np.zeros(n), np.zeros(n), np.zeros(n)
    at = {int(x): i for i, x in enumerate(F['ix'])}
    last = None
    for t, c, what, _, part in ev:
        k = int(np.floor(c + 1e-6))
        i, fr = at.get(k), c - k
        j = at.get(k + 1) if fr > 1e-3 and what != 'fill' else at.get(k - 1)
        if i is None or j is None:
            last = None
            continue
        p = F['rel'][i] + fr * abs(F['rel'][j] - F['rel'][i])
        if last and part == last[2] and 4000 < t - last[0] < 200000:
            v = max(1, int(round((t - last[0]) / VBR)))
            e = p - last[1] - VBR
            f = max(i, j) if what != 'fill' else i
            rep[f] += v - 1
            vb[f] += v
            bad[f] += v - 1 + (abs(e) > 9000)
            sq[f] += (v - 1) * VBR ** 2 + e * e
        last = (t, p, part)
    use = slow(F) & F['lock'] & F['sure']
    use[1:] &= np.diff(F['ix']) == 1
    use[0] = False
    dt = np.append(0., np.diff(F['rel']))
    key = np.array([(s.sets[k][1]['follow'], s.sets[k][1]['even']) if k >= 0 else (0, 0) for k in F['set']])
    # the fills of step 4 repeat fewer images too, and they begin a while after the game does: only the frames of one step
    step = np.array([s.sets[k][1]['copy'] * 100 + s.sets[k][1]['shaders_open'] if k >= 0 else -1 for k in F['set']])
    if use.any():
        v, c = np.unique(step[use], return_counts=True)
        use &= step == v[c.argmax()]
    rows = []
    for a in sorted(set(map(tuple, key))):
        w = use & (key == a).all(1)
        if vb[w].sum() >= 600:                  # 10 s
            m = vb[w].sum() / 3596.
            rows.append((*a, m, 1e6 / dt[w].mean(), rep[w].sum() / m, bad[w].sum() / m, (sq[w].sum() / vb[w].sum()) ** .5 / 1000, np.nanmean(np.where(F['sure'][w], F['lag'][w], np.nan)) / 1000))       # without the offset the game's own figure is a whole frame too low
    if len(rows) > 1:
        print("en las zonas pesadas (el juego tarda mas de 34,6 ms por cuadro), segun lo que estaba puesto en cada momento:", file=out)
        print(f"{'fg_follow':>11}{'fg_even':>9}{'minutos':>9}{'reales/s':>10}{'repite':>8}{'saltos > 9 ms':>15}{'desigual':>10}{'retraso':>9}", file=out)
        for x in rows:
            print(f"{x[0]:11d}{x[1]:9d}{x[2]:9.1f}{x[3]:10.2f}{x[4]:8.0f}{x[5]:15.0f}{x[6]:7.2f} ms{x[7]:9.0f}", file=out)
        print("  repite y saltos, por minuto. Con menos de unos 2 minutos de cada uno manda la carretera, no el ajuste", file=out)
    return rows


def stages(s):
    """Per frame, us: what the threads and the GPU needed. nan where it cannot be told.
    u     the game's own thread: from this pad read until it asks for the next one
    r     recording: from there, or from when the thread was free of the frame before (its submit, or the end on the GPU of the
          one before that, if later), until the last commands were ready, without the wait for our pass
    tail  the GPU after the last commands (or after the frame before, if that was later)
    period between the ends of two frames: with the GPU at its limit this is what a frame costs
    pas   our interpolation
    The game may also wait until an earlier frame is on the screen, and nothing in the runtime says whether it does. Three
    answers are tried and the one is taken that leaves the most even times for r: 'waits' says which. A wait of another kind
    stays inside u or r, so take them as upper limits."""
    F = s.F
    n = len(F)
    rel, sub = F['rel'], F['rel'] + F['sub']
    eop = rel + F['done'] - F['pass']
    # without a pass of its own, or when that was missed: the usual one
    eop = np.where(np.isnan(eop) & ~F['direct'], rel + F['done'] - med(F['pass']), np.where(F['direct'], rel + F['done'], eop))
    o = {k: np.full(n, np.nan) for k in ('u', 'r', 'tail', 'period', 'pas')}
    o['pas'] = F['pass'].copy()
    o['waits'] = 'nothing'
    if n < 3:
        return o
    _, shown, _ = screen(s)
    nx = np.diff(F['ix']) == 1
    o['u'][:-1] = np.where(nx, rel[1:] - F['wait'][1:] - rel[:-1], np.nan)
    o['u'][(o['u'] < 0) | (o['u'] > 200000)] = np.nan
    lim = lambda a: np.where(np.isnan(a), -np.inf, a)
    start = lim(rel + o['u'])
    start[1:] = np.where(nx, np.maximum(start[1:], lim(sub[:-1])), np.nan)
    start[2:] = np.where(nx[1:] & nx[:-1], np.maximum(start[2:], lim(eop[:-2])), np.nan)
    best = None
    for name, back in (('nothing', 0), ('the real frame two before', 2), ('the real frame before', 1)):
        a = start.copy()
        if back:
            near = F['ix'][back:] - F['ix'][:-back] == back
            a[back:] = np.where(near, np.maximum(a[back:], lim(shown[:-back])), np.nan)
        x = np.where(np.isfinite(a), sub - F['gate'] - a, np.nan)
        ok = x[np.isfinite(x) & F['lock'] & F['sure']]
        if len(ok) < 20 or np.percentile(ok, 10) < -1000:       # it would have been ready before it could begin
            continue
        spread = np.percentile(ok, 75) - np.percentile(ok, 25)
        if best is None or spread < best * .9:
            best, o['r'], o['waits'] = spread, x, name
    # negative: the game's thread was waiting for the recording (it asks for the pad later than it could)
    short = o['r'] < 500
    o['u'] = np.where(short, np.maximum(500., o['u'] + o['r'] - 500), o['u'])
    o['r'] = np.where(short, 500., o['r'])
    prev = np.where(np.isnan(eop[:-1]), sub[1:], eop[:-1])
    o['tail'][1:] = np.where(nx, eop[1:] - np.maximum(sub[1:], prev), np.nan)
    o['tail'][o['tail'] < 0] = np.nan
    o['period'][1:] = np.where(nx, eop[1:] - eop[:-1], np.nan)
    return o


def simulator(s, path):
    """u r tail f per frame, for a copy of fsim.c that takes rep=FILE. What the GPU does before the last commands arrive is not
    in the trace: tail holds whatever was left of it, so the first part of the GPU's work has to be (nearly) nothing there."""
    st = stages(s)
    F = s.F
    waits = st.pop('waits')
    ok = F['lock'] & F['sure'] & np.isfinite(st['u']) & np.isfinite(st['r']) & (st['u'] + st['r'] < 400000)
    if ok.sum() < 50:
        print('no hay cuadros suficientes para el simulador')
        return 0
    usual = {k: med(v[ok]) for k, v in st.items()}
    with open(path, 'w') as f:
        f.write('# u r tail f, us | fg_measure, session %d | medians %s | ends of frames %.2f ms apart | waits for: %s\n' % (
            s.id, ' '.join('%s %.0f' % (k, usual[k]) for k in ('u', 'r', 'tail', 'pas')), usual['period'] / 1000, waits))
        for i in np.flatnonzero(ok):
            u, r, tail, pas = (st[k][i] if np.isfinite(st[k][i]) else usual[k] for k in ('u', 'r', 'tail', 'pas'))
            f.write('%.0f %.0f %.0f %.0f\n' % (u, r, max(200., tail), min(12000., max(500., pas))))
    w = {'nothing': (1, 'ningun cuadro anterior'), 'the real frame before': (0, 'que el cuadro anterior este en pantalla'),
         'the real frame two before': (2, 'que el cuadro de dos antes este en pantalla')}[waits]
    print(f'al grabar, el juego parece esperar a {w[1]}. Para el simulador: wait={w[0]} split=.5 kick=.5 sfe=.5 g=1000 rep={path}')
    return int(ok.sum())


def frames_csv(s, path):
    ev, shown, seen = screen(s)
    between = {}
    last = None
    for t, c, what, sn, _ in ev:                # what stood between this real frame and the one before
        if what == 'real':
            last = int(c)
        between.setdefault(int(np.ceil(c - 1e-6)) if what != 'fill' else int(c) + 1, []).append((t, what))
    rp = np.where(s.S['n'] > 0, s.S['vb'] - s.S['n'], 0)      # the freezes too: here it is per frame
    rt = s.S['t'][rp > 0]
    rn = rp[rp > 0]
    g, kind = own(s)[:2]
    with open(path, 'w') as f:
        f.write('cuadro,mando_antes_us,mando_us,espera,ordenes,puerta,pase_empieza,fin_gpu_y_pase,pase,holgura,en_pantalla_us,visto,imagenes_antes,repeticiones,rho,margen,'
                'tarde,gpu_al_limite,aparte,seguro,' + ('paso_del_juego,' if kind or not len(s.T) else 'paso_del_juego_cuadro_sin_confirmar,') + ','.join(SETS + MORE_SETS) + ',palanca_x,palanca_y,vector_x,vector_y,vector_lejos\n')
        z = lambda v: '' if np.isnan(v) else '%.0f' % v
        prev = np.nan
        for x, t, sn, gs in zip(s.F, shown, seen, g):
            im = '+'.join(w for tt, w in sorted(between.get(int(x['ix']), [])) if w != 'real')
            r = int(rn[(rt > prev + 4000) & (rt <= t + 4000)].sum()) if np.isfinite(prev) and np.isfinite(t) else ''
            f.write(','.join([str(x['ix']), z(x['rel'] - x['wait']), z(x['rel']), z(x['wait']), z(x['sub']), z(x['gate']), z(x['done'] - x['pass']), z(x['done']), z(x['pass']),
                              z(x['slack']), z(t), str(int(sn)), im, str(r), '' if np.isnan(x['rho']) else '%.4f' % x['rho'], z(x['margin']),
                              *(str(int(x[k])) for k in ('late', 'gpu', 'aside', 'sure')), z(gs), *(str(v) for v in (s.sets[x['set']][1].values() if s.sets else [''] * (len(SETS + MORE_SETS)))),
                              *('' if np.isnan(v) else '%g' % v for v in s.K.get(int(x['ix']), [np.nan] * 5))]) + '\n')
            prev = t
    return len(s.F)


def steps_csv(s, path):
    rel = {int(x['ix']): x['rel'] for x in s.F}
    with open(path, 'w') as f:
        f.write('cuadro_del_juego,ultima_lectura_del_mando,mando_us,paso_us,reloj_us,ms_desde_la_mirada_anterior,una_mirada_antes_ya_vio_esa_lectura,faltan_antes\n')
        for x in s.T:
            f.write(f"{x['n']},{x['ix']},{rel.get(int(x['ix']), float('nan')):.0f},{x['step']:.0f},{x['clk']:.0f},{x['since']},{int(x['old'])},{int(x['miss'])}\n".replace('nan', ''))
    return len(s.T)


def waits(s, out=sys.stdout):
    """Where the long passes lost their time, and who uses which queue of the GPU (records G and Q, fg_queue.h)."""
    G, Q = s.G, s.Q
    if not len(G) and not Q:
        return
    print("\npases largos (mas de 6 ms), por donde pierden el tiempo:", file=out)
    for q in np.unique(G['queue']):
        g = G[G['queue'] == q]
        n, usual = int((g['why'] > 0).sum()), g[g['why'] == 0]
        print(f"  cola {q:02x}: {n} largos y unos {len(usual) * 8} normales ({n * 100. / max(1, n + len(usual) * 8):.1f} % largos)"
              + (f" | los normales: empiezan {np.median(usual['held']) / 1000:.2f} ms despues de enviarse, tardan {np.median(usual['run']) / 1000:.2f} ms en la GPU y se ven "
                 f"{np.median(usual['unseen']) / 1000:.2f} ms despues" if len(usual) else ''), file=out)
        for k in range(1, 6):
            w = g[g['why'] == k]
            if len(w):
                what = {1: 'before', 2: 'held', 3: 'run', 4: 'unseen', 5: 'held'}[k]
                v = w[what][np.isfinite(w[what])] / 1000
                print(f"     {len(w):5d} {G_WHY[k]:42}" + (f"{np.median(v):6.1f} ms (8 de cada 10: {np.percentile(v, 10):.1f} a {np.percentile(v, 90):.1f})" if len(v) else ''), file=out)
        w = g[g['why'] == 2]
        if len(w) >= 10:                        # the same two places every time = a certain stage of the game's frame lets go
            c, e = np.histogram(w['label'], bins=np.arange(0, 1025, 8))
            top = np.argsort(c)[::-1][:4]
            print("     al soltarse, la GPU iba por estos pasos del cuadro siguiente: " + ', '.join(f"{e[i]:.0f}-{e[i] + 7:.0f} ({c[i] * 100. / len(w):.0f} %)" for i in top if c[i] * 20 >= len(w)), file=out)
    if len(G) and (G['ok'] == 2).any():
        print("  cuidado: el reloj de la GPU no va a 100 MHz, los tiempos de arriba no valen", file=out)
    if Q:
        ms = sum(x[2][1] for x in Q)
        total = sum(x[3] for x in Q)
        ours = {}
        for x in Q:
            ours[x[1]] = ours.get(x[1], 0) + x[2][0]
        print(f"  envios por segundo a cada cola de la GPU ({ms / 1000:.0f} s): " + ', '.join(f"{32 + i:02x}: {total[i] * 1000. / ms:.0f}" for i in np.flatnonzero(total)), file=out)
        for q, n in sorted(ours.items()):
            rest = sum(x[3][q - 32] - x[2][0] for x in Q if x[1] == q)
            print(f"  en la cola {q:02x}, la nuestra: {n} envios nuestros y {rest} de otros: " + ('el juego la usa tambien' if rest > n // 10 + 5 else 'nadie mas la usa'), file=out)


TAIL = 8000.                    # us the GPU still had to do when the last commands of a frame came: from here on it alone sets the pace (FG_SUM_TAIL_US)


def brakes(s, out=sys.stdout):
    """What held the game back in the seconds with less than 28.5 real frames, and what less (or more) work for the GPU would do to them.
    The end of a frame on the GPU, less that of the one before, hardly depends on when its commands came once the GPU has more than TAIL
    to do by then; with less than 2 ms it follows them. gpu-limited in the log of older versions is something else: it said 0 %."""
    F = s.F
    if len(F) < 200:
        return
    end = F['rel'] + F['done'] - F['pass']
    tail = end - F['rel'] - F['sub']
    g, d = np.full(len(F), np.nan), np.full(len(F), np.nan)
    ok = F['lock'][1:] & F['sure'][1:] & F['lock'][:-1] & F['sure'][:-1] & (np.diff(F['ix']) == 1) & (np.diff(F['part']) == 0)
    g[1:], d[1:] = np.where(ok, np.diff(end), np.nan), np.where(ok, np.diff(F['rel']), np.nan)
    use = np.isfinite(g) & np.isfinite(tail) & np.isfinite(d) & (g > 5000) & (g < 150000)
    sec = ((F['rel'] - F['rel'][0]) // 1e6).astype(int)
    size = sec.max() + 1
    n = np.bincount(sec[use], minlength=size)
    fps = np.where(n >= 15, 1e6 * n / np.maximum(1., np.bincount(sec[use], weights=d[use], minlength=size)), np.nan)
    known, low = int(np.isfinite(fps).sum()), use & (fps[sec] < 28.5)
    if known < 30:
        return
    print(f"\nlo que frena al juego en los segundos con menos de 28,5 cuadros reales ({int((fps < 28.5).sum())} de {known} s):", file=out)
    if low.sum() >= 60:
        over = np.maximum(g[low] - 2 * VBR, 0.)
        for name, w in (('la tarjeta grafica', tail[low] > TAIL), ('las dos casi a la vez', (tail[low] <= TAIL) & (tail[low] > 2000)),
                        ('nuestra espera de un pase', (tail[low] <= 2000) & (F['gate'][low] > 300)),
                        ('el procesador o la pantalla', (tail[low] <= 2000) & ~(F['gate'][low] > 300))):
            print(f"  {name:28}{100 * w.mean():4.0f} % de los cuadros, {100 * over[w].sum() / max(1., over.sum()):3.0f} % del tiempo de mas", file=out)
    # Two reckonings, and the truth lies between. At most: every frame with more than 4 ms to do takes that much more or less, though never
    # less than two vblanks if it took more. At least: more work only counts where the frame took too long already (the others have time
    # to spare), and less work only where the GPU clearly sets the pace, and no second gets better than two vblanks per frame by it: a
    # frame that made up for the long one before it has nothing to make up for then.
    print("  si la tarjeta tuviera en cada cuadro (calculado, no medido; lo cierto esta entre los dos valores):", file=out)
    cnt = lambda w: np.bincount(sec[use & w], minlength=size)
    was, there = np.bincount(sec[use], weights=g[use], minlength=size), n >= 15
    say = lambda t: (1e6 * n[there].sum() / t[there].sum(), int((1e6 * n[there] / t[there] < 28.5).sum()))
    for x in (1500., 750., -750., -1500., -3000.):
        most = say(np.bincount(sec[use], weights=np.where(tail > 4000, np.maximum(g + x, np.minimum(g, 2 * VBR)), g)[use], minlength=size))
        least = say(was + x * cnt((tail > TAIL) & (g > 2 * VBR + 500)) if x > 0 else np.maximum(was + x * cnt(tail > TAIL), np.minimum(was, n * 2 * VBR)))
        a, b = sorted((most, least), key=lambda v: v[1])
        print(f"    {abs(x) / 1000:.2f} ms {'mas ' if x > 0 else 'menos'} de trabajo: {min(a[0], b[0]):.2f} a {max(a[0], b[0]):.2f} reales/s, {a[1]} a {b[1]} s por debajo de 28,5 (ahora {say(was)[0]:.2f} y {say(was)[1]})", file=out)


def passes_csv(s, path):
    with open(path, 'w') as f:
        f.write('t_us,motivo,cola,paso_del_siguiente,antes_us,espera_us,gpu_us,sin_ver_us,reloj\n')
        for g in s.G:
            f.write(f"{g['t'] - (s.F['rel'][0] if len(s.F) else 0):.0f},{g['why']},{g['queue']:02x},{g['label']},{g['before']:.0f},{g['held']:.0f},{g['run']:.0f},{g['unseen']:.0f},{g['ok']}\n")
    return len(s.G)


def cut(s, a, b):
    t = s.F['rel'][0] if len(s.F) else 0.
    c = Session(s.id, s.build)
    c.sets, c.marks, c.lost, c.broken = s.sets, s.marks, s.lost, s.broken
    c.F = s.F[(s.F['rel'] >= t + a * 1e6) & (s.F['rel'] < t + b * 1e6)]
    c.S = s.S[(s.S['t'] >= t + a * 1e6) & (s.S['t'] < t + b * 1e6)]
    c.P = s.P
    c.G = s.G[(s.G['t'] >= t + a * 1e6) & (s.G['t'] < t + b * 1e6)]
    c.Q = [x for x in s.Q if t + a * 1e6 <= x[0] < t + b * 1e6]
    c.W, c.K = s.W, s.K
    c.T = s.T[(s.T['ix'] >= c.F['ix'][0] - 3) & (s.T['ix'] <= c.F['ix'][-1] + 3)] if len(c.F) else s.T[:0]
    return c


def main():
    import time
    p = argparse.ArgumentParser(description='Lee la traza de fg_measure=1')
    p.add_argument('archivo')
    p.add_argument('--sesion', type=int, help='numero de la lista; sin esto, la ultima; 0 = todas')
    p.add_argument('--desde', type=float, default=0.)
    p.add_argument('--hasta', type=float, default=1e9)
    p.add_argument('--cuadros', metavar='CSV')
    p.add_argument('--simulador', metavar='TXT')
    p.add_argument('--pasos', metavar='CSV')
    p.add_argument('--pases', metavar='CSV')
    p.add_argument('--vecinos', action='store_true')
    a = p.parse_args()
    with open(a.archivo, 'rb') as f:
        ses = read(f.read())
    if not ses:
        sys.exit('no hay ninguna partida en este archivo')
    for i, s in enumerate(ses, 1):
        print(f"{i}: {time.strftime('%d/%m %H:%M', time.localtime(s.id))}, {len(s.F)} cuadros, "
              f"{(s.F['rel'][-1] - s.F['rel'][0]) / 6e7 if len(s.F) else 0:.1f} min, codigo {s.build:08x}")
    for i in (range(1, len(ses) + 1) if a.sesion == 0 else [a.sesion or len(ses)]):
        s = cut(ses[i - 1], a.desde, a.hasta)
        print(f'\npartida {i}')
        turns, was = 0, None
        for t, v in s.sets:                     # the daemon takes fg_even and fg_follow out and in to compare: not a line each time
            same = was is not None and all(v[k] == was[k] for k in SETS)
            was = v
            if same and len(s.sets) > 8:
                turns += 1
                continue
            print(f"  desde {max(0., t - ses[i - 1].F['rel'][0]) / 1e6 if len(ses[i - 1].F) else 0:.0f} s: " + ' '.join(f'{k}={x}' for k, x in v.items()))
        if turns:
            print(f"  y {turns} veces solo cambio lo que estaba puesto de fg_even o fg_follow")
        table(s)
        compare(s)
        waits(s)
        brakes(s)
        if a.pases:
            print(f'{passes_csv(s, a.pases)} pases en {a.pases}')
        if a.pasos:
            print(f'{steps_csv(s, a.pasos)} pasos del juego en {a.pasos}')
        if a.vecinos:
            around(s)
        if a.cuadros:
            print(f'{frames_csv(s, a.cuadros)} cuadros en {a.cuadros}')
        if a.simulador:
            print(f'{simulator(s, a.simulador)} cuadros en {a.simulador}')


if __name__ == '__main__':
    main()
