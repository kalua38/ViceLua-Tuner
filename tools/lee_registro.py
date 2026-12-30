#!/usr/bin/env python3
"""The full recording of ViceLua Tuner (fg_record=1, "Registro completo", src/vt/fg_rec.h) on a computer: fetches it, checks it and writes one report in plain Spanish.

  python3 lee_registro.py baja    IP[:6160] FOLDER [--cual N]        fetches the newest one that is finished (or number N), piece by piece -> registro-DATE.bin, .html, .json
  python3 lee_registro.py lista   IP[:6160]                          what is on the console
  python3 lee_registro.py informe registro.bin [--contra other.bin]  the report: registro.html and registro.json next to it. With another recording: the same streets in both
Also takes a trace of fg_measure (traza-*.bin): then without threads, heat, places and marks.

Only addresses of the local network are taken, and nothing is sent anywhere. Only the standard library, numpy and lee_traza.py next to this file."""
import argparse, html, json, os, struct, sys, time, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lee_traza as lt

MAGIC, HEAD, ROOM = b'VGB1', 32, 8160
KIND = {1: 'text', 2: 'note', 3: 'set', 4: 'mark', 5: 'second', 6: 'frames', 7: 'image', 8: 'place', 9: 'queues', 10: 'map', 11: 'detail', 12: 'cpu', 13: 'name', 14: 'state', 15: 'clocks', 16: 'source', 17: 'change'}
PRUEBA = {'measured': 'comprobado, medido', 'held': 'comprobado, el juego lo tiene', 'saved': 'guardado', 'later': 'al abrir el juego', 'unused': 'ahora no cambia nada', 'no': 'no quedó puesto'}
AJUSTES = {'fg': 'Generación de cuadros', 'fg_mode': 'Modo', 'reflex': 'Retraso del mando', 'motion_blur': 'Desenfoque de movimiento', 'low_shadows': 'Sombras', 'low_reflections': 'Reflejos',
           'low_volumetric': 'Nubes y niebla', 'low_bvh': 'Trazado de rayos', 'lod_scale': 'Distancia de dibujado', 'dark_edges': 'Franjas oscuras', 'preset': 'Perfil de color',
           'saturation': 'Saturación', 'exposure': 'Exposición', 'color_temp': 'Temperatura de color', 'bloom': 'Resplandor', 'no_vignette': 'Viñeta redonda', 'res_pct': 'Resolución interna',
           'fps': 'Límite de cuadros reales', 'fg_enhanced_hud': 'Protección extra de la interfaz', 'fg_sharpness': 'Nitidez', 'fg_depth_fx': 'Efecto por profundidad',
           'fg_dof_focus': 'Distancia de enfoque', 'atw': 'Adelantar el giro de cámara', 'auto_fps': 'Distancia automática', 'fg_copy': 'Quitar rastros', 'fg_climb': 'Subir los pasos solo',
           'fg_image': 'Imagen nueva', 'fg_tune': 'Ritmo en zonas pesadas', 'fg_queue': 'Otra cola de la GPU', 'fg_measure': 'Medir el ritmo', 'shortcuts': 'Atajos del mando',
           'tv_msgs': 'Mensajes en la TV', 'fg_ui': 'Textos y mapa nítidos', 'fg_record_grab': 'Guardar los datos del cuadro con cada marca'}      # as vt_say.h calls them
GANA = ['', 'termina antes', 'termina después', 'menos de 1 ms', 'la tarjeta gráfica iba sobrada', 'no estaba quieto', 'la calle cambió', 'varía demasiado', 'otra cosa cambió al mismo tiempo']      # enum gn_r in vt_gain.h
NIVELES = {'low_shadows': ['original', 'bajas', 'muy bajas', 'mínimas', 'sin trazado de rayos']}
NIVEL = lambda k, v: (NIVELES.get(k, ['original', 'ligero'])[v:v + 1] or [str(v)])[0]
SOURCES = ['threads', 'names', 'cores', 'states', 'clocks', 'core clocks', 'power', 'heat']
SOURCES_ES = ['hilos', 'nombres', 'nucleos permitidos', 'esperas', 'relojes', 'relojes de los nucleos', 'consumo', 'temperatura']
FRAMES = [('execs', '<u2'), ('ix', '<u2'), ('exec_us', '<u4'), ('eop', '<u4')]
IMAGE = [('seq', '<u2'), ('rho', '<u2'), ('how', 'u1'), ('used', 'u1'), ('more', 'u1'), ('all', 'u1'), ('reticle', '<u4', 2), ('text', '<u4'), ('tell', '<u4', 4)]
PLACE = [('ms', '<u4'), ('at', '<f4', 3), ('to', '<i2', 3), ('deg', '<u2')]
DETAIL = [('ms', '<u4'), ('eop', '<u4'), ('buttons', '<u4'), ('ix', '<u2'), ('execs', '<u2'), ('done', '<u2'), ('seq', '<u2'), ('flips', '<u2'), ('held', 'u1'), ('look', 'u1')]
SECOND = [('ms', '<u4')] + [(k, '<u4') for k in 'ix pad_us execs dcb sf pads flips seq made skipped'.split()] + [('fps', '<u2'), ('height', '<u2')] + \
         [(k, 'u1') for k in 'world copies copies_state shaders masks trial queue pace focus how'.split()] + [('hour', 'u1', 3), ('sky_ok', 'u1'), ('sky', '<u4', 3), ('looks', '<u2'), ('reads', '<u2'),
          ('bytes', '<u4'), ('us', '<u4'), ('worst', '<u2'), ('gap', '<u2'), ('file', '<u4'), ('lost', '<u4')]
STATE = [('tid', '<u4'), ('stat', 'u1'), ('on', 'u1'), ('last', 'u1'), ('prio', 'u1'), ('waits', 'S6'), ('gave', '<u2'), ('lost', '<u2')]
USE = [('tid', '<u4'), ('all', '<u2'), ('sys', '<u2')]
STAT = {1: 'naciendo', 2: 'corriendo', 3: 'esperando', 4: 'parado', 6: 'esperando', 7: 'esperando un candado'}
WHY = ['la apagaste tú', 'se cerró el juego', 'tres horas', 'límite de espacio', 'quedaba poco disco', 'no se pudo escribir', 'no hubo juego']
PACE, OURS, IDLE = 3, 4, 2
SLOW, FULL = lt.SLOW / 1000., .85               # ms per real frame from which a second counts as slow; share of a core from which a thread counts as full


# ---- the file ----
def bloques(b):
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


