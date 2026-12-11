"""WOPL banks (OPL3BankEditor / libADLMIDI) and our own .fmb banks (FMBK,
fw/core/fmmidi/fm_bank.h), both ways, plus a lint of what the board will
honour.

    python tools/wopl_fmb.py to-fmb IN.wopl OUT.fmb [--chip=opl2|opl3]
                             [--ref=ORIG.fmb] [--melodic-bank=N] [--perc-bank=N]
    python tools/wopl_fmb.py to-wopl IN.fmb OUT.wopl [--name=NAME]
    python tools/wopl_fmb.py check IN.wopl

to-fmb takes one melodic and one percussion WOPL bank (0 by default: a WOPL
file can hold many, the board plays one) and writes the .fmb the board loads.
Blank instruments (WOPL mode bit 0x04) are left out, so are percussion slots
outside GM 35..81 (FM_PERC_FIRST / FM_PERC_COUNT), which dense banks fill
right across the keyboard. A true 4-op instrument becomes a 27-byte 4-op
entry; a pseudo-4op one (two detuned 2-op voices in unison) loses its second
voice, which we have no way to play, and becomes a plain 2-op entry of voice
1. The .fmb's melodic-drums flag is derived unless --ref gives it: channel 10
plays the bank's percussion instruments unless some percussion instrument
asks for an OPL rhythm-mode drum (a bank with no percussion leaves the flag
clear). The chip byte comes from --chip, else from --ref, else from
whether any patch needs an OPL3 at all (fmb.needs_opl3); an OPL2 bank
has no 4-op entry to put a 4-op instrument in (fm_bank_entry_len), so
--chip=opl2 on a bank that has one is refused rather than quietly flattened.

Four things of ours have nowhere to live in a WOPL file, and without --ref
each is a guess:

  * the header chip byte -- inferred from the patches (above)
  * the header melodic-drums flag -- derived from the rhythm drums the
    percussion instruments ask for (below), which cannot tell a rhythm-mode
    bank whose drum notes have no rhythm drum of their own from a
    melodic-drums one
  * the 0x30 pan bits of a patch's 0xC0 byte -- WOPL has no pan field of its
    own, so they only survive while nothing rewrites that byte
  * the per-entry FM_INSTR_* flags byte -- left 0; FM_INSTR_CARRIER_LEVEL is
    the one that matters, the banks learned from game captures use it to put
    velocity on the carrier alone

--ref=ORIG.fmb puts all four back from an .fmb this bank came from (the two
header bytes as they stand, the per-entry ones matched by kind and index), so
.fmb -> .wopl -> .fmb (round-tripping a bank through OPL3BankEditor) is
exact. FM_INSTR_4OP is masked out of the flags byte it restores: the loader
derives that one from the entry kind itself.

to-wopl goes the other way: a 1-melodic-bank, 1-percussion-bank WOPL v3 file,
programs and drum notes the .fmb leaves out marked blank. In rhythm mode (the
.fmb's melodic-drums flag clear) each percussion instrument is marked with the
rhythm drum its GM note plays, by the same note-to-drum table the firmware
uses (s_perc_map in fw/core/fmmidi/fm_synth.c, mirrored below).

check is a census: the shapes and the features a bank uses, as 'key: value'
lines, then the warnings for what the board will not honour.

The .fmb image itself -- the header, the entry layout, the fm_bank.h constants
-- is tools/fmb.py's, shared with tools/learn_bank.py (which writes its learned
banks through the same build_fmb, and its .wopl twin through to_wopl here).
This module is the WOPL side of the two, and the CLI.
"""
import argparse
import collections
import os
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import wopl					# noqa: E402
# the .fmb side of all this lives in fmb.py (fm_bank.h: the constants, the one
# reader, the one writer), shared with tools/learn_bank.py
from fmb import (build_fmb, needs_opl3, parse_fmb,		# noqa: E402,F401
                 CHIP_OPL2, CHIP_OPL3, FM_BANK_MAX, FM_BANK_SLOTS_OPL3, FM_BANK_SLOTS_SMALL,
                 FM_INSTR_4OP, FM_INSTR_CARRIER_LEVEL,
                 FM_P_FBCNT, F_MELODIC_DRUMS, PAN_BITS, PATCH_BYTES, PERC_COUNT, PERC_FIRST)

