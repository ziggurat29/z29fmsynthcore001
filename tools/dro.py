"""DOSBox .DRO v2 captures (DBRAWOPL), one reader and one writer.

    import dro
    hw, len_ms, evs = dro.read_dro(path)
    pairs, nregs, opl3 = dro.write_dro(path, evs, len_ms)

An event is a (ms, bank, reg, val) tuple: milliseconds from the start of the
capture, which register bank the write addresses (0 or 1, so an OPL3 capture
keeps its second bank), and the register write itself. write_dro wants them
relative to 0 and in time order, and builds the codemap and the delay pairs
itself; the hardware byte it writes follows what the events actually use
rather than what the capture they came from claimed.

Only v2.0 is read, and only uncompressed and interleaved, which is what DOSBox
and DOSBox-X write.

This module knows nothing about what the writes mean: cutting a span out of a
capture is tools/dro_split.py, streaming one at the board is
tools/dro_serial.py, and both come through here.
"""
import struct


def read_dro(path):
    d = open(path, "rb").read()
    if d[:8] != b"DBRAWOPL":
        raise SystemExit("%s: not a DRO" % path)
    if struct.unpack_from("<HH", d, 8) != (2, 0):
        raise SystemExit("%s: only DRO v2.0 is supported" % path)
    npairs, lenms = struct.unpack_from("<II", d, 12)
    hw, fmt, comp, sdc, ldc, cmlen = struct.unpack_from("<BBBBBB", d, 20)
    if fmt or comp:
        raise SystemExit("%s: compressed or non-interleaved" % path)
    cm = d[26:26 + cmlen]
    body = d[26 + cmlen:]
    evs = []
    t = 0
    for i in range(min(npairs, len(body) // 2)):
        c, v = body[2 * i], body[2 * i + 1]
        if c == sdc:
            t += v + 1
        elif c == ldc:
            t += (v + 1) << 8
        else:
            idx = c & 0x7F
            if idx < cmlen:
                evs.append((t, 1 if (c & 0x80) else 0, cm[idx], v))
    return hw, lenms, evs


def write_dro(path, evs, len_ms):
    """evs: (ms, bank, reg, val), already relative to 0 and sorted"""
    code_of = {}
    codemap = []
    for _t, _b, r, _v in evs:
        if r not in code_of:
            code_of[r] = len(codemap)
            codemap.append(r)
    if len(codemap) > 126:
        raise SystemExit("more than 126 distinct registers")
    SHORT, LONG = 126, 127
    body = bytearray()
    pairs = 0
    t = 0

    def delay(ms):
        nonlocal pairs
        while ms >= 256:
            hi = min(ms >> 8, 256)
            body.extend((LONG, hi - 1))
            pairs += 1
            ms -= hi << 8
        if ms:
            body.extend((SHORT, ms - 1))
            pairs += 1

    opl3 = False
    for ms, bank, r, v in evs:
        delay(ms - t)
        t = ms
        body.extend((code_of[r] | (0x80 if bank else 0), v))
        pairs += 1
        if bank:
            opl3 = True
    delay(max(len_ms - t, 0))

    out = bytearray(b"DBRAWOPL")
    out += struct.pack("<HHII", 2, 0, pairs, len_ms)
    out += bytes((2 if opl3 else 0, 0, 0, SHORT, LONG, len(codemap)))
    out += bytes(codemap)
    out += body
    with open(path, "wb") as f:
        f.write(out)
    return pairs, len(codemap), opl3