class Registro:
    def __init__(self, datos):
        self.nombre, self.R, self.trozos, self.saltos, self.malos = '', {k: [] for k in KIND.values()}, [], 0, []
        self.begin, self.bytes, self.lost, self.old = 0, len(datos), 0, False
        if datos[:4] == struct.pack('<I', lt.MAGIC):    # a trace of fg_measure alone
            self.old = True
            self.S = lt.read(datos)
            self.begin = self.S[-1].id if self.S else 0
            self.S = self.S[-1:]
            return
        B, self.malos = bloques(datos)
        if not B:
            sys.exit('no hay nada que se pueda leer en este archivo')
        self.begin, last, piece = B[0][1], 0, None
        for seq, ses, at, kind, p, lost in B:
            if ses != self.begin:                       # what an older file left behind its end
                continue
            self.saltos += seq != last + 1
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
                    self.trozos.append(piece)
                piece['off'] = off + len(p) - 56
        was = lt.pieces
        lt.pieces = lambda d: d
        try:
            self.S = lt.read([(t['v'], t['key'][0], 0, t['build'], bytes(t['b'])) for t in self.trozos])
        finally:
            lt.pieces = was
        self.S = [s for s in self.S if len(s.F)]

    def tabla(self, k, dt, junto=False):
        """records of one kind as one array; junto: each holds many entries"""
        if junto:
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

    def notas(self):
        return [(ms, p.decode('utf8', 'replace')) for ms, p in self.R['note']]


# ---- second by second ----
def segundos(r):
    """Everything on one axis: seconds since the recording began. Returns a dict of arrays, one entry per second, and the frames and flips with their times."""
    sec = r.tabla('second', SECOND)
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
        if r.S and r.trozos:
            m = r.S[0].marks[0]
            off = (r.trozos[0]['begin'] + m[5]) * 1000. - r.S[0].F['rel'][0]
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
        q['repeats'], q['parones'] = sum_(k, rep), sum_(k, lt.frozen(s).astype(float))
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
    for k in ('frames', 'ms', 'lag', 'after', 'sub', 'wait', 'pass', 'repeats', 'parones', 'uneven', 'run'):
        q.setdefault(k, np.full(n, np.nan))
    q['play'] = q['frames'] >= 10
    q['slow'] = q['play'] & (q['ms'] >= SLOW)
    q['fast'] = q['play'] & (q['ms'] < 33.8)
    q['sec'] = sec
    return q


# ---- the threads ----
def hilos(r, q):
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


def nombre(T, tid):
    w = T['who'].get(tid, {})
    return w.get('name') or f'hilo {tid}'


def freno(q, T):
    """What held each slow second back: a word, and for the processor which thread"""
    out = {}
    for s in np.flatnonzero(q['slow']):
        a, f, b = q['after'][s], T['full'][s], T['busy'][s]
        load = np.nanmean(b[:13]) if np.isfinite(b[:13]).any() else np.nan
        if np.isfinite(a) and a > 4.:
            out[s] = ('tarjeta grafica', None)
        elif f and f[1] >= FULL:
            out[s] = ('un hilo lleno', f[0])
        elif np.isfinite(load) and load > .92:
            out[s] = ('todo el procesador lleno', None)
        elif f:
            out[s] = ('el juego espera, ningun hilo lleno', f[0])
        elif np.isfinite(a):
            out[s] = ('procesador, sin saber que hilo', None)
        else:
            out[s] = ('no se sabe', None)
    return out


# ---- the places ----
def lugares(r, q, lado=50.):
    p = r.tabla('place', PLACE, True)
    if not len(p):
        return None
    s = np.clip((p['ms'] / 1000.).astype(int), 0, q['n'] - 1)
    at = np.full((q['n'], 3), np.nan); to = np.zeros((q['n'], 3))
    at[s] = p['at']; to[s] = p['to'] / 32000.
    ok = np.isfinite(at[:, 0]) & q['play'] & np.isfinite(q['ms'])
    cell = np.full((q['n'], 3), -9999)
    cell[ok, :2] = np.floor(at[ok, :2] / lado)
    cell[ok, 2] = np.round(np.arctan2(to[ok, 1], to[ok, 0]) / (np.pi / 2)).astype(int) % 4        # which way he looks: four quarters
    step = np.linalg.norm(np.diff(at, axis=0), axis=1)
    speed = np.concatenate([[np.nan], step])
    return dict(at=at, ok=ok, cell=cell, speed=np.where(speed < 150, speed, np.nan), lado=lado)


def contra(qa, la, qb, lb):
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
        return dict(celdas=len(both))
    d = np.array([b[k] - a[k] for k in both])
    m, e = np.nanmean(d, axis=0), np.nanstd(d, axis=0, ddof=1) / np.sqrt(len(d))
    return dict(celdas=len(both), ms=[float(m[0]), float(e[0])], repetidas_s=[float(m[1]), float(e[1])], retraso_ms=[float(m[2]), float(e[2])], a_ms=float(np.mean([a[k][0] for k in both])), b_ms=float(np.mean([b[k][0] for k in both])))


# ---- all of it as numbers ----
def num(x, n=2):
    x = float(x)
    return round(x, n) if np.isfinite(x) else None


def media(a, w, n=2):
    v = a[w & np.isfinite(a)] if len(a) else a
    return num(v.mean(), n) if len(v) else None