# GM percussion notes 35..81 -> the WOPL rhythm-mode drum type, mirroring
# s_perc_map in fw/core/fmmidi/fm_synth.c one for one (its FM_DRUM_BD / SD /
# TOM / TC / HH are WOPL's RM_BASS_DRUM / SNARE / TOM_TOM / CYMBAL / HI_HAT,
# the same order as the chip's 0xBD bits; its NO_DRUM is RM_NONE). The tom
# pitches the C table carries are the .fmb entry's fixed note instead.
PERC_RHYTHM = (
    wopl.RM_BASS_DRUM,		# 35 acoustic bass drum
    wopl.RM_BASS_DRUM,		# 36 bass drum 1
    wopl.RM_SNARE,		# 37 side stick
    wopl.RM_SNARE,		# 38 acoustic snare
    wopl.RM_SNARE,		# 39 hand clap
    wopl.RM_SNARE,		# 40 electric snare
    wopl.RM_TOM_TOM,		# 41 low floor tom
    wopl.RM_HI_HAT,		# 42 closed hi-hat
    wopl.RM_TOM_TOM,		# 43 high floor tom
    wopl.RM_HI_HAT,		# 44 pedal hi-hat
    wopl.RM_TOM_TOM,		# 45 low tom
    wopl.RM_HI_HAT,		# 46 open hi-hat
    wopl.RM_TOM_TOM,		# 47 low-mid tom
    wopl.RM_TOM_TOM,		# 48 hi-mid tom
    wopl.RM_CYMBAL,		# 49 crash cymbal 1
    wopl.RM_TOM_TOM,		# 50 high tom
    wopl.RM_CYMBAL,		# 51 ride cymbal 1
    wopl.RM_CYMBAL,		# 52 chinese cymbal
    wopl.RM_CYMBAL,		# 53 ride bell
    wopl.RM_HI_HAT,		# 54 tambourine
    wopl.RM_CYMBAL,		# 55 splash cymbal
    wopl.RM_CYMBAL,		# 56 cowbell
    wopl.RM_CYMBAL,		# 57 crash cymbal 2
    wopl.RM_HI_HAT,		# 58 vibraslap
    wopl.RM_CYMBAL,		# 59 ride cymbal 2
    wopl.RM_TOM_TOM,		# 60 hi bongo
    wopl.RM_TOM_TOM,		# 61 low bongo
    wopl.RM_TOM_TOM,		# 62 mute hi conga
    wopl.RM_TOM_TOM,		# 63 open hi conga
    wopl.RM_TOM_TOM,		# 64 low conga
    wopl.RM_TOM_TOM,		# 65 high timbale
    wopl.RM_TOM_TOM,		# 66 low timbale
    wopl.RM_CYMBAL,		# 67 high agogo
    wopl.RM_CYMBAL,		# 68 low agogo
    wopl.RM_HI_HAT,		# 69 cabasa
    wopl.RM_HI_HAT,		# 70 maracas
    wopl.RM_NONE,		# 71 short whistle
    wopl.RM_NONE,		# 72 long whistle
    wopl.RM_HI_HAT,		# 73 short guiro
    wopl.RM_HI_HAT,		# 74 long guiro
    wopl.RM_TOM_TOM,		# 75 claves
    wopl.RM_TOM_TOM,		# 76 hi wood block
    wopl.RM_TOM_TOM,		# 77 low wood block
    wopl.RM_NONE,		# 78 mute cuica
    wopl.RM_NONE,		# 79 open cuica
    wopl.RM_CYMBAL,		# 80 mute triangle
    wopl.RM_CYMBAL,		# 81 open triangle
)
assert len(PERC_RHYTHM) == PERC_COUNT


def perc_rhythm(note):
    """the WOPL rhythm drum type GM drum note plays, RM_NONE outside the window"""
    if PERC_FIRST <= note < PERC_FIRST + PERC_COUNT:
        return PERC_RHYTHM[note - PERC_FIRST]
    return wopl.RM_NONE


def in_window(note):
    return PERC_FIRST <= note < PERC_FIRST + PERC_COUNT


# ------------------------------------------------------- WOPL <-> .fmb patch

def patch_of(ins, voice):
    """one 11-byte SBI-order patch (fm_patch.h) from a WOPL instrument's voice:
    0 = operators 1-2 with fbconn1, 1 = operators 3-4 with fbconn2"""
    if voice:
        mod, car, fb = ins.ops[wopl.OP_MODULATOR2], ins.ops[wopl.OP_CARRIER2], ins.fbconn2
    else:
        mod, car, fb = ins.ops[wopl.OP_MODULATOR1], ins.ops[wopl.OP_CARRIER1], ins.fbconn1
    return bytes((mod.avekm, car.avekm, mod.ksltl, car.ksltl, mod.ardr, car.ardr,
                  mod.slrr, car.slrr, mod.wave, car.wave, fb))


