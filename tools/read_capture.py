#!/usr/bin/env python3
"""The capture on demand of ViceLua Tuner (fg_grab=1, src/vt/fg_grab.h) on a computer: asks for one, fetches it and makes a scene of it.

  python3 read_capture.py request IP[:6160] [SECONDS]       asks for a capture SECONDS from now (default 5) and waits until it is ready
  python3 read_capture.py fetch   IP[:6160] FOLDER          fetches it, piece by piece, and checks every part -> FOLDER/capture-DATE.bin
  python3 read_capture.py look    capture.bin               what is in it, and pictures of it next to it (PNG)
  python3 read_capture.py scene   capture.bin [scene.npz]   the scene, for the shader tests: from read_capture import scene, layers

Only addresses of the local network are taken. Only the standard library and numpy.

The scene has the format of the test sets: c, p = the pictures N and N-1, 3840x2160, r | g << 10 | b << 20 (known in the window `rec` only; around it the edge goes on),
v1, v0 = vectors of N and N-1 as the game wrote them (rows, columns, x and y), d1, d0 = their depth, rec = where to look: the window less 64 pixels on every side.
More than the others have: window (the whole window), m1, m0 = the game's interface as the shaders see it (one bool per pixel), table = the 256 words of the pass,
o = our own image from the console (0 where it was not read in time), o_ok = where it was.
A scene saved by an older version of this file has `ventana` and `tabla` for `window` and `table`: it is read all the same."""
import ipaddress, json, os, socket, struct, sys, time, urllib.parse, urllib.request, zlib
import numpy as np

HEAD, PORT, W, H = 4096, 6160, 3840, 2160
WHAT = {1: 'scratch', 2: 'image', 3: 'vectors', 4: 'depth', 5: 'masks', 6: 'lines 0-511', 7: 'lines 512-767', 8: 'hints'}


# ---- the network ----
def site(a):
    host, _, port = a.partition(':')
    ip = ipaddress.ip_address(socket.gethostbyname(host))
    if not (ip.is_private or ip.is_loopback or ip.is_link_local):
        sys.exit(f'{host} is not in the local network')
    return f'http://{ip}:{int(port or PORT)}'


def get_url(u, data=None, t=15):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))        # never through a proxy
    with opener.open(urllib.request.Request(u, data=data), timeout=t) as r:
        return r.read()


def status(base):
    return json.loads(get_url(base + '/api/grab'))


def request(base, sec):
    get_url(base + '/api/config', urllib.parse.urlencode({'fg_grab': int(sec) + 1}).encode())
    end, before = time.time() + sec + 75, ''
    while time.time() < end:
        time.sleep(1)
        e = status(base)
        if e['say'] != before:
            before = e['say']
            print(before)
        if e['state'] in (3, 4):
            return e['state'] == 3
    print('no answer in time')
    return False


