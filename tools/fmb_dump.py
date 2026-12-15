"""Dump an .fmb instrument bank (FMBK, fw/core/fmmidi/fm_bank.h) as text.

    python tools/fmb_dump.py BANK.fmb [--brief] [--raw]
                             [-p|--program LIST] [-d|--drum LIST]

The header first: version, chip, the melodic-drums flag (what channel 10
plays), the entry counts, and the pool entries the bank takes as the loader
counts them (a 4-op instrument takes two) against the pools the boards build
(FM_BANK_SLOTS_MAX: 350 on the F411, 175 on the F401 / F103). Then every
instrument with each operator's fields decoded, then the warnings: what the
loader or the synth will mask, ignore or refuse.

    --brief       one line per instrument instead of the operator tables
    --raw         also the patch bytes in hex, as they sit in the file
    -p LIST       only these programs (0..127, the program-change value; the
                  GM number printed beside each is that + 1)
    -d LIST       only these drum notes (35..81)
    LIST          numbers and ranges, e.g. 0-7,30,32; or 'all'

-p and -d narrow the listing only: the header and warnings cover the whole
bank. Given -p alone no drums are listed, and the other way round.

What it says is the loader's and the synth's view, not just the bytes: a
repeated program or drum note is shown as the one that wins (the later entry,
fm_bank.c put_entry), an OPL2 bank's pan bits and waveforms 4-7 as the loader
masks them, the 4-op algorithm and its carriers as fm_opl.c plays them, and
in a rhythm-mode bank each drum note's rhythm drum and the operators it uses
(fm_synth.c drum_patch). The file is read through tools/fmb.py, the same
reader tools/wopl_fmb.py and tools/learn_bank.py use.
"""
import argparse
import os
import sys

import fmb
import wopl
import wopl_fmb

# fm_bank.h
FMB_KIND_LEN = {False: fmb.FMB_ENTRY, True: fmb.FMB_ENTRY4}
# fm_synth.h FM_INSTR_*
FLAG_NAMES = ((fmb.FM_INSTR_CARRIER_LEVEL, 'carrier-level'), (fmb.FM_INSTR_4OP, '4op(ignored)'))
# the boards' pools (fw/boards/*/board.mk FM_BANK_SLOTS_MAX)
BOARD_POOLS = (('F411', fmb.FM_BANK_SLOTS_OPL3), ('F401 / F103', fmb.FM_BANK_SLOTS_SMALL))

# 0x20 bits 3:0 -> frequency multiplier (OPL2/OPL3 data sheet)
MULT = ('0.5', '1', '2', '3', '4', '5', '6', '7', '8', '9', '10', '10', '12', '12', '15', '15')
# 0x40 bits 7:6 -> key-scale level, dB per octave (1 and 2 are not in order:
# fm_opl.c s_ksl_shift)
KSL = ('0', '3', '1.5', '6')
# 0xE0 -> waveform (4-7 OPL3 only)
WAVE = ('sine', 'half-sine', 'abs-sine', 'pulse-sine', 'alt-sine', 'camel-sine', 'square',
        'log-saw')
# 4-op algorithm = (first channel's CNT << 1) | second's; which of op 1..4
# reach the output (bit 0 = op 1), as fm_opl.c s_4op_heard
ALG4 = (('FM-FM', '1>2>3>4', 0x8), ('FM-AM', '(1>2) + (3>4)', 0xA),
        ('AM-FM', '1 + (2>3>4)', 0x9), ('AM-AM', '1 + (2>3) + 4', 0xD))
RHYTHM = {wopl.RM_BASS_DRUM: 'bass drum', wopl.RM_SNARE: 'snare', wopl.RM_TOM_TOM: 'tom',
          wopl.RM_CYMBAL: 'cymbal', wopl.RM_HI_HAT: 'hi-hat'}

