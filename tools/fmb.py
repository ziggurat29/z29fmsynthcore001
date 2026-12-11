"""Our own .fmb instrument banks (FMBK, fw/core/fmmidi/fm_bank.h) as bytes:
the constants the firmware headers fix, the one reader and the one writer.

    import fmb
    version, flags, chip, entries = fmb.parse_fmb(open('b.fmb', 'rb').read())
    open('c.fmb', 'wb').write(fmb.build_fmb(flags, chip, entries))

An entry is a tuple (percussion?, index, patch bytes, transpose, fixed note,
entry flags). The patch bytes are 11 in SBI order (fm_patch.h), or 22 for a
4-op entry (operators 1-2 then 3-4); index is the GM program for a melodic
entry and the GM drum note for a percussion one; the entry flags byte holds
FM_INSTR_*. build_fmb takes a 5-tuple too, with the flags byte 0, which is
what a bank learned from a capture has (tools/learn_bank.py).

build_fmb writes the fixed note byte as it is given. fm_bank.c masks bit 7 off
on load, so a caller whose fixed note can run past 0x7F (a WOPL percussion key
is a whole byte) masks it itself and says so -- see tools/wopl_fmb.py.

This module knows nothing of patch contents beyond needs_opl3, and nothing of
WOPL: tools/learn_bank.py learns banks and writes them, tools/wopl_fmb.py
converts them to and from WOPL, and both go through here.
"""
import struct

# fm_bank.h
FMB_MAGIC = b'FMBK'
FMB_HDR = 8			# v1 header
FMB_HDR2 = 12			# v2 header
FMB_ENTRY = 16			# 2-op entry
FMB_ENTRY4 = 27			# 4-op entry
F_MELODIC_DRUMS = 0x01		# header flags: channel 10 plays bank percussion
K_PERC, K_4OP = 0x01, 0x02	# entry kind bits
CHIP_OPL2 = 0			# header chip byte
CHIP_OPL3 = 2
# fm_patch.h / fm_synth.h
PATCH_BYTES = 11
FM_P_FBCNT = 10
PAN_BITS = 0x30
FM_INSTR_CARRIER_LEVEL = 0x01	# level on the carrier alone, as game drivers do
FM_INSTR_4OP = 0x02		# the loader sets this one itself, from the entry kind
PERC_FIRST = 35
PERC_COUNT = 47
FM_BANK_MAX = 128 + PERC_COUNT		# instruments in a bank, at most (fm_bank.h)
# the entry pool (FM_BANK_SLOTS_MAX, fm_synth.h), a 4-op instrument taking two
# entries: the core's OPL3 default holds any bank; a build may set it to
# FM_BANK_MAX instead (the RAM-short boards do), and an OPL2-only one has that
FM_BANK_SLOTS_OPL3 = 2 * FM_BANK_MAX
FM_BANK_SLOTS_SMALL = FM_BANK_MAX
EXT = '.fmb'
DEFAULT_NAME = 'default.fmb'


def song_paths(song):
    """The two banks a song asks for, in the order the board tries them: its
    own beside it, then its folder's default.

    The rule is fm_bank_song_path's (fw/core/fmmidi/fm_bank.c), so that this
    agrees with the board's own player (fw/app/midi_cmds.c) and with
    host/mid_render's --bank auto: only a .mid extension gives way, and any
    other name keeps all of itself and just gains the suffix, so 'Song.midi'
    asks for 'Song.midi.fmb'. Separators are counted either way and the
    original one is kept, since neither can occur inside a FAT name -- which
    also lets the same table hold both languages to the same answers
    (tests/test_synth.c test_bank_path, tests/test_midi_send.py).

    Pure string work: it says what to look for, not what is there."""
    d = max(song.rfind('/'), song.rfind('\\')) + 1
    name = song[d:]
    k = len(name) - 4 if len(name) > 4 and name[-4:].lower() == '.mid' else len(name)
    return song[:d + k] + EXT, song[:d] + DEFAULT_NAME


def needs_opl3(r):
    """patch bytes only an OPL3 plays: 4-op, waveforms 4-7, pan bits"""
    return len(r) > PATCH_BYTES or r[8] > 3 or r[9] > 3 or r[FM_P_FBCNT] & PAN_BITS


def parse_fmb(data):
    """an .fmb image -> (version, flags, chip, [(perc, index, patch bytes (11,
    or 22 for a 4-op entry), transpose, fixed note, entry flags)])"""
    if len(data) < FMB_HDR or data[:4] != FMB_MAGIC:
        raise ValueError('not an .fmb bank (bad magic)')
    version, flags = data[4], data[5]
    count = struct.unpack_from('<H', data, 6)[0]
    if version == 1:
        chip, at = CHIP_OPL2, FMB_HDR
    elif version == 2 and len(data) >= FMB_HDR2:
        chip, at = data[8], FMB_HDR2
    else:
        raise ValueError(f'.fmb version {version}: this code knows 1 and 2')
    es = []
    for _ in range(count):
        if at >= len(data):
            raise ValueError('.fmb truncated: fewer entries than the header says')
        kind = data[at]
        if kind & ~(K_PERC | K_4OP):
            raise ValueError(f'.fmb entry kind {kind:#04x} unknown')
        elen = FMB_ENTRY4 if kind & K_4OP else FMB_ENTRY
        if len(data) - at < elen:
            raise ValueError('.fmb truncated inside an entry')
        e = data[at:at + elen]
        at += elen
        r = bytes(e[2:elen - 3])
        es.append((bool(kind & K_PERC), e[1],
                   r, struct.unpack_from('b', e, elen - 3)[0], e[elen - 2], e[elen - 1]))
    return version, flags, chip, es


def build_fmb(flags, chip, entries):
    """[(perc, index, patch bytes, transpose, fixed[, entry flags])] -> an .fmb
    image: v1 for an OPL2 bank, v2 with the chip byte for an OPL3 one, entries
    melodic first then percussion, by index"""
    es = sorted(entries, key=lambda e: (e[0], e[1]))
    out = [FMB_MAGIC, bytes((2 if chip != CHIP_OPL2 else 1, flags)), struct.pack('<H', len(es))]
    if chip != CHIP_OPL2:
        out.append(bytes((chip, 0, 0, 0)))
    for e in es:
        perc, idx, r, tr, fixed = e[:5]
        eflags = e[5] if len(e) > 5 else 0
        kind = (K_PERC if perc else 0) | (K_4OP if len(r) > PATCH_BYTES else 0)
        out.append(bytes((kind, idx)) + r + struct.pack('<bBB', tr, fixed, eflags))
    return b''.join(out)
