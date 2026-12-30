#!/usr/bin/env python3
"""Lee vineta.bin (GET /api/vineta): lo que ViceLua Tuner leyó de la lista de efectos del juego.

  lee_vineta.py vineta.bin             resumen, registro, efectos que tocan la viñeta o los bordes, y las muestras
  lee_vineta.py vineta.bin --fila N    un efecto, en crudo
"""
import argparse
import struct
import sys
import time

HEAD, GLOBALS, FRAME, ROW, BLOCK, TEXT, SAMPLE, ODD, KEYS = range(1, 10)
VARS = {746: 1.0, 749: 0.25, 750: 2.5, 759: -0.3, 760: 1.5, 763: 0.4, 764: 0.4, 766: 20.0, 767: 100.0, 768: 200.0, 769: 0.2,
        711: 3.0, 712: 1.0, 713: 3.0, 733: 3.0, 734: 1.0, 735: 3.0}
VALS = sorted({v for k, v in VARS.items() if k > 740})
MUESTRA = (746, 749, 750, 711, 712, 713, 733, 734, 735, 704, 705, 706)


def registros(b):
    o = 0
    while o + 24 <= len(b):
        magic, tipo, marca, n, fila, va = struct.unpack_from("<IHHIIQ", b, o)
        if magic != 0x31425456 or o + 24 + n > len(b):
            break
        yield tipo, marca, fila, va, b[o + 24:o + 24 + n]
        o += 24 + n


def crudo(b, va):
    for o in range(0, len(b), 32):
        t = b[o:o + 32]
        f = struct.unpack("<%df" % (len(t) // 4), t[:len(t) // 4 * 4])
        print("  %012x %s  %s" % (va + o, t.hex(" ", 4), " ".join("%.4g" % x if 1e-4 < abs(x) < 1e6 else "." for x in f)))


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("archivo")
    a.add_argument("--fila", type=int)
    a = a.parse_args()
    r = list(registros(open(a.archivo, "rb").read()))
    if not r or r[0][0] != HEAD:
        sys.exit("No es un vineta.bin.")
    filas, bloques, mapa, ultimo = {}, {}, {}, []
    for tipo, marca, fila, va, d in r:
        if tipo == ROW and marca:
            for i in range(len(d) // marca):
                filas[fila + i] = (va + i * marca, d[i * marca:(i + 1) * marca])
        elif tipo == BLOCK:
            for i in range(0, len(d) // 4 * 4, 4):
                mapa[va + i] = d[i:i + 4]
            bloques.setdefault(fila, []).append((marca, va, len(d)))
    if a.fila is not None:
        if a.fila not in filas:
            sys.exit("Esa fila no está en el archivo.")
        va, d = filas[a.fila]
        print("Efecto %d, nombre %08x" % (a.fila, struct.unpack_from("<I", d)[0]))
        crudo(d, va)
        for c, bva, n in bloques.get(a.fila, []):
            p = struct.unpack_from("<Q", d, c)[0]
            t = b""
            while p + len(t) in mapa and len(t) < 1024:
                t += mapa[p + len(t)]
            print(" lo que apunta +0x%x:" % c)
            crudo(t, p)
        return
    print("Partida %d, base %x. Lista: %s, %d efectos, %d bloques." % (
        struct.unpack_from("<I", r[0][4])[0], r[0][3], "sí" if r[0][1] else "no", len(filas), sum(map(len, bloques.values()))))
    for tipo, marca, fila, va, d in r:
        if tipo == TEXT:
            print("  " + d.decode("utf-8", "replace"))
    # cualquier forma: cuántos de los valores raros de la viñeta y cuántas de sus variables hay detrás de cada fila
    puntos = []
    for f, (va, d) in filas.items():
        t = d
        for c, bva, n in bloques.get(f, []):
            p = struct.unpack_from("<Q", d, c)[0]
            q = b""
            while p + len(q) in mapa and len(q) < 1024:
                q += mapa[p + len(q)]
            t += q
        fl = set(struct.unpack("<%df" % (len(t) // 4), t[:len(t) // 4 * 4]))
        u = set(struct.unpack("<%dH" % (len(t) // 2), t[:len(t) // 2 * 2]))
        v = sum(any(abs(x - y) < 1e-5 * abs(y) for x in fl) for y in VALS)
        k = sum(i in u for i in VARS if i > 740)
        e = sum(i in u for i in VARS if i < 740)
        puntos.append((v + k + (e if e == 6 else 0), f, struct.unpack_from("<I", d)[0], v, k, e))
    print("Filas que más se parecen (valores de %d, variables de 11, variables de los bordes de 6):" % len(VALS))
    for _, f, h, v, k, e in sorted(puntos, reverse=True)[:12]:
        print("  %4d  %08x  %d  %d  %d" % (f, h, v, k, e))
    for tipo, como, n, va, d in r:
        if tipo == KEYS:
            print("Clave %d de la capa de encima, %s:" % (n, "reconocida (%d)" % como if como else "sin confirmar"))
            crudo(d[1792:2304], va + 1792)
    m = [struct.unpack_from("<II12f", d, i) for tipo, _, _, _, d in r if tipo == SAMPLE for i in range(0, len(d) // 56 * 56, 56)]
    if m:
        print("Muestras: %d. Hora y valores %s; solo cuando algo cambia." % (len(m), " ".join(map(str, MUESTRA))))
        for x in m:
            v = [round(y, 2) for y in x[2:]]
            if v != ultimo:
                print("  %s  %s" % (time.strftime("%H:%M:%S", time.localtime(x[0])), " ".join("%.2f" % y for y in v)))
            ultimo = v


if __name__ == "__main__":
    main()