GM_PROGRAMS = (
    'Acoustic Grand Piano', 'Bright Acoustic Piano', 'Electric Grand Piano', 'Honky-tonk Piano',
    'Electric Piano 1', 'Electric Piano 2', 'Harpsichord', 'Clavinet',
    'Celesta', 'Glockenspiel', 'Music Box', 'Vibraphone',
    'Marimba', 'Xylophone', 'Tubular Bells', 'Dulcimer',
    'Drawbar Organ', 'Percussive Organ', 'Rock Organ', 'Church Organ',
    'Reed Organ', 'Accordion', 'Harmonica', 'Tango Accordion',
    'Acoustic Guitar (nylon)', 'Acoustic Guitar (steel)', 'Electric Guitar (jazz)',
    'Electric Guitar (clean)', 'Electric Guitar (muted)', 'Overdriven Guitar',
    'Distortion Guitar', 'Guitar Harmonics',
    'Acoustic Bass', 'Electric Bass (finger)', 'Electric Bass (pick)', 'Fretless Bass',
    'Slap Bass 1', 'Slap Bass 2', 'Synth Bass 1', 'Synth Bass 2',
    'Violin', 'Viola', 'Cello', 'Contrabass',
    'Tremolo Strings', 'Pizzicato Strings', 'Orchestral Harp', 'Timpani',
    'String Ensemble 1', 'String Ensemble 2', 'Synth Strings 1', 'Synth Strings 2',
    'Choir Aahs', 'Voice Oohs', 'Synth Voice', 'Orchestra Hit',
    'Trumpet', 'Trombone', 'Tuba', 'Muted Trumpet',
    'French Horn', 'Brass Section', 'Synth Brass 1', 'Synth Brass 2',
    'Soprano Sax', 'Alto Sax', 'Tenor Sax', 'Baritone Sax',
    'Oboe', 'English Horn', 'Bassoon', 'Clarinet',
    'Piccolo', 'Flute', 'Recorder', 'Pan Flute',
    'Blown Bottle', 'Shakuhachi', 'Whistle', 'Ocarina',
    'Lead 1 (square)', 'Lead 2 (sawtooth)', 'Lead 3 (calliope)', 'Lead 4 (chiff)',
    'Lead 5 (charang)', 'Lead 6 (voice)', 'Lead 7 (fifths)', 'Lead 8 (bass + lead)',
    'Pad 1 (new age)', 'Pad 2 (warm)', 'Pad 3 (polysynth)', 'Pad 4 (choir)',
    'Pad 5 (bowed)', 'Pad 6 (metallic)', 'Pad 7 (halo)', 'Pad 8 (sweep)',
    'FX 1 (rain)', 'FX 2 (soundtrack)', 'FX 3 (crystal)', 'FX 4 (atmosphere)',
    'FX 5 (brightness)', 'FX 6 (goblins)', 'FX 7 (echoes)', 'FX 8 (sci-fi)',
    'Sitar', 'Banjo', 'Shamisen', 'Koto',
    'Kalimba', 'Bagpipe', 'Fiddle', 'Shanai',
    'Tinkle Bell', 'Agogo', 'Steel Drums', 'Woodblock',
    'Taiko Drum', 'Melodic Tom', 'Synth Drum', 'Reverse Cymbal',
    'Guitar Fret Noise', 'Breath Noise', 'Seashore', 'Bird Tweet',
    'Telephone Ring', 'Helicopter', 'Applause', 'Gunshot',
)
GM_DRUMS = (	# notes 35..81
    'Acoustic Bass Drum', 'Bass Drum 1', 'Side Stick', 'Acoustic Snare',
    'Hand Clap', 'Electric Snare', 'Low Floor Tom', 'Closed Hi-Hat',
    'High Floor Tom', 'Pedal Hi-Hat', 'Low Tom', 'Open Hi-Hat',
    'Low-Mid Tom', 'Hi-Mid Tom', 'Crash Cymbal 1', 'High Tom',
    'Ride Cymbal 1', 'Chinese Cymbal', 'Ride Bell', 'Tambourine',
    'Splash Cymbal', 'Cowbell', 'Crash Cymbal 2', 'Vibraslap',
    'Ride Cymbal 2', 'Hi Bongo', 'Low Bongo', 'Mute Hi Conga',
    'Open Hi Conga', 'Low Conga', 'High Timbale', 'Low Timbale',
    'High Agogo', 'Low Agogo', 'Cabasa', 'Maracas',
    'Short Whistle', 'Long Whistle', 'Short Guiro', 'Long Guiro',
    'Claves', 'Hi Wood Block', 'Low Wood Block', 'Mute Cuica',
    'Open Cuica', 'Mute Triangle', 'Open Triangle',
)
assert len(GM_PROGRAMS) == 128 and len(GM_DRUMS) == fmb.PERC_COUNT