def put_patch(ins, voice, r):
    """an 11-byte SBI-order patch into a WOPL instrument's voice"""
    if voice:
        mod, car = ins.ops[wopl.OP_MODULATOR2], ins.ops[wopl.OP_CARRIER2]
        ins.fbconn2 = r[FM_P_FBCNT]
    else:
        mod, car = ins.ops[wopl.OP_MODULATOR1], ins.ops[wopl.OP_CARRIER1]
        ins.fbconn1 = r[FM_P_FBCNT]
    mod.avekm, car.avekm = r[0], r[1]
    mod.ksltl, car.ksltl = r[2], r[3]
    mod.ardr, car.ardr = r[4], r[5]
    mod.slrr, car.slrr = r[6], r[7]
    mod.wave, car.wave = r[8], r[9]


def patch_bytes(ins):
    """the patch bytes an .fmb entry for this instrument holds: 22 for a true
    4-op one (operators 1-2 then 3-4), else 11 for voice 1 alone"""
    if ins.four_op:
        return patch_of(ins, 0) + patch_of(ins, 1)
    return patch_of(ins, 0)


# ----------------------------------------------------------------- to-fmb

def to_fmb(bank, melodic_bank=0, perc_bank=0, chip=None, ref=None):
    """-> (image bytes, counts, chip byte, why that chip). ref: a parsed .fmb
    (version, flags, chip, entries) whose chip byte, melodic-drums flag, patch
    pan bits and per-entry flags byte come back (what WOPL cannot carry)"""
    n = collections.Counter()
    if melodic_bank >= len(bank.melodic):
        raise ValueError(f'no melodic bank {melodic_bank} ({len(bank.melodic)} in the file)')
    if bank.percussion and perc_bank >= len(bank.percussion):
        raise ValueError(f'no percussion bank {perc_bank} ({len(bank.percussion)} in the file)')
    chosen = [(False, i, ins) for i, ins in enumerate(bank.melodic[melodic_bank]) if not ins.blank]
    n['blank'] = wopl.BANK_INSTRS - len(chosen)
    if bank.percussion:
        for i, ins in enumerate(bank.percussion[perc_bank]):
            if ins.blank:
                n['blank'] += 1
            elif not in_window(i):
                n['outside_window'] += 1
            else:
                chosen.append((True, i, ins))

    entries = []
    for perc, idx, ins in chosen:
        r = patch_bytes(ins)
        if ins.pseudo_four_op:
            n['pseudo_4op'] += 1
        elif ins.four_op:
            n['four_op'] += 1
        else:
            n['two_op'] += 1
        tr = ins.note_offset1
        if not -128 <= tr <= 127:
            n['clamped'] += 1
            tr = max(-128, min(127, tr))
        fixed = ins.perc_key if perc else 0
        if fixed > 0x7F:		# ours is a 7-bit field (fm_bank.c masks bit 7)
            n['fixed_masked'] += 1
            fixed &= 0x7F
        # the entry flags byte is 0: nothing in WOPL maps to FM_INSTR_* (--ref
        # brings the original one back)
        entries.append([perc, idx, r, tr, fixed, 0])

    # The melodic-drums flag is not stored in WOPL either, so without --ref it
    # is a guess: channel 10 plays the bank's percussion instruments unless one
    # of them asks for a drum of the chip's rhythm mode, and a bank with no
    # percussion at all leaves the flag clear (there is nothing for it to ask
    # for, and fm_bank_apply wants nperc as well).
    # The guess is wrong for a bank whose percussion notes all have no rhythm
    # drum of their own (35..81 outside s_perc_map's drums: 71, 72, 78, 79):
    # WOPL cannot mark them, so this reads back as melodic drums where the
    # original said rhythm mode, and with nperc > 0 that really does move
    # channel 10 off rhythm mode. Only --ref can tell.
    n['perc'] = sum(1 for perc, _, _ in chosen if perc)
    n['rhythm'] = sum(1 for perc, _, ins in chosen if perc and ins.rhythm != wopl.RM_NONE)
    flags = F_MELODIC_DRUMS if n['perc'] and not n['rhythm'] else 0

    if chip is not None:
        why = 'from --chip'
    elif ref is not None:
        chip = ref[2]
        why = 'from --ref'
    else:
        hard = sum(1 for e in entries if needs_opl3(e[2]))
        chip = CHIP_OPL3 if hard else CHIP_OPL2
        why = (f'{hard} patch(es) need one: 4-op, waveform 4-7 or pan bits' if hard
               else 'no patch needs an OPL3')
    if chip == CHIP_OPL2 and any(len(e[2]) > PATCH_BYTES for e in entries):
        raise ValueError(f'{n["four_op"]} true 4-op instrument(s): an OPL2 bank cannot hold 4-op '
                         'entries (fm_bank_entry_len), use --chip=opl3 or a bank without them')

    if ref is not None:
        if ref[1] != flags:
            n['header_flags_restored'] += 1
        flags = ref[1]
        have = {(e[0], e[1]): e for e in ref[3]}
        for e in entries:
            was = have.get((e[0], e[1]))
            if was is None:
                continue
            # the flags byte is ours alone, WOPL keeps nothing of it
            eflags = was[5] & ~FM_INSTR_4OP
            if eflags != e[5]:
                n['flags_restored'] += 1
            e[5] = eflags
            r0 = was[2]
            r = bytearray(e[2])
            for at in range(FM_P_FBCNT, len(r), PATCH_BYTES):
                if at >= len(r0):
                    break		# the reference entry holds fewer voices than this one
                pan = r0[at] & PAN_BITS
                if pan != (r[at] & PAN_BITS):
                    n['pan_restored'] += 1
                r[at] = (r[at] & ~PAN_BITS) | pan
            e[2] = bytes(r)
    return build_fmb(flags, chip, entries), n, chip, why