def fetch(base, folder):
    e = status(base)
    if not e['size']:
        sys.exit('there is no capture on the console yet')
    n, t0, out = e['part'], time.time(), []
    for i in range((e['size'] + n - 1) // n):
        want = min(n, e['size'] - i * n)
        for tries in range(5):
            try:
                b = get_url(f'{base}/api/grab/{i}')
                if len(b) == want:
                    break
            except OSError:
                pass
            time.sleep(1 + tries)
        else:
            sys.exit(f'piece {i} does not come through')
        out.append(b)
    data = b''.join(out)
    c = Capture(data)                       # every part is checked here
    os.makedirs(folder, exist_ok=True)
    f = os.path.join(folder, time.strftime('capture-%Y%m%d-%H%M%S.bin'))
    with open(f, 'wb') as q:
        q.write(data)
    print(f'{f}: {len(data) / 1e6:.1f} MB in {time.time() - t0:.1f} s, all checksums right{"" if c.whole else "; NOT WHOLE: " + c.missing()}')
    return f


# ---- the order of the texels: 64 KiB blocks, swizzle 0x1b ----
def block32():
    """offset, in texels, of (y, x) in a block of 128x128 texels of 4 bytes: measured by ViceFX (driver/ps5vk_detile.h)"""
    x, y = np.arange(128)[None], np.arange(128)[:, None]
    return ((((x << 2) & 0x0c) ^ ((x << 5) & 0x380) ^ ((x << 4) & 0x400) ^ ((x << 6) & 0x800) ^ ((x << 9) & 0xa000)) ^
            (((y << 4) & 0x70) ^ ((y << 5) & 0xf00) ^ ((y << 9) & 0x1000) ^ ((y << 8) & 0x4000))) >> 2


# 2 bytes a texel, blocks of 256x128: columns of the matrix for x4..x7 and y3..y6, as offsets of whole 256 bytes. The first guess goes over from the layout of 4 bytes
# (x one bit further); whether it is right is measured on the picture itself, and if not the right one is worked out from it (solve16).
COL16 = (0x01, 0x02 | 0x20, 0x08, 0x04 | 0x80, 0x01 | 0x10, 0x02, 0x04, 0x08 | 0x40)


# inside 256 bytes, 16x8 texels: which coordinate each bit of the offset is, the lowest first. The first one goes with the layout of 4 bytes; the others are how AMD orders them elsewhere
MICRO16 = ('x0x1x2y0y1y2x3', 'x0x1x2y1y0y2x3', 'x0y0x1y1x2y2x3', 'x0x1y0y1x2y2x3', 'x0x1x2y0y1x3y2')


def micro16(o=MICRO16[0]):
    """offset, in texels, of (y, x) in 256 bytes: 16x8 texels"""
    x, y = np.arange(16)[None], np.arange(8)[:, None]
    return sum((((x if o[2 * i] == 'x' else y) >> int(o[2 * i + 1])) & 1) << i for i in range(7))


def which_micro(raw):
    """the smoothest one"""
    q = np.log2(np.maximum(raw[:raw.size // 128 * 128].reshape(-1, 128).astype(np.float32), 1e-6))
    q = q[q.std(axis=1) > 1e-3][:200000 // 128 * 8]
    if not len(q):
        return MICRO16[0]
    f = [np.minimum(np.abs(np.diff(q[:, micro16(o).ravel()].reshape(-1, 8, 16), axis=a)), 1).mean() * k for o in MICRO16 for a, k in ((1, 1), (2, 1))]
    g = [f[2 * i] + f[2 * i + 1] for i in range(len(MICRO16))]
    return MICRO16[int(np.argmin(g))] if min(g) < g[0] * .97 else MICRO16[0]


def block16(col, mic=MICRO16[0]):
    x, y = np.arange(256)[None], np.arange(128)[:, None]
    big = np.zeros((128, 256), int)
    for k in range(4):
        big ^= ((x >> (4 + k)) & 1) * col[k] ^ ((y >> (3 + k)) & 1) * col[4 + k]
    return big * 128 + np.tile(micro16(mic), (16, 16))


def arrange(raw, order, w, h):
    """raw texels of whole blocks -> picture"""
    bh, bw = order.shape
    nx, ny = (w + bw - 1) // bw, (h + bh - 1) // bh
    t = raw[:nx * ny * bh * bw].reshape(ny, nx, bh * bw, *raw.shape[1:])[:, :, order.ravel()]
    return t.reshape(ny, nx, bh, bw, *raw.shape[1:]).swapaxes(1, 2).reshape(ny * bh, nx * bw, *raw.shape[1:])[:h, :w]


def scramble(img, order):
    """the way back, for the tests"""
    bh, bw = order.shape
    h, w = img.shape[:2]
    nx, ny = (w + bw - 1) // bw, (h + bh - 1) // bh
    full = np.zeros((ny * bh, nx * bw) + img.shape[2:], img.dtype)
    full[:h, :w] = img
    t = full.reshape(ny, bh, nx, bw, *img.shape[2:]).swapaxes(1, 2).reshape(ny, nx, bh * bw, *img.shape[2:])
    o = np.empty_like(t)
    o[:, :, order.ravel()] = t
    return o.reshape(-1, *img.shape[2:])


def jumps(d):
    """how rough a picture is at the borders of the 16x8 squares, against inside of them: about 1 when the squares are in their places"""
    d = np.log2(np.maximum(d.astype(np.float32), 1e-6))
    dx, dy = np.abs(np.diff(d, axis=1)), np.abs(np.diff(d, axis=0))
    at = np.minimum(dx[:, 15::16], 1).mean() + np.minimum(dy[7::8], 1).mean()
    return float(at / max(np.minimum(dx[:, 7::16], 1).mean() + np.minimum(dy[3::8], 1).mean(), 1e-4))


def solve16(raw, mic=MICRO16[0]):
    """The eight columns, from the picture alone. The number of a square of 16x8 texels in its block and that of its right neighbour differ by the same thing in half of all
    squares (x4 changes), by another in a quarter of them (x4 and x5), and so on, in every block. So every square looks for the one that goes on where it ends, over all
    blocks together, and the differences are counted. That is where the search begins; then one column after the other is changed as long as all borders fit better."""
    q = np.log2(np.maximum(raw[:raw.size // 32768 * 32768].reshape(-1, 256, 128)[:, :, micro16(mic).ravel()].reshape(-1, 256, 8, 16).astype(np.float32), 1e-6))
    q = q[q.std(axis=(1, 2, 3)) > .02]
    col, ms = [], []
    a = np.arange(256)
    if not len(q):
        return COL16
    for last, first in ((q[..., :, 15], q[..., :, 0]), (q[..., 7, :], q[..., 0, :])):
        m = np.full((256, 256), 9., np.float32)
        for c in range(1, 256):
            m[:, c] = np.minimum(np.abs(last - first[:, a ^ c]), .5).mean(axis=(0, 2))
        ms.append(m)
        votes = np.bincount(m.argmin(1), minlength=256).astype(float)
        before = 0
        for k in range(4):
            votes[0] = 0
            c = int(votes.argmax())
            col.append(c ^ before)
            before, votes[c] = c, 0
    x, y = np.tile(np.arange(16), 16), np.repeat(np.arange(16), 16)

    def cost(c):                            # c: candidates x 8 -> the mean error over all borders inside a block
        sq = np.zeros((len(c), 16, 16), int)
        for k in range(4):
            sq ^= (((x >> k) & 1) * c[:, k:k + 1] ^ ((y >> k) & 1) * c[:, 4 + k:5 + k]).reshape(-1, 16, 16)
        once = (np.diff(np.sort(sq.reshape(len(c), 256), 1), axis=1) > 0).all(1)       # every square in one place only
        return np.where(once, ms[0][sq[:, :, :-1], sq[:, :, :-1] ^ sq[:, :, 1:]].mean((1, 2)) + ms[1][sq[:, :-1], sq[:, :-1] ^ sq[:, 1:]].mean((1, 2)), 9.)
    rng, best = np.random.default_rng(1), (9., np.array(COL16))
    for turn in range(60):
        c = np.array(col) if turn == 0 else np.where(rng.random(8) < .5, best[1], rng.integers(1, 256, 8))
        v = cost(c[None])[0]
        while True:
            t = np.repeat(c[None], 8 * 255, 0)
            t[np.arange(2040), np.repeat(np.arange(8), 255)] = np.tile(np.arange(1, 256), 8)
            e = cost(t)
            k = int(e.argmin())
            if e[k] >= v - 1e-6:
                break
            v, c = e[k], t[k]
        if v < best[0]:
            best = (v, c)
    return tuple(int(k) for k in best[1])


# ---- the file ----
class Capture:
    def __init__(s, data):
        s.b = data
        if data[:8] != b'VTGRAB1\0':
            raise ValueError('this is not a capture')
        head = bytearray(data[:HEAD])
        crc = struct.unpack_from('<I', head, 108)[0]
        head[108:112] = bytes(4)
        if zlib.crc32(head) != crc or len(data) != struct.unpack_from('<I', head, 12)[0]:
            raise ValueError('the head of the capture is damaged, or the file is not complete')
        k = struct.unpack_from('<33I', head, 8)
        (_, s.size, n, s.whole, s.vw, s.vh, s.blocks, s.ow, s.oh, s.x0, s.y0, s.w, s.h, s.tok, s.tok_before, s.seq, s.set) = k[:17]
        s.ok, s.tiles, s.kbs, s.shot_us, s.hold_ms, s.passes = k[17:20], k[20], k[21], k[22], k[23], k[24]
        s.table = np.frombuffer(bytes(head), np.uint32, 256, 144)
        s.parts = {}
        for i in range(n):
            what, back, at, ln, got, c, file = struct.unpack_from('<6IQ', head, 1168 + 32 * i)
            if zlib.crc32(data[file:file + got]) != c:
                raise ValueError(f'the part "{WHAT[what]}" is damaged: fetch it again')
            s.parts[what, back] = (file, ln, got)
        s.order32 = block32()
        s.col16, s.mic16 = COL16, None

    def missing(s):
        return ', '.join(f'{WHAT[w]} of {"N-1" if b else "N"} {g * 100 // max(l, 1)} %' for (w, b), (_, l, g) in s.parts.items() if g < l)

    def part(s, what, back=0, dtype=np.uint8):
        f, l, g = s.parts[what, back]
        a = np.zeros(l, np.uint8)
        a[:g] = np.frombuffer(s.b, np.uint8, g, f)
        return a.view(dtype)

    def vectors(s, back=0):
        return arrange(s.part(3, back, np.float16).reshape(-1, 2), s.order32, s.vw, s.vh).astype(np.float32)

    def depth(s, back=0):
        raw = s.part(4, back, np.float16)
        s.mic16 = s.mic16 or which_micro(raw)
        d = arrange(raw, block16(s.col16, s.mic16), s.vw, s.vh)
        if s.col16 == COL16 and jumps(d) > 1.6:             # the guess is wrong: it is worked out, once
            other = solve16(raw, s.mic16)
            e = arrange(raw, block16(other, s.mic16), s.vw, s.vh)
            if jumps(e) < jumps(d):
                s.col16, d = other, e
                print('the depth has another order than expected; worked out:', [hex(c) for c in other], f'(borders {jumps(d):.2f})')
        return d.astype(np.float32)

    def lines(s, back=0):
        return np.concatenate([s.part(6, back, np.uint32), s.part(7, back, np.uint32)]).reshape(s.h, s.w)

    def mask(s, back=0):
        """True where the shaders take a pixel for interface, and whether it says that it is of this frame"""
        a = s.part(5, back, np.uint32)
        w = a[:480 * 540].reshape(540, 480)
        bit = (np.arange(8)[None] + 8 * np.arange(4)[:, None])
        m = (w[:, None, :, None] >> bit[None, :, None, :]) & 1
        return m.reshape(H, W).astype(bool), int(a[0xfd200 // 4]) == (s.tok_before if back else s.tok)

    def image(s):
        """our image in the window, and where it is known"""
        o, ok = np.zeros((s.h, s.w), np.uint32), np.zeros((s.h, s.w), bool)
        a = s.part(2, 0, np.uint32)
        for i in range(a.size // 16384):
            y, x = i // 15 * 128, i % 15 * 128
            if s.ok[i // 32] >> (i % 32) & 1:
                o[y:y + 128, x:x + 128] = a[i * 16384:][s.order32.ravel()].reshape(128, 128)
                ok[y:y + 128, x:x + 128] = True
        return o & 0x3fffffff, ok


def whole(c, v):
    """a window in the middle of a whole picture: around it the edge goes on"""
    return np.pad(v, ((c.y0, H - c.y0 - c.h), (c.x0, W - c.x0 - c.w)), 'edge')


def scene(f):
    """the scene of a capture (.bin), or one that was saved (.npz)"""
    if str(f).endswith('.npz'):
        z = np.load(f)
        m = {{'ventana': 'window', 'tabla': 'table'}.get(k, k): z[k] for k in z.files}       # the two names an older version of this file saved them under
        c = type('v', (), dict(zip(('x0', 'y0', 'w', 'h'), (int(q) for q in m['window']))))
        for k in ('c', 'p', 'o', 'o_ok'):
            m[k] = whole(c, m[k]) if k in 'cp' else m[k]
        m['rec'] = tuple(int(q) for q in m['rec'])
        for k in ('v1', 'v0', 'd1', 'd0'):
            m[k] = m[k].astype(np.float32)
        return m
    c = Capture(open(f, 'rb').read())
    o, ok = c.image()
    m1, t1 = c.mask(0)
    m0, t0 = c.mask(1)
    if not t1:
        print('the masks of N are not of this frame (no interface was read in that pass): taken as empty')
        m1 = m1 & False
    if not t0:
        m0 = m0 & False
    return dict(c=whole(c, c.lines(0)), p=whole(c, c.lines(1)), v1=c.vectors(0), v0=c.vectors(1), d1=c.depth(0), d0=c.depth(1),
                rec=(c.x0 + 64, c.y0 + 64, c.w - 128, c.h - 128), window=(c.x0, c.y0, c.w, c.h), m1=m1, m0=m0, table=c.table, o=o, o_ok=ok)


def layers(m):
    """The interface as an image for the small pass (rows, columns, r g b a, 0 to 1), of N-1 and of N: made so that the small pass makes the same masks of it. Its colours
    are those of the picture where it covers it (known in the window only)."""
    out = []
    for q, pic in ((m['m0'], m['p']), (m['m1'], m['c'])):
        a = q.copy()                        # a bit is set when one of (x..x+1, y..y+1) is opaque: opaque is what sets no bit that is not there
        a[1:] &= q[:-1]
        a[:, 1:] &= a[:, :-1].copy()
        r = np.zeros((H, W, 4), np.float32)
        r[a, 3] = 243 / 255
        for i in range(3):
            r[a, i] = np.round(((pic[a] >> (10 * i)) & 1023) / 1023 * 243) / 255
        out.append(r)
    return out


def save(m, f):
    x, y, w, h = m['window']
    z = dict(m, c=m['c'][y:y + h, x:x + w], p=m['p'][y:y + h, x:x + w], window=np.array(m['window']), rec=np.array(m['rec']))
    for k in ('v1', 'v0', 'd1', 'd0'):      # what the console has: half floats
        z[k] = m[k].astype(np.float16)
    np.savez_compressed(f, **z)


def png(f, a):
    a = np.asarray(a, np.uint8)
    h, w = a.shape[:2]
    rows = np.concatenate([np.zeros((h, 1), np.uint8), a.reshape(h, -1)], 1).tobytes()
    q = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(f, 'wb') as o:
        o.write(b'\x89PNG\r\n\x1a\n' + q(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 0 if a.ndim == 2 else 2, 0, 0, 0)) + q(b'IDAT', zlib.compress(rows, 6)) + q(b'IEND', b''))


def color(p):
    """10-bit PQ to something a screen shows"""
    v = np.stack([p & 1023, p >> 10 & 1023, p >> 20 & 1023], -1) / 1023.
    x = np.maximum(v, 0) ** (1 / 78.84375)
    l = (np.maximum(x - .8359375, 0) / (18.8515625 - 18.6875 * x)) ** (1 / .1593017578125) * 10000 / 400
    return np.clip((l / (1 + l * .4)) ** (1 / 2.2) * 255, 0, 255)


def look(f):
    c = Capture(open(f, 'rb').read())
    t = c.table
    v, d = c.vectors(), c.depth()
    m, ok = c.mask()
    print(f'pass {c.seq}, copies {c.tok >> 4} and {c.tok_before >> 4}, {"whole" if c.whole else "NOT WHOLE: " + c.missing()}')
    print(f'the game draws {c.vw}x{c.vh}; window {c.w}x{c.h} at {c.x0},{c.y0}; {c.tiles} of 90 tiles of our own image')
    print(f'this memory was read with {c.kbs / 1000:.1f} MB/s; first part {c.shot_us / 1000:.0f} ms, without copies for {c.hold_ms} ms, {c.passes} passes copied')
    print(f'vectors: x {np.nanmin(v[..., 0]):.2f} to {np.nanmax(v[..., 0]):.2f}, y {np.nanmin(v[..., 1]):.2f} to {np.nanmax(v[..., 1]):.2f}; depth {d.min():.5f} to {d.max():.5f}, borders of its squares {jumps(d):.2f} (1 = in order)')
    print(f'interface: {m.mean() * 100:.2f} % of the screen{"" if ok else ", NOT of this frame"}; flags of the pass {t[51]:#x}, light of the frame {t[34]:#x}, small pass says {t[92]:#010x} {t[93]:#010x}')
    s = os.path.splitext(f)[0]
    png(s + '-N.png', color(c.lines(0)))
    png(s + '-N-1.png', color(c.lines(1)))
    png(s + '-ours.png', color(c.image()[0]))
    k = max(np.nanpercentile(np.abs(v), 99.5), 1e-3)
    png(s + '-vectors.png', np.clip(np.nan_to_num(np.stack([v[..., 0], v[..., 1], v[..., 0] * 0], -1)) / k * 127 + 128, 0, 255))
    ld = np.log2(np.maximum(d, 1e-5))
    png(s + '-depth.png', (ld - ld.min()) / max(ld.max() - ld.min(), 1e-6) * 255)
    png(s + '-interface.png', m[::2, ::2] * 255)
    print('pictures:', s + '-*.png')


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) < 2 or a[0] not in ('request', 'fetch', 'look', 'scene'):
        sys.exit(__doc__)
    if a[0] == 'request':
        sys.exit(0 if request(site(a[1]), int(a[2]) if len(a) > 2 else 5) else 1)
    if a[0] == 'fetch':
        fetch(site(a[1]), a[2] if len(a) > 2 else '.')
    if a[0] == 'look':
        look(a[1])
    if a[0] == 'scene':
        s = a[2] if len(a) > 2 else os.path.splitext(a[1])[0] + '.npz'
        save(scene(a[1]), s)
        print(s)