NOTE_NAMES = ('C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B')


def note_name(n):
    """MIDI note -> e.g. 'C4' (60), the octave numbering where middle C is 4"""
    return f'{NOTE_NAMES[n % 12]}{n // 12 - 1}'


def instr_name(perc, index):
    if perc:
        k = index - fmb.PERC_FIRST
        return GM_DRUMS[k] if 0 <= k < fmb.PERC_COUNT else '(not a GM drum note)'
    return GM_PROGRAMS[index] if index < 128 else '(not a GM program)'


def instr_label(perc, index):
    if perc:
        return f'drum {index:3d} {instr_name(perc, index)}'
    return f'prog {index:3d} (GM {index + 1:3d}) {instr_name(perc, index)}'


def parse_list(s, lo, hi):
    """'0-7,30' -> {0..7, 30}; 'all' -> lo..hi; ValueError on anything outside"""
    if s == 'all':
        return set(range(lo, hi + 1))
    out = set()
    for part in s.split(','):
        a, _, b = part.strip().partition('-')
        a = int(a)
        b = int(b) if b else a
        if not (lo <= a <= b <= hi):
            raise ValueError(f'{part!r} is not within {lo}..{hi}')
        out.update(range(a, b + 1))
    return out


def load(data):
    """the bank as the loader sees it: (version, flags, chip, nbytes used,
    {(perc, index): entry}, pool entries used, [warnings]). Raises ValueError
    for what fm_bank_load refuses outright (parse_fmb's checks, a bad index).
    Entries are fmb.parse_fmb's tuples with the patch and fixed note masked as
    fm_bank.c put_entry stores them, plus the raw tuple and the file position:
    (perc, index, patch, transpose, fixed, flags, raw entry, position)."""
    version, flags, chip, es = fmb.parse_fmb(data)
    opl3 = chip == fmb.CHIP_OPL3
    warn = []
    at = fmb.FMB_HDR2 if version == 2 else fmb.FMB_HDR
    if chip not in (fmb.CHIP_OPL2, fmb.CHIP_OPL3):
        raise ValueError(f'chip byte {chip} unknown (FM_BANK_E_CHIP)')
    live, size, used = {}, {}, 0
    for pos, e in enumerate(es):
        perc, index, r, transpose, fixed, eflags = e
        four = len(r) > fmb.PATCH_BYTES
        at += FMB_KIND_LEN[four]
        if four and not opl3:	# fm_bank_entry_len: no 4-op entry in an OPL2 bank
            raise ValueError(f'entry {pos}: a 4-op entry in an OPL2 bank (FM_BANK_E_ENTRY)')
        if (perc and not fmb.PERC_FIRST <= index < fmb.PERC_FIRST + fmb.PERC_COUNT) or \
                (not perc and index >= 128):
            raise ValueError(f'entry {pos}: {"drum note" if perc else "program"} {index} '
                             'is out of range (FM_BANK_E_ENTRY)')
        key = (perc, index)
        need = 2 if four else 1
        if key in live:
            warn.append(f'{instr_label(perc, index)}: entry {pos} replaces entry {live[key][7]}'
                        + ('' if size[key] == need else
                           f' at another size: its {size[key]} pool entr'
                           f'{"y stays" if size[key] == 1 else "ies stay"} allocated, unused'))
        # put_entry: a repeat of the same size reuses its slots, else fresh ones
        if key not in live or size[key] != need:
            used += need
        size[key] = need
        m = bytearray(r)
        if not opl3:	# put_patch: an OPL2 bank loses what only OPL3 has
            for i in range(0, len(m), fmb.PATCH_BYTES):
                m[i + fmb.FM_P_FBCNT] &= 0x0F
                m[i + 8] &= 0x03
                m[i + 9] &= 0x03
            if bytes(m) != bytes(r):
                warn.append(f'{instr_label(perc, index)}: OPL2 bank, the loader masks its '
                            'OPL3-only bits (pan, waveforms 4-7)')
        if fixed & 0x80:
            warn.append(f'{instr_label(perc, index)}: fixed note byte {fixed:#04x}, bit 7 '
                        f'masked off on load -> {fixed & 0x7F}')
        if eflags & ~(fmb.FM_INSTR_CARRIER_LEVEL | fmb.FM_INSTR_4OP):
            warn.append(f'{instr_label(perc, index)}: entry flags {eflags:#04x} has bits '
                        'nothing reads')
        if four:
            r34 = r[fmb.PATCH_BYTES:]
            if r34[fmb.FM_P_FBCNT] & fmb.PAN_BITS:
                warn.append(f'{instr_label(perc, index)}: operators 3-4 carry pan bits; '
                            'a 4-op pair takes its pan from operators 1-2 only')
            if r34[fmb.FM_P_FBCNT] & 0x0E:
                warn.append(f'{instr_label(perc, index)}: operators 3-4 carry feedback '
                            f'{(r34[fmb.FM_P_FBCNT] >> 1) & 7}; 4-op feedback is operator 1\'s only')
        live[key] = (perc, index, bytes(m), transpose, fixed & 0x7F, eflags, e, pos)
    if at < len(data):
        warn.append(f'{len(data) - at} byte(s) after the last entry, ignored')
    if not (flags & fmb.F_MELODIC_DRUMS):
        for (perc, index), v in sorted(live.items()):
            if perc and wopl_fmb.perc_rhythm(index) == wopl.RM_NONE:
                warn.append(f'{instr_label(perc, index)}: rhythm-mode bank, and this note has '
                            'no rhythm drum: it plays nothing')
    if flags & ~fmb.F_MELODIC_DRUMS:
        warn.append(f'header flags {flags:#04x} has bits nothing reads')
    return version, flags, chip, at, live, used, warn


