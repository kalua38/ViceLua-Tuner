#!/usr/bin/env python3
"""Reads vineta.bin (GET /api/vineta): what ViceLua Tuner read from the game's list of effects.

  read_vignette.py vineta.bin            summary, log, effects that touch the vignette or the edges, and the samples
  read_vignette.py vineta.bin --row N    one effect, raw
"""
import argparse
import struct
import sys
import time

HEAD, GLOBALS, FRAME, ROW, BLOCK, TEXT, SAMPLE, ODD, KEYS = range(1, 10)
VARS = {746: 1.0, 749: 0.25, 750: 2.5, 759: -0.3, 760: 1.5, 763: 0.4, 764: 0.4, 766: 20.0, 767: 100.0, 768: 200.0, 769: 0.2,
        711: 3.0, 712: 1.0, 713: 3.0, 733: 3.0, 734: 1.0, 735: 3.0}
VALS = sorted({v for k, v in VARS.items() if k > 740})
SAMPLED = (746, 749, 750, 711, 712, 713, 733, 734, 735, 704, 705, 706)


def records(b):
    o = 0
    while o + 24 <= len(b):
        magic, kind, mark, n, row, va = struct.unpack_from("<IHHIIQ", b, o)
        if magic != 0x31425456 or o + 24 + n > len(b):
            break
        yield kind, mark, row, va, b[o + 24:o + 24 + n]
        o += 24 + n


def raw(b, va):
    for o in range(0, len(b), 32):
        t = b[o:o + 32]
        f = struct.unpack("<%df" % (len(t) // 4), t[:len(t) // 4 * 4])
        print("  %012x %s  %s" % (va + o, t.hex(" ", 4), " ".join("%.4g" % x if 1e-4 < abs(x) < 1e6 else "." for x in f)))


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("file")
    a.add_argument("--row", type=int)
    a = a.parse_args()
    r = list(records(open(a.file, "rb").read()))
    if not r or r[0][0] != HEAD:
        sys.exit("Not a vineta.bin file.")
    rows, blocks, mem, last = {}, {}, {}, []
    for kind, mark, row, va, d in r:
        if kind == ROW and mark:
            for i in range(len(d) // mark):
                rows[row + i] = (va + i * mark, d[i * mark:(i + 1) * mark])
        elif kind == BLOCK:
            for i in range(0, len(d) // 4 * 4, 4):
                mem[va + i] = d[i:i + 4]
            blocks.setdefault(row, []).append((mark, va, len(d)))
    if a.row is not None:
        if a.row not in rows:
            sys.exit("That row is not in the file.")
        va, d = rows[a.row]
        print("Effect %d, name %08x" % (a.row, struct.unpack_from("<I", d)[0]))
        raw(d, va)
        for c, bva, n in blocks.get(a.row, []):
            p = struct.unpack_from("<Q", d, c)[0]
            t = b""
            while p + len(t) in mem and len(t) < 1024:
                t += mem[p + len(t)]
            print(" what +0x%x points to:" % c)
            raw(t, p)
        return
    print("Session %d, base %x. List: %s, %d effects, %d blocks." % (
        struct.unpack_from("<I", r[0][4])[0], r[0][3], "yes" if r[0][1] else "no", len(rows), sum(map(len, blocks.values()))))
    for kind, mark, row, va, d in r:
        if kind == TEXT:
            print("  " + d.decode("utf-8", "replace"))
    # any shape: how many of the vignette's unusual values and how many of its variables lie behind each row
    scores = []
    for f, (va, d) in rows.items():
        t = d
        for c, bva, n in blocks.get(f, []):
            p = struct.unpack_from("<Q", d, c)[0]
            q = b""
            while p + len(q) in mem and len(q) < 1024:
                q += mem[p + len(q)]
            t += q
        fl = set(struct.unpack("<%df" % (len(t) // 4), t[:len(t) // 4 * 4]))
        u = set(struct.unpack("<%dH" % (len(t) // 2), t[:len(t) // 2 * 2]))
        v = sum(any(abs(x - y) < 1e-5 * abs(y) for x in fl) for y in VALS)
        k = sum(i in u for i in VARS if i > 740)
        e = sum(i in u for i in VARS if i < 740)
        scores.append((v + k + (e if e == 6 else 0), f, struct.unpack_from("<I", d)[0], v, k, e))
    print("Rows that match best (values out of %d, variables out of 11, edge variables out of 6):" % len(VALS))
    for _, f, h, v, k, e in sorted(scores, reverse=True)[:12]:
        print("  %4d  %08x  %d  %d  %d" % (f, h, v, k, e))
    for kind, how, n, va, d in r:
        if kind == KEYS:
            print("Key %d of the layer on top, %s:" % (n, "recognised (%d)" % how if how else "unconfirmed"))
            raw(d[1792:2304], va + 1792)
    m = [struct.unpack_from("<II12f", d, i) for kind, _, _, _, d in r if kind == SAMPLE for i in range(0, len(d) // 56 * 56, 56)]
    if m:
        print("Samples: %d. Time and values %s; only when something changes." % (len(m), " ".join(map(str, SAMPLED))))
        for x in m:
            v = [round(y, 2) for y in x[2:]]
            if v != last:
                print("  %s  %s" % (time.strftime("%H:%M:%S", time.localtime(x[0])), " ".join("%.2f" % y for y in v)))
            last = v


if __name__ == "__main__":
    main()
