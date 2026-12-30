#!/usr/bin/env python3
"""tools/read_record.py on recordings made here, in which everything is known: python3 test_read_record.py [folder for the files] [real recording from the tests in C]"""
import http.server, json, os, struct, sys, tempfile, threading, zlib
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
import read_record as lr

EPOCH = 1798000000


class Maker:
    """a recording, block by block"""
    def __init__(self, ses=EPOCH):
        self.ses, self.seq, self.b, self.cur, self.at = ses, 0, bytearray(), bytearray(), 0

    def block(self, kind, p, ms):
        self.seq += 1
        h = struct.pack('<4sIIIIIHHI', b'VGB1', len(p), 0, self.seq, self.ses, ms, kind, 1, 0)
        c = zlib.crc32(p, zlib.crc32(h))
        self.b += h[:8] + struct.pack('<I', c) + h[12:] + p

    def seal(self, ms):
        if self.cur:
            self.block(1, bytes(self.cur), ms)
        self.cur = bytearray()

    def rec(self, name, p, ms):
        t = {v: k for k, v in lr.KIND.items()}[name]
        if len(self.cur) + 8 + len(p) > lr.ROOM:
            self.seal(ms)
        self.cur += struct.pack('<2BHI', t, 1, 8 + len(p), ms) + p