def pan_text(c0):
    p = c0 & fmb.PAN_BITS
    return {0: 'CC10', 0x10: 'left', 0x20: 'right', 0x30: 'centre'}[p]


def rhythm_of(flags, perc, index):
    """the rhythm drum a percussion entry plays in a rhythm-mode bank, or None"""
    if not perc or flags & fmb.F_MELODIC_DRUMS:
        return None
    return wopl_fmb.perc_rhythm(index)


def describe(chip, flags, v):
    """(headline facts, [(op number, role, byte offset in patch)])"""
    perc, index, r, transpose, fixed, eflags, _, _ = v
    four = len(r) > fmb.PATCH_BYTES
    opl3 = chip == fmb.CHIP_OPL3
    facts = []
    rd = rhythm_of(flags, perc, index)
    if four:
        a = ((r[fmb.FM_P_FBCNT] & 1) << 1) | (r[fmb.PATCH_BYTES + fmb.FM_P_FBCNT] & 1)
        name, shape, heard = ALG4[a]
        facts.append(f'4-op {name} {shape}')
        roles = [('car' if heard >> j & 1 else 'mod') for j in range(4)]
    else:
        add = r[fmb.FM_P_FBCNT] & 1
        facts.append('2-op ' + ('AM 1 + 2' if add else 'FM 1>2'))
        roles = ['car' if add else 'mod', 'car']
    if rd is not None:
        if rd == wopl.RM_NONE:
            facts.append('rhythm mode: no drum, silent')
            roles = ['-'] * len(roles)
        elif rd == wopl.RM_BASS_DRUM:
            facts.append('rhythm mode: bass drum, operators 1-2')
            roles = roles[:2] + ['-'] * (len(roles) - 2)
        else:
            facts.append(f'rhythm mode: {RHYTHM[rd]}, operator 1 only')
            roles = ['slot'] + ['-'] * (len(roles) - 1)
    facts.append(f'feedback {(r[fmb.FM_P_FBCNT] >> 1) & 7}')
    if opl3:
        facts.append(f'pan {pan_text(r[fmb.FM_P_FBCNT])}')
    facts.append(f'transpose {transpose:+d}')
    facts.append(f'fixed {note_name(fixed)} ({fixed})' if fixed else 'fixed -')
    fl = [n for b, n in FLAG_NAMES if eflags & b]
    if fl:
        facts.append(' '.join(fl))
    ops = []
    for j in range(4 if four else 2):
        ops.append((j + 1, roles[j], (j // 2) * fmb.PATCH_BYTES, j & 1))
    return facts, ops


def op_row(r, base, k, role):
    char, ksltl = r[base + 0 + k], r[base + 2 + k]
    ardr, slrr, wave = r[base + 4 + k], r[base + 6 + k], r[base + 8 + k]
    tl = ksltl & 0x3F
    bits = ''.join(c if char & b else '.' for c, b in (('T', 0x80), ('V', 0x40), ('S', 0x20), ('K', 0x10)))
    w = wave & 7
    return (f'{role:>4} {MULT[char & 15]:>4} {ardr >> 4:3d} {ardr & 15:3d} {slrr >> 4:3d} '
            f'{slrr & 15:3d}  {tl:2d} {tl * 0.75:6.2f}  {KSL[ksltl >> 6]:>3}  '
            f'{w} {WAVE[w]:<10}  {bits}')


OP_HEAD = ('  op role mult  AR  DR  SL  RR  TL  -dB    KSL  wave          TVSK')
OP_KEY = ('  TVSK: tremolo (AM), vibrato, sustain (EG type), key-scale rate; KSL in dB/oct;'
          '\n  role: car = heard, mod = modulates the next, slot = the rhythm drum\'s one'
          ' operator, - = unused')


def dump(path, data, brief=False, raw=False, progs=None, drums=None, out=print):
    version, flags, chip, nbytes, live, used, warn = load(data)
    opl3 = chip == fmb.CHIP_OPL3
    n4 = sum(len(v[2]) > fmb.PATCH_BYTES for v in live.values())
    nmel = sum(not k[0] for k in live)
    nperc = len(live) - nmel
    out(f'{path}: FMBK v{version}, {"OPL3" if opl3 else "OPL2"} bank, {len(data)} bytes')
    out('  channel 10: ' + ('the bank\'s percussion on melodic voices (melodic-drums flag)'
                            if flags & fmb.F_MELODIC_DRUMS else
                            'OPL rhythm mode (percussion entries are rhythm-mode drum patches)'))
    out(f'  {nmel} programs, {nperc} drum notes; {n4} 4-op, {len(live) - n4} 2-op')
    fits = ', '.join(f'{"fits" if used <= cap else "REFUSED"} on the {b} ({cap})'
                     for b, cap in BOARD_POOLS)
    out(f'  pool: {used} entries -- {fits}')
    if opl3:
        out('  an OPL2-only build (FM_OPL3=0) refuses it: it is an OPL3 bank')

    def wanted(k):
        """no filter: everything; else only what a filter names (-p alone lists no drums)"""
        if progs is None and drums is None:
            return True
        sel = drums if k[0] else progs
        return sel is not None and k[1] in sel

    keys = [k for k in sorted(live) if wanted(k)]
    if not brief and keys:
        out('')
        out(OP_KEY)
    for k in keys:
        v = live[k]
        facts, ops = describe(chip, flags, v)
        if brief:
            out(f'{instr_label(k[0], k[1]):<52} ' + ', '.join(facts))
            continue
        out('')
        out(instr_label(k[0], k[1]))
        out('  ' + ', '.join(facts))
        if raw:
            r = v[6][2]
            out('  raw: ' + ' '.join(f'{b:02x}' for b in r[:fmb.PATCH_BYTES])
                + (' | ' + ' '.join(f'{b:02x}' for b in r[fmb.PATCH_BYTES:]) if len(r) > fmb.PATCH_BYTES else ''))
        out(OP_HEAD)
        for j, role, base, kk in ops:
            out(f'  {j:2d} ' + op_row(v[2], base, kk, role))
    if warn:
        out('')
        out(f'{len(warn)} warning(s):')
        for w in warn:
            out('  ' + w)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('bank', metavar='BANK.fmb')
    ap.add_argument('--brief', action='store_true', help='one line per instrument')
    ap.add_argument('--raw', action='store_true', help='also the patch bytes in hex')
    ap.add_argument('-p', '--program', metavar='LIST', help='only these programs (0..127)')
    ap.add_argument('-d', '--drum', metavar='LIST', help='only these drum notes (35..81)')
    a = ap.parse_args(argv)
    try:
        progs = parse_list(a.program, 0, 127) if a.program else None
        drums = (parse_list(a.drum, fmb.PERC_FIRST, fmb.PERC_FIRST + fmb.PERC_COUNT - 1)
                 if a.drum else None)
        with open(a.bank, 'rb') as f:
            data = f.read()
        dump(os.path.basename(a.bank), data, a.brief, a.raw, progs, drums)
    except (OSError, ValueError) as e:
        sys.exit(f'{a.bank}: {e}')


if __name__ == '__main__':
    main()