def cuentas(r, otro=None):
    q = segundos(r)
    T = hilos(r, q)
    L = lugares(r, q)
    fr = freno(q, T)
    play, slow, fast = q['play'], q['slow'], q['fast']
    o = dict(archivo=r.nombre, empezo=r.begin, segundos=q['n'], jugando_s=int(play.sum()), lentos_s=int(slow.sum()), bytes=r.bytes, huecos=r.saltos, dañados=len(r.malos), bloques_perdidos=r.lost)
    b = r.json('text')
    o['consola'] = next((v for _, v in b if v.get('what') == 'begin'), {})
    fin = next((v for _, v in b if v.get('what') == 'end'), None)
    o['final'] = WHY[fin['why']] if fin and fin['why'] < len(WHY) else 'el archivo termina de golpe (corte de luz, o ViceLua Tuner se cerró)' if not r.old else 'traza sola'
    o['total'] = {k: media(q[a], play) for k, a in (('ms_por_cuadro', 'ms'), ('reales_s', 'frames'), ('retraso_ms', 'lag'), ('mando_a_ordenes_ms', 'sub'), ('gpu_tras_ordenes_ms', 'after'), ('pase_ms', 'pass'), ('pase_gpu_ms', 'run'))}
    per = max(1, play.sum()) / 60.
    o['total'].update(repetidas_min=num(np.nansum(q['repeats'][play]) / per, 1), parones=int(np.nansum(q['parones'][play])), pasos_desviados_min=num(np.nansum(q['uneven'][play]) / per, 1))
    o['minutos'] = []
    for m in range((q['n'] + 59) // 60):
        w = np.zeros(q['n'], bool); w[m * 60:(m + 1) * 60] = True
        w &= play
        if w.sum() < 5:
            continue
        f = w.sum() / 60.
        o['minutos'].append(dict(minuto=m, jugando_s=int(w.sum()), reales_s=media(q['frames'], w, 1), ms=media(q['ms'], w), repetidas_min=num(np.nansum(q['repeats'][w]) / f, 1), parones=int(np.nansum(q['parones'][w])),
                                 retraso_ms=media(q['lag'], w, 1), desviados_min=num(np.nansum(q['uneven'][w]) / f, 1), lentos_s=int((slow & w).sum())))
    # what held it back
    c = {}
    for s, (w, tid) in fr.items():
        c.setdefault((w, nombre(T, tid) if tid else None, tid is not None and T['who'].get(tid, {}).get('what') in (PACE, OURS)), []).append(s)
    o['freno'] = [dict(que=k[0], hilo=k[1], nuestro=k[2], segundos=len(v), parte=num(len(v) / max(1, len(fr)))) for k, v in sorted(c.items(), key=lambda x: -len(x[1]))]
    # and what is not in this recording: on the first evening the threads and the heat are read only behind the last trial
    con = [s for s in range(q['n']) if T['full'][s]]
    o['cobertura'] = dict(hilos_desde_s=con[0] if con else None, lentos_con_hilos=sum(1 for s in np.flatnonzero(slow) if T['full'][s]), relojes_desde_s=min((ms // 1000 for ms, p in r.R['clocks'] if len(p) == 136), default=None), sola=r.old)
    rows = []
    has = np.isfinite(np.array([x[1] if x else np.nan for x in T['full']]))
    for tid, a in T['share'].items():
        w = T['who'].get(tid, {})
        if w.get('what') == IDLE:
            continue
        seen = np.where(np.isfinite(a), a, 0.)
        st = [x for x in T['states'].get(tid, []) if int(x[0]) < q['n']]
        z = lambda sel: [x for x in st if sel[int(x[0])]]
        def dice(sel):
            v = z(sel)
            if not v:
                return None
            d = {}
            for x in v:
                k = 'corriendo o listo' if x[1] == 2 else (STAT.get(x[1], '?') + (f' ({x[3]})' if x[3] else ''))
                d[k] = d.get(k, 0) + 1
            return {k: num(n / len(v)) for k, n in sorted(d.items(), key=lambda y: -y[1])[:3]}
        cores = {}
        for x in st:
            cores[x[2]] = cores.get(x[2], 0) + 1
        rows.append(dict(hilo=nombre(T, tid), tid=tid, de={PACE: 'nuestro, en el juego', OURS: 'nuestro, aparte'}.get(w.get('what'), 'del juego' if w.get('pid') == o['consola'].get('pid') else 'de la consola' if w else 'no se sabe'),
                         lento=num(seen[slow & has].mean(), 3) if (slow & has).any() else None, rapido=num(seen[fast & has].mean(), 3) if (fast & has).any() else None, maximo=num(np.nanmax(a), 3),
                         puede=w.get('cores'), nucleos={str(k): v for k, v in sorted(cores.items(), key=lambda y: -y[1])[:4]}, espera_lento=dice(slow), espera_rapido=dice(fast)))
    rows.sort(key=lambda x: -(x['lento'] if x['lento'] is not None else x['maximo'] or 0))
    o['hilos'] = rows[:24] + [x for x in rows[24:] if x['de'].startswith('nuestro')]
    o['nucleos'] = [dict(nucleo=k, lento=media(T['busy'][:, k], slow), rapido=media(T['busy'][:, k], fast)) for k in range(16) if np.isfinite(T['busy'][:, k]).any()]
    pace = next((x for x in rows if x['hilo'] == 'fg_pace'), None)
    top = next((x for x in rows if x['de'] == 'del juego'), None)
    if pace and top and pace['nucleos'] and top['nucleos']:
        a, b_ = int(next(iter(pace['nucleos']))), int(next(iter(top['nucleos'])))
        o['fg_pace'] = dict(gasto_lento=pace['lento'], nucleo=a, hilo_mas_lleno=top['hilo'], su_nucleo=b_, mismo=a == b_)
    # clocks and heat
    ck = [(ms / 1000., struct.unpack_from('<32H16H2H8II', p, 0)) for ms, p in r.R['clocks'] if len(p) == 136]
    o['relojes'] = [dict(s=num(t, 0), gpu_mhz=v[20] if v[58] & 1 else None, cpu_mhz=max(v[32:48]) if v[58] & 2 else None, vatios=num(sum(v[50:58]) / 1000., 1) if v[58] & 4 else None, cpu_c=v[48] or None, soc_c=v[49] or None) for t, v in ck]
    if ck:
        ts = np.clip([int(t) for t, _ in ck], 0, q['n'] - 1)
        near = np.array([slow[max(0, t - 5):t + 5].sum() >= 5 for t in ts]); calm = np.array([fast[max(0, t - 5):t + 5].sum() >= 8 for t in ts])
        pick = lambda k, w: num(np.mean([x[k] for x, y in zip(o['relojes'], w) if y and x[k]]), 1) if any(y and x[k] for x, y in zip(o['relojes'], w)) else None
        o['relojes_lento_rapido'] = {k: [pick(k, near), pick(k, calm)] for k in ('gpu_mhz', 'cpu_mhz', 'vatios', 'cpu_c', 'soc_c')}
    # what the game sends
    Q = {}
    for ms, p in r.R['queues']:
        s, dt = min(q['n'] - 1, ms // 1000), struct.unpack_from('<I', p, 0)[0]
        for k in range(4, len(p) - 3, 4):
            Q.setdefault(p[k], np.zeros(q['n']))[s] += struct.unpack_from('<H', p, k + 2)[0] * 1000. / max(1, dt)
    got = np.zeros(q['n'], bool)
    got[[min(q['n'] - 1, ms // 1000) for ms, _ in r.R['queues']]] = True
    fpf = np.maximum(q['frames'], 1)
    o['colas'] = [dict(cola=f'{k:02x}', por_cuadro_lento=media(v / fpf, slow & got), por_cuadro_rapido=media(v / fpf, fast & got)) for k, v in sorted(Q.items())]
    # our image
    I = r.tabla('image', IMAGE, True)
    if len(I):
        how = I['how'] >> 2 & 3
        full = I['all'] > 0
        tell = I['tell'][:, 0]
        o['imagen'] = dict(imagenes=len(I), normal=num((how == 1).mean(), 4), destello=int((how == 2).sum()), corte=int((how == 3).sum()), sin_seña=num((how == 0).mean(), 4), mascara_usada=num((I['used'] & 2 > 0).mean(), 4),
                           pistas=num((I['used'] & 16 > 0).mean(), 4), copias_no_van_juntas=int(((I['rho'] & 0x7fff) >= 16384).sum()), con_mira=num((I['reticle'][:, 0] != 0x70007000).mean(), 4), con_subtitulos=num((I['more'] & 1 > 0).mean(), 4),
                           puntos_de_interfaz=num((tell[full] & 0xfff).mean() / 2048, 4) if full.any() else None)
    if 'G' in q:
        g = q['G']
        o['pases'] = {lt.G_WHY[k]: int((g['why'] == k).sum()) for k in range(len(lt.G_WHY)) if (g['why'] == k).any()}
    # where
    if L:
        o['camino_km'] = num(np.nansum(L['speed']) / 1000, 1)
        big = {}
        for s in np.flatnonzero(L['ok']):
            big.setdefault(tuple(int(v) for v in np.floor(L['at'][s, :2] / 200)), []).append(q['ms'][s])
        o['lugares'] = [dict(x=k[0] * 200 + 100, y=k[1] * 200 + 100, segundos=len(v), ms=num(np.mean(v))) for k, v in sorted(big.items(), key=lambda z: -np.mean(z[1])) if len(v) >= 5][:12]
    # his marks
    o['marcas'] = []
    det = r.tabla('detail', DETAIL, True)
    for ms, v in r.json('mark'):
        s = min(q['n'] - 1, ms // 1000)
        w = np.zeros(q['n'], bool); w[max(0, s - 10):s + 1] = True
        w &= play
        d = det[(det['ms'] <= ms) & (det['ms'] + 10500 > ms)]
        top = max(((T['share'][t][w][np.isfinite(T['share'][t][w])].mean(), nombre(T, t)) for t in T['share'] if np.isfinite(T['share'][t][w]).any() and T['who'].get(t, {}).get('what', 1) == 1), default=None)
        note = [x for t, x in r.notas() if ms - 10000 <= t <= ms + 1000 and 'momento' not in x]
        o['marcas'].append(dict(n=v.get('n'), s=s, desde='mando' if v.get('pad') else 'pagina', ms=media(q['ms'], w), repetidas=int(np.nansum(q['repeats'][w])), parones=int(np.nansum(q['parones'][w])), desviados=int(np.nansum(q['uneven'][w])),
                                retraso_ms=media(q['lag'], w, 1), freno=next((fr[z] for z in range(s, max(-1, s - 11), -1) if z in fr), (None,))[0], hilo=[top[1], num(top[0])] if top else None,
                                lugar=[num(x, 0) for x in L['at'][s]] if L and np.isfinite(L['at'][s, 0]) else None, en_prueba=v.get('trial') not in (None, 0) or any('prueba' in x or 'empieza' in x for x in note), miradas=len(d), avisos=note[:6]))
    # what changed, and what was said
    was, o['cambios'] = None, []
    for ms, v in r.json('set'):
        if was is not None:
            ch = {k: [was.get(k), v[k]] for k in v if v[k] != was.get(k)}
            if ch:
                o['cambios'].append(dict(s=ms // 1000, cambio=ch))
        else:
            o['ajustes'] = v
        was = v
    o['avisos_tv'] = [dict(s=t // 1000, texto=x[4:].replace('\n', ' ')) for t, x in r.notas() if x.startswith('TV:')]
    o['comprobados'] = [dict(s=ms // 1000, ajuste=v.get('key'), valor=v.get('value'), prueba=v.get('proof'), suyo=bool(v.get('his')), mando=bool(v.get('pad')), volvio=bool(v.get('back')), tardo_ms=v.get('ms'), dice=v.get('why')) for ms, v in r.json('change')]
    o['medidas'] = [dict(s=ms // 1000, ajuste=v['key'], de=v['from'], a=v['to'], solo=not v['sets'] & (v['sets'] - 1), como=v['how'], ms=num(v['diff_us'] / 1000, 1), al_menos=bool(v.get('least')), error_ms=num(v['err_us'] / 1000, 1), antes=v['before'], despues=v['after'])
                    for ms, v in r.json('text') if v.get('what') == 'gain']
    # the short line in front of the GPU (src/vt/fg_keep.h): its state once a second in the slow places, and every pair of turns with it and without it
    k = [(ms, v) for ms, v in r.json('text') if v.get('what') in ('keep', 'keep_pair')]
    pares = [v for _, v in k if v['what'] == 'keep_pair']
    filas = [v for _, v in k if v['what'] == 'keep']
    con = [v['early_us'] for v in filas if v['byte'] and not v['off']]
    sin = [v['early_us'] for v in filas if not v['byte'] and not v['with'] and not v['off']]
    o['fila_corta'] = dict(estado={0: 'midiendo', 1: 'se queda', 2: 'fuera'}.get(k[-1][1]['state'], '?') if k else 'no se vio', pares=len(pares), pares_en_total=pares[-1]['n'] if pares else 0,
                           ms_por_cuadro=num(pares[-1]['sum_t'] / pares[-1]['n'] / 1000, 2) if pares else None, retraso_ms=num(pares[-1]['sum_lag'] / pares[-1]['n'] / 1000, 1) if pares else None,
                           error_ms_por_cuadro=num(np.std([v['t_us'] for v in pares], ddof=1) / len(pares) ** .5 / 1000, 2) if len(pares) > 1 else None,
                           error_retraso_ms=num(np.std([v['lag_us'] for v in pares], ddof=1) / len(pares) ** .5 / 1000, 1) if len(pares) > 1 else None,
                           segundos_vistos=len(filas), segundos_puesta=len(con), adelanto_con_ms=num(np.mean(con) / 1000, 1) if con else None, adelanto_sin_ms=num(np.mean(sin) / 1000, 1) if sin else None, apagada_por_repetidas=max([v['outs'] for v in filas], default=0),
                           cada_par=[dict(s=ms // 1000, ms_por_cuadro=num(v['t_us'] / 1000, 2), retraso_ms=num(v['lag_us'] / 1000, 1)) for ms, v in k if v['what'] == 'keep_pair'])
    # what a notice on the TV costs: the looks at the game wait for it
    tv = [dict(s=ms // 1000, n=v.get('n', 0), us=v.get('us', 0), todo_us=v.get('all_us'), rechazado=v.get('rc', 0) != 0) for ms, v in r.json('text') if v.get('what') == 'tv']
    antes = next((v for _, v in r.json('text') if v.get('what') == 'tv_before'), None)
    uno = [x['us'] for x in tv if x['n'] == 1]
    todo = [x['todo_us'] for x in tv if x['todo_us'] is not None]
    o['costo_avisos'] = dict(avisos=sum(x['n'] for x in tv), us_medio=num(np.median(uno), 0) if uno else None, us_mayor=max(uno) if uno else None, con_registro_us_medio=num(np.median(todo), 0) if todo else None,
                             con_registro_us_mayor=max(todo) if todo else None, rechazados=sum(x['rechazado'] for x in tv), antes=dict(avisos=antes['n'], us=antes['us'], us_mayor=antes['worst_us']) if antes else None, cada_uno=tv[:200])
    o['fuentes'] = []
    for ms, p in r.R['source']:
        if len(p) >= 8:
            k, c, us, err = struct.unpack_from('<BcHi', p, 0)
            o['fuentes'].append(dict(s=ms // 1000, que=SOURCES_ES[k] if k < 8 else '?', como={'y': 'funciona', 'e': 'dio errores', 's': 'era lenta', 'h': 'no volvia'}.get(c.decode('latin1'), '?'), us=us, error=err))
    s = q['sec']
    if len(s):
        o['precio'] = dict(lecturas_s=num(s['reads'].mean(), 0), bytes_s=num(s['bytes'].mean(), 0), us_s=num(s['us'].mean(), 0), peor_us=int(s['worst'].max()), hueco_mayor_ms=int(s['gap'].max()), archivo_bytes_s=num(r.bytes / max(1, q['n']), 0),
                           nuestro_programa=media(T['ours'], np.ones(q['n'], bool), 4), lista_de_hilos_us=int(max(T['call'])) if T['call'] else None)
    if otro is not None:
        qb = segundos(otro)
        o['comparacion'] = dict(con=otro.nombre, **(contra(q, L, qb, lugares(otro, qb)) or dict(celdas=0)), total_otro={'ms_por_cuadro': media(qb['ms'], qb['play']), 'retraso_ms': media(qb['lag'], qb['play']), 'repetidas_min': num(np.nansum(qb['repeats'][qb['play']]) * 60 / max(1, qb['play'].sum()), 1)})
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
const X=A+i/(Math.max(1,v.y.length-1))*(B-A),m=i*v.p;l.setAttribute('x1',X);l.setAttribute('x2',X);l.setAttribute('visibility','visible');t.textContent=Math.floor(m/60)+':'+String(Math.floor(m%60)).padStart(2,'0')+'  '+(v.y[i]==null?'sin datos':v.y[i]+' '+v.u);};
s.onpointermove=go;s.onpointerleave=()=>{l.setAttribute('visibility','hidden');t.textContent='';};});"""
E = html.escape


def es(x, u='', n=None):
    if x is None:
        return 'sin datos'
    if isinstance(x, float):
        x = f'{x:.{n if n is not None else 1 if abs(x) >= 10 else 2}f}'.replace('.', ',')
    return f'{x}{" " + u if u else ""}'


def pct(x):
    return 'sin datos' if x is None else f'{100 * x:.1f}'.replace('.', ',') + ' %' if x < .1 else f'{100 * x:.0f} %'


def reloj(s):
    return f'{int(s) // 60}:{int(s) % 60:02d}'


def tabla(cab, filas, izq=1):
    c = lambda i: ' class="l"' if i < izq else ''
    return '<div class="tw"><table><thead><tr>' + ''.join(f'<th{c(i)}>{E(h)}</th>' for i, h in enumerate(cab)) + '</tr></thead><tbody>' + \
        ''.join('<tr>' + ''.join(f'<td{c(i)}>{E(str(v))}</td>' for i, v in enumerate(f)) + '</tr>' for f in filas) + '</tbody></table></div>'


def linea(titulo, y, u, marcas, paso, cero=False):
    """one measure against the time: a line, a grid of three, his marks"""
    y = [None if v is None or not np.isfinite(v) else float(v) for v in y]
    v = [z for z in y if z is not None]
    if len(v) < 2:
        return ''
    lo, hi = min(v), float(np.percentile(v, 99.5))
    lo = 0. if cero or lo > 0 and lo < .3 * hi else lo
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
    g = ''.join(f'<line class="g" x1="48" x2="884" y1="{Y(z):.1f}" y2="{Y(z):.1f}"/><text x="42" y="{Y(z) + 4:.1f}" text-anchor="end">{E(es(float(z), n=dig))}</text>' for z in (lo + pad if lo else 0., (lo + hi) / 2, hi - pad))
    total = (len(y) - 1) * paso
    every = next(k for k in (60, 300, 600, 1200, 1800, 3600, 7200) if total / k <= 10)
    g += ''.join(f'<text x="{48 + s / max(1, total) * 836:.0f}" y="166" text-anchor="middle">{s // 60} min</text>' for s in range(0, int(total) + 1, every))
    g += ''.join(f'<line class="m" x1="{48 + s / max(1, total) * 836:.1f}" x2="{48 + s / max(1, total) * 836:.1f}" y1="30" y2="148"/><text x="{48 + s / max(1, total) * 836 + 4:.1f}" y="42">{n}</text>' for n, s in marcas if s <= total)
    data = E(json.dumps(dict(y=[None if z is None else round(z, 2) for z in y], u=u, p=paso)))
    return f'<svg viewBox="0 0 900 174" role="img" aria-label="{E(titulo)}" data-v="{data}"><text x="48" y="18" style="fill:var(--tx);font-weight:600">{E(titulo + (", " + u if u else ""))}</text><text class="tt" x="884" y="18" text-anchor="end"></text>{g}<path class="d" d="{" ".join(d)}"/><line class="x" y1="26" y2="148" visibility="hidden"/></svg>'


def agrupa(a, paso, f=np.nanmean):
    out = []
    for i in range(0, len(a), paso):
        v = a[i:i + paso]
        v = v[np.isfinite(v)]
        out.append(float(f(v)) if len(v) else None)
    return out


def nucleos(m):
    return 'sin datos' if m is None else 'todos' if m & 0x1fff == 0x1fff else ', '.join(str(k) for k in range(16) if m >> k & 1) or 'ninguno'


def falta(o):
    """what the recording has no reading of, said before anybody takes a missing number for a good one"""
    c, p = o['cobertura'], []
    if c['sola']:
        return ['Es una medición sola: no trae hilos, calor, lugares ni marcas.']
    if c['hilos_desde_s'] is None:
        p.append('No hay lectura de los hilos, así que no se puede saber cuál frena.')
    elif c['hilos_desde_s'] > 30 or c['lentos_con_hilos'] < .9 * o['lentos_s']:
        p.append(f"Los hilos se leyeron desde el minuto {reloj(c['hilos_desde_s'])}" + (f": en {c['lentos_con_hilos']} de los {o['lentos_s']} segundos lentos." if o['lentos_s'] else '.'))
    if c['relojes_desde_s'] is None:
        p.append('No hay lectura del calor ni de los relojes, así que no se sabe si la consola se frenó sola.')
    elif c['relojes_desde_s'] > 30:
        p.append(f"El calor y los relojes, desde el minuto {reloj(c['relojes_desde_s'])}.")
    last = {x['que']: x['como'] for x in o['fuentes']}
    mal = [f"{k.replace('nucleos', 'núcleos')} ({v.replace('volvia', 'volvía')})" for k, v in last.items() if v != 'funciona']
    if mal:
        p.append('La consola no dejó leer: ' + ', '.join(mal) + '.')
    if o['huecos'] or o['dañados'] or o['bloques_perdidos']:
        p.append('Al archivo le faltan partes.')
    return p


def veredicto(o):
    t = o['total']
    if not o['jugando_s']:
        return ['En esta grabación no hay ningún segundo de juego que se pueda medir: no dice nada de la fluidez.'] + falta(o)
    m = round(o['jugando_s'] / 60)
    p = [(f"{o['jugando_s']} segundos" if m < 2 else f'{m} minutos') + f" de juego: {es(t['reales_s'])} cuadros reales por segundo, {es(t['ms_por_cuadro'])} ms cada uno, {es(t['repetidas_min'])} imágenes repetidas por minuto, {es(t['retraso_ms'])} ms del mando a la salida de video."]
    n = o['lentos_s']
    if not n:
        p.append('No hubo ningún segundo lento.')
    elif o['freno']:
        def que(f):
            de = f"nuestro hilo {f['hilo']}" if f.get('nuestro') else f"el hilo {f['hilo']} del juego"
            return {'tarjeta grafica': 'la tarjeta gráfica', 'un hilo lleno': f'{de}, que ocupó un núcleo entero', 'todo el procesador lleno': 'el procesador entero', 'el juego espera, ningun hilo lleno': f"una espera, sin ningún hilo lleno (el más ocupado, {f['hilo']})",
                    'procesador, sin saber que hilo': 'el procesador, sin saber qué hilo', 'no se sabe': 'algo que no se pudo medir'}[f['que']]
        no = ('procesador, sin saber que hilo', 'no se sabe')
        v = sorted(o['freno'], key=lambda f: (f['que'] in no, -f['segundos']))       # what is known first; how much is not known stands behind it, with its seconds
        si, sin = [f for f in v if f['que'] not in no], [f for f in v if f['que'] in no]
        mas = sum(f['segundos'] for f in si[3:])
        p.append(f"{n} segundos lentos (más de {es(SLOW)} ms por cuadro): " + '; '.join(f"{f['segundos']} por {que(f)}" for f in si[:3] + sin) + (f'; {mas} por otras causas' if mas else '') + '.')
    p += falta(o)
    z = o.get('fg_pace')
    if z:
        p.append(f"Nuestro hilo fg_pace corre casi siempre en el núcleo {z['nucleo']}, " + (f"el mismo que {z['hilo_mas_lleno']}: puede quitarle sitio." if z['mismo'] else f"y {z['hilo_mas_lleno']} en el {z['su_nucleo']}: no se estorban."))
    return p


def pagina(o, q, T, L):
    m = [(x['n'], x['s']) for x in o['marcas']]
    paso = max(1, q['n'] // 420)
    H = ['<!DOCTYPE html><html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Registro de ViceLua Tuner</title><style>' + CSS + '</style></head><body><main>',
         f"<h1>Registro del {time.strftime('%d-%m-%Y, %H:%M', time.localtime(o['empezo']))}</h1><p class=\"mu\">{E(o['archivo'])}, {reloj(o['segundos'])} min, {es(o['bytes'] / 1e6, 'MB', 1)}. Final: {E(o['final'])}." +
         (f" Faltan trozos: {o['huecos']} huecos, {o['dañados']} partes dañadas." if o['huecos'] or o['dañados'] else ' Está completo.') + '</p>']
    H += [f'<p>{E(x)}</p>' for x in veredicto(o)]
    H.append('<h2>A lo largo de la partida</h2>' + ('<p class="mu">Las líneas verticales con número son tus marcas.</p>' if m else ''))
    H.append(linea('Tiempo por cuadro real', agrupa(np.where(q['play'], q['ms'], np.nan), paso), 'ms', m, paso))
    H.append(linea('Del mando a la salida de video', agrupa(np.where(q['play'], q['lag'], np.nan), paso), 'ms', m, paso))
    H.append(linea('Imágenes repetidas por segundo', agrupa(np.where(q['play'], q['repeats'], np.nan), paso), '', m, paso, True))
    if o['relojes']:
        def serie(k):
            a = np.full(q['n'], np.nan)
            for x in o['relojes']:
                if x[k] is not None:
                    a[int(x['s']):min(q['n'], int(x['s']) + 11)] = x[k]
            return agrupa(a, paso)
        H.append(linea('Temperatura del procesador', serie('cpu_c'), '°C', m, paso) + linea('Reloj de la tarjeta gráfica', serie('gpu_mhz'), 'MHz', m, paso) + linea('Consumo del chip', serie('vatios'), 'W', m, paso))
    H.append('<details><summary>Minuto a minuto</summary>' + tabla(['Minuto', 'Reales/s', 'ms por cuadro', 'Repetidas', 'Parones', 'Retraso, ms', 'Pasos desviados', 'Segundos lentos'],
             [[x['minuto'], es(x['reales_s']), es(x['ms']), es(x['repetidas_min']), x['parones'], es(x['retraso_ms']), es(x['desviados_min']), x['lentos_s']] for x in o['minutos']]) + '<p class="mu">Repetidas y pasos desviados, por minuto. Un paso desviado es un cuadro real que se vio más de 9 ms antes o después de lo parejo. Un parón dura 100 ms o más.</p></details>')
    if o['marcas']:
        H.append('<h2>Tus marcas</h2>')
        for x in o['marcas']:
            H.append(f"<h3>Marca {x['n']}, minuto {reloj(x['s'])}</h3><p>En los 10 segundos anteriores: {es(x['ms'])} ms por cuadro, {x['repetidas']} repetidas, {x['parones']} parones, {x['desviados']} pasos desviados, {es(x['retraso_ms'])} ms de retraso." +
                     (f" Freno: {E(x['freno'])}." if x['freno'] else ' Sin segundos lentos.') + (f" Hilo más ocupado: {E(x['hilo'][0])}, {pct(x['hilo'][1])}." if x['hilo'] else '') + (f" Lugar: {x['lugar'][0]:.0f}, {x['lugar'][1]:.0f}." if x['lugar'] else '') + (' Había algo en prueba.' if x['en_prueba'] else '') + '</p>')
            if x['avisos']:
                H.append('<details><summary>Lo que hizo ViceLua Tuner entonces</summary><ul>' + ''.join(f'<li>{E(a[:300])}</li>' for a in x['avisos']) + '</ul></details>')
    if o['medidas']:
        H.append('<h2>Lo que dio cada ajuste de gráficos</h2><p class="mu">Medido con la cámara quieta, justo antes y justo después del cambio. Son los milisegundos que la tarjeta gráfica termina detrás de las últimas órdenes de cada cuadro.</p>' +
                 tabla(['Ajuste', 'Segundo', 'Antes', 'Después', 'Cambio', 'Resultado'], [[f"{AJUSTES.get(x['ajuste'], x['ajuste'])}, {NIVEL(x['ajuste'], x['de'])} a {NIVEL(x['ajuste'], x['a'])}" + ('' if x['solo'] else ' y otros'), x['s'],
                       *([es(x['antes'][1] / 1000), es(x['despues'][1] / 1000), f"{es(x['ms'])} ± {es(x['error_ms'])}"] if x['despues'][0] else ['', '', '']), (GANA[x['como']] if x['como'] < len(GANA) else '?') + (' (eso o más)' if x['al_menos'] else '')] for x in o['medidas']]))
    H.append('<h2>Qué frenó los segundos lentos</h2>')
    H.append(tabla(['Freno', 'Hilo', 'Segundos', 'Parte'], [[x['que'].replace('grafica', 'gráfica').replace('ningun ', 'ningún ').replace('que hilo', 'qué hilo'), x['hilo'] or '', x['segundos'], pct(x['parte'])] for x in o['freno']], 2) if o['freno'] else '<p>No hubo segundos lentos.</p>')
    if o['hilos']:
        H.append('<h3>Los hilos: segundos lentos contra segundos rápidos</h3><p class="mu">100 % es un núcleo entero. Un hilo del juego cerca del 100 % solo en los lentos es el freno.</p>')
        w = lambda d: ', '.join(f'{k} {pct(v)}' for k, v in d.items()) if d else ''
        H.append(tabla(['Hilo', 'De quién', 'Lentos', 'Rápidos', 'Máximo', 'Corre en', 'Puede correr en', 'Qué hace en los lentos'], [[x['hilo'], x['de'], pct(x['lento']), pct(x['rapido']), pct(x['maximo']), ', '.join(x['nucleos']) or 'sin datos', nucleos(x['puede']), w(x['espera_lento'])] for x in o['hilos'][:20]], 2))
    if o['nucleos']:
        H.append('<details><summary>Ocupación de cada núcleo</summary>' + tabla(['Núcleo', 'Lentos', 'Rápidos'], [[x['nucleo'], pct(x['lento']), pct(x['rapido'])] for x in o['nucleos']]) + '</details>')
    if o.get('relojes_lento_rapido'):
        n = dict(gpu_mhz='Reloj de la tarjeta gráfica, MHz', cpu_mhz='Reloj del procesador, MHz', vatios='Consumo del chip, W', cpu_c='Procesador, °C', soc_c='Chip, °C')
        H.append('<h2>Calor y relojes</h2><p class="mu">Si un reloj baja en los segundos lentos, la consola se está frenando sola.</p>' + tabla(['', 'Lentos', 'Rápidos'], [[n[k], es(v[0]), es(v[1])] for k, v in o['relojes_lento_rapido'].items()]))
    t = o['total']
    H.append('<h2>El camino de un cuadro</h2>' + tabla(['Tramo', 'Lentos, ms', 'Rápidos, ms'], [[n, es(media(q[k], q['slow'])), es(media(q[k], q['fast']))] for n, k in (('De leer el mando a las últimas órdenes', 'sub'), ('De las últimas órdenes al final de la tarjeta gráfica', 'after'), ('Nuestra espera antes de leer el mando', 'wait'), ('Nuestro pase, medido por el juego', 'pass'), ('Nuestro pase, por el reloj de la tarjeta gráfica', 'run'))]))
    if o['colas']:
        H.append('<details><summary>Trabajo que manda el juego a la tarjeta gráfica, por cola</summary>' + tabla(['Cola', 'Lentos, por cuadro', 'Rápidos, por cuadro'], [[x['cola'], es(x['por_cuadro_lento']), es(x['por_cuadro_rapido'])] for x in o['colas']]) + '</details>')
    if o.get('imagen'):
        x = o['imagen']
        H.append('<h2>Cómo quedó nuestra imagen</h2>' + tabla(['', 'Valor'], [['Imágenes generadas', x['imagenes']], ['Movimiento normal', pct(x['normal'])], ['Destellos', x['destello']], ['Cortes de escena', x['corte']], ['Con la máscara de la interfaz', pct(x['mascara_usada'])], ['Con pistas de lo que se movió en la interfaz', pct(x['pistas'])],
                 ['Interfaz en pantalla, parte de los puntos', pct(x['puntos_de_interfaz'])], ['Con mira', pct(x['con_mira'])], ['Con subtítulos', pct(x['con_subtitulos'])], ['Copias que no iban juntas', x['copias_no_van_juntas']]]))
    if o.get('pases'):
        H.append('<details><summary>Dónde perdieron tiempo los pases</summary>' + tabla(['Causa', 'Pases'], [[k, v] for k, v in o['pases'].items()]) + '</details>')
    if o.get('lugares'):
        H.append(f"<h2>Los lugares más pesados</h2><p class=\"mu\">Recorriste unos {es(o['camino_km'])} km. Cuadros de 200 metros, por la posición de la cámara.</p>" + tabla(['Lugar (x, y)', 'Segundos', 'ms por cuadro'], [[f"{x['x']}, {x['y']}", x['segundos'], es(x['ms'])] for x in o['lugares']]))
    c = o.get('comparacion')
    if c:
        H.append('<h2>Comparación en las mismas calles</h2>')
        if c.get('ms'):
            clear = lambda v: abs(v[0]) > 2 * v[1]
            H.append(f"<p>{c['celdas']} tramos de 50 metros, mirando hacia el mismo lado, están en las dos grabaciones. La otra ({E(c['con'])}) es {es(abs(c['ms'][0]))} ms por cuadro {'más lenta' if c['ms'][0] > 0 else 'más rápida'}" + (', y la diferencia es segura.' if clear(c['ms']) else ', pero eso cabe en el azar.') + '</p>')
            H.append(tabla(['La otra menos esta', 'Diferencia', 'Margen'], [['ms por cuadro real', es(c['ms'][0]), '± ' + es(2 * c['ms'][1])], ['Repetidas por segundo', es(c['repetidas_s'][0]), '± ' + es(2 * c['repetidas_s'][1])], ['Retraso, ms', es(c['retraso_ms'][0]), '± ' + es(2 * c['retraso_ms'][1])]]))
        else:
            H.append(f"<p>Solo {c['celdas']} tramos están en las dos grabaciones; hacen falta 5. No se puede comparar por lugares.</p>")
    x = o['fila_corta']
    if x['segundos_vistos']:
        H.append('<h2>La respuesta en zonas pesadas</h2>' + tabla(['', 'Valor'], [['Estado', x['estado']], ['Pares de turnos, con y sin ella', x['pares_en_total']]] + ([['Retraso, con menos sin', f"{es(x['retraso_ms'])} ms"], ['Tiempo por cuadro, con menos sin', f"{es(x['ms_por_cuadro'])} ms"]] if x['pares_en_total'] else [])))
    H.append('<h2>Lo que pasó mientras tanto</h2>')
    ev = [(x['s'], 'TV: ' + x['texto']) for x in o['avisos_tv']] + [(x['s'], 'Cambio: ' + ', '.join(f'{AJUSTES.get(k, k)}, de {v[0]} a {v[1]}' for k, v in x['cambio'].items())) for x in o['cambios']] + \
         [(x['s'], f"Resultado: {AJUSTES.get(x['ajuste'], x['ajuste'])}, {x['valor']}: {PRUEBA.get(x['prueba'], x['prueba'])}. {x['dice']}") for x in o['comprobados'] if x['suyo'] or x['prueba'] == 'no' or x['volvio']]
    H.append(tabla(['Minuto', 'Qué'], [[reloj(s), x] for s, x in sorted(ev)[:200]], 2) if ev else '<p>Ningún cambio ni aviso.</p>')
    if o.get('precio'):
        x = o['precio']
        H.append('<details><summary>Lo que costó grabar</summary>' + tabla(['', ''], [['Lecturas del juego para la grabación, por segundo', es(x['lecturas_s'], n=0)], ['Tiempo de la grabación, µs por segundo', es(x['us_s'], n=0)], ['La vez más larga, µs', x['peor_us']], ['Mayor hueco entre dos miradas, ms', x['hueco_mayor_ms']],
                 ['Todo nuestro programa, de un núcleo', pct(x['nuestro_programa'])], ['La lista de hilos, la vez más larga, µs', es(x['lista_de_hilos_us'])], ['Archivo, bytes por segundo', es(x['archivo_bytes_s'], n=0)], ['Un aviso en la TV, µs (el de en medio y el más largo)', f"{es(o['costo_avisos']['us_medio'], n=0)} y {es(o['costo_avisos']['us_mayor'], n=0)}"],
                  ['Lo mismo con su línea del registro', f"{es(o['costo_avisos']['con_registro_us_medio'], n=0)} y {es(o['costo_avisos']['con_registro_us_mayor'], n=0)}"]]) + '</details>')
    if o['fuentes']:
        H.append('<details><summary>Lecturas nuevas de la consola</summary>' + tabla(['Minuto', 'Lectura', 'Resultado', 'µs', 'Error'], [[reloj(x['s']), x['que'].replace('nucleos', 'núcleos'), x['como'], x['us'], x['error'] or ''] for x in o['fuentes']], 3) + '</details>')
    H.append('<script>' + JS + '</script></main></body></html>')
    return '\n'.join(x for x in H if x)


# ---- the network ----
def lista(base):
    from lee_captura import pide_url
    return json.loads(pide_url(base + '/api/registro'))


def baja(base, carpeta, cual):
    from lee_captura import pide_url
    e = lista(base)
    f = [x for x in e['files'] if not x['open'] and (cual is None or x['n'] == cual)]
    if not f:
        sys.exit('no hay ninguna grabacion terminada en la consola' + (': apaga primero el registro completo' if any(x['open'] for x in e['files']) else ''))
    f = max(f, key=lambda x: x['from'])
    n, size, t0 = e['part'], f['bytes'], time.time()

    def trozo(i):
        want = min(n, size - i * n)
        for tries in range(5):
            try:
                b = pide_url(f"{base}/api/registro/{f['n']}/{i}")
                if len(b) == want:
                    return b
            except OSError:
                pass
            time.sleep(.2 + tries)
        sys.exit(f'el trozo {i} no llega')
    P = [trozo(i) for i in range((size + n - 1) // n)]
    for _ in range(2):                                  # every block has its checksum: what is wrong is fetched again. What stays wrong is so on the console
        bad = sorted({k for a, b in bloques(b''.join(P))[1] for k in range(a // n, (b - 1) // n + 1)})
        if not bad:
            break
        for i in bad:
            P[i] = trozo(i)
    datos = b''.join(P)
    os.makedirs(carpeta, exist_ok=True)
    out = os.path.join(carpeta, time.strftime('registro-%Y%m%d-%H%M%S.bin', time.localtime(f['from'])))
    with open(out, 'wb') as q:
        q.write(datos)
    bad = bloques(datos)[1]
    print(f'{out}: {len(datos) / 1e6:.1f} MB en {time.time() - t0:.1f} s, ' + ('todas las sumas correctas' if not bad else f'{len(bad)} partes danadas ya en la consola; el resto sirve'))
    return out


def abre(f):
    with open(f, 'rb') as q:
        r = Registro(q.read())
    r.nombre = os.path.basename(f)
    return r


def informe(f, otro=None):
    o, q, T, L = cuentas(abre(f), abre(otro) if otro else None)
    base = os.path.splitext(f)[0]
    return o, pagina(o, q, T, L), base


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('que', choices=['baja', 'lista', 'informe'])
    a.add_argument('donde')
    a.add_argument('carpeta', nargs='?', default='.')
    a.add_argument('--cual', type=int)
    a.add_argument('--contra')
    a.add_argument('--salida', help='where the .html and .json go, without the ending')
    x = a.parse_args()
    f = x.donde
    if x.que != 'informe':
        from lee_captura import sitio
        base = sitio(x.donde)
        if x.que == 'lista':
            for y in lista(base)['files']:
                print(f"{y['n']}: {time.strftime('%d-%m-%Y %H:%M', time.localtime(y['from']))}, {y['bytes'] / 1e6:.1f} MB{', grabando' if y['open'] else ''}")
            return
        f = baja(base, x.carpeta, x.cual)
    o, h, base = informe(f, x.contra)
    base = x.salida or base
    with open(base + '.html', 'w', encoding='utf8') as q:
        q.write(h)
    with open(base + '.json', 'w', encoding='utf8') as q:
        json.dump(o, q, ensure_ascii=False, indent=1)
    print('\n'.join(veredicto(o)))
    print(base + '.html'); print(base + '.json')


if __name__ == '__main__':
    main()