def cmd_to_fmb(a):
    bank = wopl.read(a.src)
    ref = None
    if a.ref:
        with open(a.ref, 'rb') as f:
            ref = parse_fmb(f.read())
    chip = {'opl2': CHIP_OPL2, 'opl3': CHIP_OPL3}.get(a.chip)
    img, n, chip, why = to_fmb(bank, a.melodic_bank, a.perc_bank, chip, ref)
    with open(a.dst, 'wb') as f:
        f.write(img)
    mel = bank.melodic_meta[a.melodic_bank].text if bank.melodic_meta else ''
    print(f'{a.src} -> {a.dst}')
    print(f'melodic bank {a.melodic_bank}' + (f' "{mel}"' if mel else '')
          + (f', percussion bank {a.perc_bank}' if bank.percussion else ', no percussion bank'))
    print(f'chip: {"opl3" if chip == CHIP_OPL3 else "opl2"} ({why})')
    print(f'drums: {"rhythm mode" if n["rhythm"] else "melodic (bank percussion instruments)"}'
          f' ({n["rhythm"]} rhythm-mode instrument(s))')
    for key, text in (('blank', 'blank slot(s) left out'),
                      ('outside_window', f'percussion slot(s) outside GM {PERC_FIRST}..'
                                         f'{PERC_FIRST + PERC_COUNT - 1} left out'),
                      ('pseudo_4op', 'pseudo-4op instrument(s) kept as plain 2-op (voice 1)'),
                      ('clamped', 'note offset(s) clamped to a signed byte'),
                      ('fixed_masked', 'fixed note(s) masked to 7 bits'),
                      ('pan_restored', 'patch(es) given back their pan bits from --ref'),
                      ('flags_restored', 'entry flags byte(s) given back from --ref'),
                      ('header_flags_restored', 'header flags byte given back from --ref')):
        if n[key]:
            print(f'{n[key]} {text}')
    print(f'wrote {a.dst}: {n["two_op"] + n["four_op"] + n["pseudo_4op"]} entries, '
          f'{n["four_op"]} of them 4-op')


# ----------------------------------------------------------------- to-wopl