def game(ses=EPOCH, mins=6, slow_ms=37., thread='[GTA] Render', gpu=False, drift=0.):
    """he drives round a square again and again; one quarter of it is slow. The clock of the pad reads begins just before it goes round (32 bits)"""
    h, us, ix, epoch0 = Maker(ses), 2 ** 32 - 60_000_000, 1000, ses
    n = mins * 60
    h.rec('text', json.dumps(dict(what='begin', pid=77, version='t')).encode(), 0)
    h.rec('set', json.dumps(dict(fg=1, lod_scale=0)).encode(), 0)
    for tid, pid, what, cores, name in ((140, 77, 1, 0x1fff, thread), (141, 77, 1, 0x1fff, '[GTA] Update'), (116, 77, 3, 0x20, 'fg_pace'), (117, 4242, 4, 0x1fff, 'ViceTuner.elf'), (900, 5, 1, 0x7, 'SceShellCore')):
        h.rec('name', struct.pack('<2IB3xII32s', tid, pid, what, cores, 1, name.encode()), 1000)
    tseq, piece, flips, out_flip, t, base = 1, bytearray(), 500, us, 0., us
    begin = 250                                          # the trace began a little later than the recording
    cset = bytes([0x50]) + bytes([1, 3, 1, 4, 7, 7, 0, 1, 0, 0, 0, 0, 0, 2, 0])
    def state(why):
        return struct.pack('<7I', 0x40 | why, ix, us & 0xffffffff, flips, out_flip & 0xffffffff, int(t), epoch0 + int(t) // 1000)
    piece += struct.pack('<8I', 0x31525456, tseq, ses, ses, 7, 22, 12, 0) + state(0) + cset
    sent, before = 0, None
    def tee():
        nonlocal sent, before
        if len(piece) > sent:
            ini = before or (0, 0, 0, 0)
            h.block(2, struct.pack('<4Ii5I', tseq, sent, ses, 7, begin, *ini, int(t)) + cset + bytes(piece[sent:]), begin + int(t))
        sent, before = len(piece), (ix, us & 0xffffffff, flips, out_flip & 0xffffffff)
    pos, last_s, execs, seq, rnd = 0., -1, 0, 0, np.random.default_rng(3)
    truth = dict(slow=0, frames=0)
    while t < n * 1000:
        s = int(t // 1000)
        side, along = int(pos // 500) % 4, pos % 500
        slow = side == 2
        dt = (slow_ms if slow else 33.4) + drift + rnd.normal(0, .15)
        t += dt
        d4 = int(round(dt * 1000 / 4))
        us += d4 * 4; ix += 1; pos += 20 * dt / 1000; truth['frames'] += 1
        sub = 76000 if slow and not gpu else 60000
        done = sub + (9000 if slow and gpu else 700)
        f = lambda v: int(v) // 4
        r = struct.pack('<2B5Hh3H2B', 0x13, (ix & 15) << 4, d4, f(2000), f(sub), 0, f(done), 100, f(95000 + (12000 if slow else 0)), f(2100), int(1. * 4096), 10, 1 | 4)
        vb = int(round(us / 16683.35)) - int(round((us - d4 * 4) / 16683.35))
        fl = bytearray()
        out = out_flip
        for k, buf in enumerate((2, ix & 1)):
            v = 1 if k == 0 else max(1, vb - 1)
            out += v * 16683
            fl += struct.pack('<2Bb1B', 0x30 | buf, 1 << 4 | v, 0, ix & 255)
        if len(piece) + len(r) + len(fl) + 32 > 32768:
            tee()
            tseq += 1; piece = bytearray(struct.pack('<8I', 0x31525456, tseq, ses, ses, 7, 22, 12, 0)); sent = 0
            ix -= 1; us -= d4 * 4
            piece += state(1) + cset
            ix += 1; us += d4 * 4
        piece += r + fl
        flips += 2; out_flip = out
        if len(piece) - sent > 4096:
            tee()
        if s != last_s:                                  # once a second
            ms = begin + int(t)
            last_s = s
            truth['slow'] += slow
            x, y = [(along, 0), (500, along), (500 - along, 500), (0, 500 - along)][side]
            fw = [(1, 0), (0, 1), (-1, 0), (0, -1)][side]
            h.rec('place', struct.pack('<I3f3hH', ms, 1000. + x, 2000. + y, 30., fw[0] * 32000, fw[1] * 32000, 0, 5000), ms)
            h.rec('second', struct.pack('<10I2H10B3BB3I2HII2H2I', ix, us & 0xffffffff, execs, 0, 0, 0, flips, seq, 0, 0, 2990, 1260, 1, 4, 5, 7, 4, 0, 0x2f, 0, 0, 7, 21, 4, 0, 1, 1, 2, 3, 83, 120, 20000, 1400, 80, 13, len(h.b), 0), ms)
            busy = [int((.97 if k == 4 and slow else .5) * 10000) if k < 13 else 65535 for k in range(16)]
            u = [(140, 9700 if slow and not gpu else 6900), (141, 4000), (116, 300), (117, 60), (900, 200)]
            h.rec('cpu', struct.pack('<IHH4B16H', 1000000, 1400, 420, len(u), 1, 1, 2, *busy) + b''.join(struct.pack('<IHH', a, b, b // 4) for a, b in u), ms)
            st = [(140, 2 if slow else 3, 4, b'umtxn'), (141, 3, 2, b'umtxn'), (116, 3, 5, b'nanslp')]
            h.rec('state', struct.pack('<HHB3x', 201, 300, len(st)) + b''.join(struct.pack('<I4B6sHH', a, b, 4, c, 88, w, 5, 1) for a, b, c, w in st), ms)
            h.rec('queues', struct.pack('<I', 1000) + struct.pack('<2BH', 0x20, 0, 90 if slow else 30) + struct.pack('<2BH', 0x2f, 0, 30), ms)
            if s % 10 == 0:
                soc = [0] * 32; soc[20] = 2230 if not slow else 2100
                h.rec('clocks', struct.pack('<32H16H2H8II', *soc, *([3500] * 16), 70 + s // 60, 66, *([15000] * 8), 15), ms)
            if s == 100:
                h.rec('mark', json.dumps(dict(n=1, pad=1, ix=ix, trial=0)).encode(), ms)
                h.rec('detail', b''.join(struct.pack('<3I5H2B', ms - 12 * k, 0, 4, ix & 65535, 0, 0, 0, 0, 1, 12) for k in range(300)), ms)
                h.rec('note', 'TV: ViceLua Tuner. Recording: moment 1 marked.'.encode(), ms)
                h.rec('text', json.dumps(dict(what='tv', n=1, us=2500, all_us=2700, rc=0)).encode(), ms)
                h.rec('text', json.dumps(dict(what='tv', n=1, us=61000, all_us=75000, rc=0)).encode(), ms)
                h.rec('text', json.dumps(dict(what='tv', n=2, us=9000)).encode(), ms)
                h.rec('change', json.dumps(dict(key='lod_scale', value='90%', proof='held', his=1, pad=0, back=0, ms=1800, why='Active at 90%. Most noticeable on distant objects.')).encode(), ms)
                h.rec('change', json.dumps(dict(key='fg', value='30 to 60', proof='measured', his=0, pad=0, back=0, ms=2100, why='Mode active, generating 30 FPS.')).encode(), ms)
            if s == 200:
                h.rec('set', json.dumps(dict(fg=1, lod_scale=90)).encode(), ms)
            h.rec('image', b''.join(struct.pack('<2H4B2II4I', seq + k & 65535, 4096, 4, 2, 0, 1, 0x70007000, 0x70007000, 0, 100, 0, 0, 0) for k in range(30)), ms); seq += 30
            if s % 2:
                h.seal(ms)
    tee()
    for i in range(4):                                   # the short line in front of the GPU: two seconds with it and two without, and two pairs
        h.rec('text', json.dumps(dict(what='keep', ix=i, state=0, **{'with': i % 2}, byte=141 * (i % 2), wants=141, hold=1, early_us=9000 if i % 2 else 30000, mean_us=36000, off=0, outs=1)).encode(), int(t) - 900 + i)
    for i in (1, 2):
        h.rec('text', json.dumps(dict(what='keep_pair', ix=i, n=i, first=0, t_us=100 * i, lag_us=-10000 * i, sum_t=(100, 300)[i - 1], sum_lag=(-10000, -30000)[i - 1], state=i - 1)).encode(), int(t) - 800 + i)
    h.rec('text', json.dumps(dict(what='gain', key='low_shadows', sets=1, how=1, said='sooner', diff_us=-4100, err_us=300, before=[6, 5500, 61000, 33400, 92000], after=[3, 1400, 61010, 33400, 88000], **{'from': 0, 'to': 4})).encode(), int(t))
    h.rec('text', json.dumps(dict(what='end', why=1, marks=1, lost=0)).encode(), int(t)); h.seal(int(t))
    return bytes(h.b), truth


def near(a, b, e):
    assert a is not None and abs(a - b) <= e, (a, b, e)


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp()
    os.makedirs(d, exist_ok=True)
    save = lambda n, b: (open(os.path.join(d, n), 'wb').write(b), os.path.join(d, n))[1]
    a, ta = game()
    b, tb = game(EPOCH + 90000, slow_ms=35.5, drift=0.)
    fa, fb = save('record-a.bin', a), save('record-b.bin', b)
    o, h, _ = lr.report(fa, fb)
    assert o['gaps'] == 0 and o['damaged'] == 0 and o['end'] == 'the game was closed'
    near(o['slow_s'], ta['slow'], 8); near(o['playing_s'], 360, 2)
    assert o['brake'][0]['what'] == 'one thread full' and o['brake'][0]['thread'] == '[GTA] Render' and o['brake'][0]['share'] > .9
    x = o['threads'][0]
    assert x['thread'] == '[GTA] Render'; near(x['slow'], .97, .03); near(x['fast'], .69, .03)
    assert o['fg_pace']['core'] == 5 and o['fg_pace']['its_core'] == 4 and not o['fg_pace']['same']
    near(o['total']['lag_ms'], 98, 1.5)
    near(o['clocks_slow_fast']['gpu_mhz'][0], 2100, 40); near(o['clocks_slow_fast']['gpu_mhz'][1], 2230, 20)
    q = [c for c in o['queues'] if c['queue'] == '20'][0]; assert q['per_frame_slow'] > 2 * q['per_frame_fast']
    assert len(o['marks']) == 1 and o['marks'][0]['by'] == 'pad' and o['marks'][0]['looks'] == 300 and o['marks'][0]['notes'] == [] and o['changes'] == [dict(s=200, change=dict(lod_scale=[0, 90]))]
    assert o['notice_cost']['notices'] == 4 and o['notice_cost']['us_max'] == 61000 and o['notice_cost']['with_log_us_max'] == 75000 and '61000' in h
    assert [x['setting'] for x in o['checked']] == ['lod_scale', 'fg'] and 'Result: Draw distance, 90%: checked, the game holds it.' in h and 'Result: Frame rate' not in h
    assert o['measured'][0]['ms'] == -4.1 and o['measured'][0]['alone'] and 'Shadows, original to no ray tracing' in h and 'ends sooner' in h
    c = o['comparison']                                  # three quarters are the same, one is 1.5 ms faster in the other
    assert c['cells'] >= 36; near(c['ms'][0], -.375, .12)
    assert '<script src' not in h and 'http' not in h.replace('http-equiv', '') and 'border-left' not in h and 'gradient' not in h and 'uppercase' not in h
    # the graphics card is the brake
    o2, _, _ = lr.report(save('record-g.bin', game(gpu=True)[0]))
    assert o2['brake'][0]['what'] == 'graphics card' and o2['brake'][0]['share'] > .9
    # the first evening: the threads and the heat come late, or never. The first lines say what is known, what is not, and since when
    def without(late, what=('cpu', 'state', 'clocks')):
        was = Maker.rec
        Maker.rec = lambda self, name, p, ms: None if name in what and ms < late * 1000 else was(self, name, p, ms)
        try:
            return lr.report(save('record-t.bin', game()[0]))[0]
        finally:
            Maker.rec = was
    v = lr.verdict(without(240))
    assert v[1].index('[GTA] Render') < v[1].index('thread not known') and any('The threads were read from minute ' in x for x in v) and any('The heat and the clocks, from minute' in x for x in v), v
    v = lr.verdict(without(10 ** 6))
    assert 'Render' not in ' '.join(v) and any('The threads were not read' in x for x in v) and any('The heat and the clocks were not read' in x for x in v), v
    assert not lr.missing(o), lr.missing(o)
    x = o['short_line']
    assert (x['state'], x['pairs_in_all'], x['ms_per_frame'], x['lag_ms'], x['early_with_ms'], x['early_without_ms'], x['off_for_repeats']) == ('stays', 2, .15, -15., 9., 30., 1) and 'The response in heavy zones' in h, x
    # cut anywhere, and damaged in the middle: the rest is still right
    for k in (17, 4000, 30000, len(a) // 2):
        o3, _, _ = lr.report(save('record-c.bin', a[:-k]))
        assert o3['damaged'] <= 1 and 'abruptly' in o3['end'] and o3['playing_s'] > 100
    z = bytearray(a)
    for k in (len(a) // 3, len(a) // 2):
        z[k:k + 50] = bytes(50)
    o4, _, _ = lr.report(save('record-d.bin', bytes(z)))
    assert o4['gaps'] >= 1 and o4['playing_s'] > 330 and abs(o4['total']['ms_per_frame'] - o['total']['ms_per_frame']) < .1 and o4['brake'][0]['thread'] == '[GTA] Render'
    # over the network, with a line that breaks and one that lies
    fails = dict(n=0)
    class Srv(http.server.BaseHTTPRequestHandler):
        def log_message(self, *x): pass
        def do_GET(self):
            fails['n'] += 1
            if self.path == '/api/registro':
                p = json.dumps(dict(on=0, part=65536, files=[dict(n=1, **{'from': EPOCH, 'bytes': len(a), 'open': 0}), dict(n=2, **{'from': EPOCH + 99, 'bytes': 5, 'open': 1})])).encode()
            else:
                i = int(self.path.split('/')[-1]); p = a[i * 65536:(i + 1) * 65536]
                if fails['n'] == 4: p = p[:-9]
                if fails['n'] == 6: p = p[:5000] + b'xxxx' + p[5004:]
            self.send_response(200); self.send_header('Content-Length', str(len(p))); self.end_headers(); self.wfile.write(p)
    s = http.server.HTTPServer(('127.0.0.1', 0), Srv)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    f = lr.fetch(f'http://127.0.0.1:{s.server_port}', os.path.join(d, 'net'), None)
    s.shutdown()
    assert open(f, 'rb').read() == a
    if len(sys.argv) > 2:                                # one from the tests in C: the two sides agree on the file
        o5, h5, _ = lr.report(sys.argv[2])
        assert o5['gaps'] == 0 and o5['damaged'] == 0 and len(o5['sources']) == 8 and o5['threads'][0]['thread'] == '[GTA] Render' and o5['playing_s'] > 300 and o5['image']['images'] > 1000 and o5['clocks'][0]['gpu_mhz'] == 2230
        near(o5['total']['ms_per_frame'], 33.3, .2)
    open(os.path.join(d, 'record-a.html'), 'w').write(h)
    print('read_record: all of it right')


if __name__ == '__main__':
    main()