def to_wopl(fmb, name=''):
    """a parsed .fmb (version, flags, chip, entries) -> a Bank of one melodic
    and one percussion bank; programs and drum notes it leaves out are blank.
    The two header bytes (chip, melodic-drums flag) and each entry's
    FM_INSTR_* flags byte have nowhere to go in a WOPL file: keep the .fmb and
    hand it back to to-fmb as --ref"""
    _version, flags, _chip, entries = fmb
    b = wopl.new_bank(version=3, melodic=1, percussion=1)
    b.melodic_meta[0].name = b.percussion_meta[0].name = wopl.pad_name(name)
    for _perc, _n, _i, ins in b.all_instruments():
        ins.mode = wopl.M_BLANK
    rhythm = not flags & F_MELODIC_DRUMS
    n = collections.Counter()
    for perc, idx, r, tr, fixed, _eflags in entries:
        ins = (b.percussion if perc else b.melodic)[0][idx]
        ins.mode = 0
        ins.name = wopl.pad_name(f'{"drum" if perc else "prog"} {idx:03d}')
        ins.note_offset1 = tr
        ins.perc_key = fixed
        put_patch(ins, 0, r)
        if len(r) > PATCH_BYTES:
            ins.mode |= wopl.M_4OP
            put_patch(ins, 1, r[PATCH_BYTES:])
            n['four_op'] += 1
        else:
            n['two_op'] += 1
        if perc:
            n['perc'] += 1
            if rhythm:
                ins.mode |= perc_rhythm(idx) << 3
                if perc_rhythm(idx) != wopl.RM_NONE:
                    n['rhythm'] += 1
    return b, n


def cmd_to_wopl(a):
    with open(a.src, 'rb') as f:
        data = f.read()
    try:
        fmb = parse_fmb(data)
    except ValueError as e:
        sys.exit(f'{a.src}: {e}')
    name = a.name if a.name is not None else os.path.splitext(os.path.basename(a.src))[0]
    bank, n = to_wopl(fmb, name)
    wopl.write(a.dst, bank)
    print(f'{a.src} -> {a.dst}')
    print(f'.fmb v{fmb[0]}, chip {"opl3" if fmb[2] == CHIP_OPL3 else fmb[2]}, '
          f'{len(fmb[3])} entries, flags {fmb[1]:#04x}')
    print(f'wrote {a.dst}: WOPL v{bank.version} "{name}", '
          f'{len(fmb[3]) - n["perc"]} program(s) + {n["perc"]} drum note(s), '
          f'{n["four_op"]} 4-op; {n["rhythm"]} rhythm-mode drum type(s) marked')


# ------------------------------------------------------------------- check

def census(bank):
    """counts over every instrument of every bank in the file; the shape and
    feature counts are of the instruments that are not blank, since a blank
    slot is not an instrument and to-fmb drops it"""
    n = collections.Counter()
    n['instruments'] = sum(1 for _ in bank.all_instruments())
    for perc, _bno, idx, ins in bank.all_instruments():
        if ins.blank:
            n['blank'] += 1
            continue
        if ins.pseudo_four_op:
            n['pseudo_four_op'] += 1
        elif ins.four_op:
            n['four_op'] += 1
        else:
            n['two_op'] += 1
        if ins.rhythm != wopl.RM_NONE:
            n['rhythm_mode'] += 1
        n['waves_4_7'] += sum(1 for op in ins.ops[:4 if ins.mode & wopl.M_4OP else 2] if op.wave > 3)
        if ins.velocity_offset:
            n['velocity_offset'] += 1
        if ins.delay_on or ins.delay_off:
            n['key_delays'] += 1
        if ins.detune:
            n['detune'] += 1
        if not -128 <= ins.note_offset1 <= 127 or not -128 <= ins.note_offset2 <= 127:
            n['note_offset_out_of_range'] += 1
        if perc and not in_window(idx):
            n['percussion_outside_window'] += 1
        if needs_opl3(patch_bytes(ins)):
            n['opl3_only'] += 1
    # what to-fmb would write from bank 0 of each kind, and the entry-pool
    # slots the board would need for it (a 4-op entry takes two)
    for perc, bno, idx, ins in bank.all_instruments():
        if bno or ins.blank or (perc and not in_window(idx)):
            continue
        n['fmb_entries'] += 1
        n['fmb_pool_entries'] += 2 if ins.four_op else 1
    return n


CENSUS_KEYS = ('instruments', 'blank', 'two_op', 'four_op', 'pseudo_four_op', 'rhythm_mode',
               'waves_4_7', 'opl3_only', 'velocity_offset', 'key_delays', 'detune',
               'note_offset_out_of_range', 'percussion_outside_window',
               'fmb_entries', 'fmb_pool_entries')


def check_lines(path, bank):
    """the 'key: value' census, then 'warning:' / 'note:' lines, in a fixed
    order so the output can be diffed and parsed"""
    n = census(bank)
    out = [f'file: {os.path.basename(path)}',
           f'version: {bank.version}',
           f'melodic_banks: {len(bank.melodic)}',
           f'percussion_banks: {len(bank.percussion)}',
           f'volume_model: {bank.volume_model}',
           f'deep_tremolo: {1 if bank.global_flags & wopl.G_DEEP_TREMOLO else 0}',
           f'deep_vibrato: {1 if bank.global_flags & wopl.G_DEEP_VIBRATO else 0}']
    out += [f'{k}: {n[k]}' for k in CENSUS_KEYS]
    out.append(f'chip: {"opl3" if n["opl3_only"] else "opl2"}')

    warn = []
    if len(bank.melodic) > 1 or len(bank.percussion) > 1:
        warn.append(f'{len(bank.melodic)} melodic + {len(bank.percussion)} percussion bank(s): '
                    'the board plays one of each (--melodic-bank / --perc-bank)')
    if n['pseudo_four_op']:
        warn.append(f'{n["pseudo_four_op"]} pseudo-4op instrument(s): the second, detuned voice '
                    'is dropped, they play as plain 2-op')
    if n['velocity_offset']:
        warn.append(f'{n["velocity_offset"]} instrument(s) with a velocity offset: ignored')
    if n['key_delays']:
        warn.append(f'{n["key_delays"]} instrument(s) with a key-on / key-off delay: ignored')
    if n['detune']:
        warn.append(f'{n["detune"]} instrument(s) with a second-voice detune: ignored (no second voice)')
    if n['note_offset_out_of_range']:
        warn.append(f'{n["note_offset_out_of_range"]} note offset(s) outside a signed byte: clamped')
    # at most FM_BANK_SLOTS_OPL3: one entry per program / drum note, so only
    # the smaller pool can be short
    if n['fmb_pool_entries'] > FM_BANK_SLOTS_SMALL:
        warn.append(f'{n["fmb_pool_entries"]} entry pool slot(s) needed (a 4-op entry takes two): '
                    f'it loads on its own where FM_BANK_SLOTS_MAX is {FM_BANK_SLOTS_OPL3} (the OPL3 '
                    f'default: the F411, the host renderer), but a build with {FM_BANK_SLOTS_SMALL} '
                    '(the F401, the F103, any OPL2-only one) fails with FM_BANK_E_FULL')
    out.append(f'warnings: {len(warn)}')
    out += [f'warning: {w}' for w in warn]

    if n['opl3_only']:
        out.append(f'note: {n["opl3_only"]} patch(es) need an OPL3 (4-op, waveform 4-7 or pan bits); '
                   'a build without OPL3 refuses the bank')
    if n['percussion_outside_window']:
        out.append(f'note: {n["percussion_outside_window"]} percussion slot(s) outside GM {PERC_FIRST}..'
                   f'{PERC_FIRST + PERC_COUNT - 1} are left out of an .fmb')
    if n['rhythm_mode']:
        out.append(f'note: {n["rhythm_mode"]} instrument(s) ask for an OPL rhythm-mode drum, so '
                   'channel 10 plays rhythm mode, not the bank percussion')
    return out


def cmd_check(a):
    for ln in check_lines(a.src, wopl.read(a.src)):
        print(ln)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)

    p = sub.add_parser('to-fmb', help='WOPL bank -> .fmb for the board')
    p.add_argument('src', metavar='IN.wopl')
    p.add_argument('dst', metavar='OUT.fmb')
    p.add_argument('--chip', choices=('opl2', 'opl3'), help='the .fmb chip byte (default: from '
                   '--ref, else whether any patch needs an OPL3)')
    p.add_argument('--ref', metavar='ORIG.fmb', help='an .fmb this bank came from: its chip byte, '
                   'melodic-drums flag, patch pan bits and per-entry FM_INSTR_* flags all come back')
    p.add_argument('--melodic-bank', type=int, default=0, metavar='N', help='which melodic bank (default 0)')
    p.add_argument('--perc-bank', type=int, default=0, metavar='N', help='which percussion bank (default 0)')
    p.set_defaults(fn=cmd_to_fmb)

    p = sub.add_parser('to-wopl', help='.fmb -> WOPL bank to edit in OPL3BankEditor')
    p.add_argument('src', metavar='IN.fmb')
    p.add_argument('dst', metavar='OUT.wopl')
    p.add_argument('--name', help='bank name (default: the input file name)')
    p.set_defaults(fn=cmd_to_wopl)

    p = sub.add_parser('check', help='census of a WOPL bank and what the board will not honour')
    p.add_argument('src', metavar='IN.wopl')
    p.set_defaults(fn=cmd_check)

    a = ap.parse_args(argv)
    try:
        a.fn(a)
    except (OSError, ValueError) as e:
        sys.exit(f'{a.src}: {e}')


if __name__ == '__main__':
    main()
