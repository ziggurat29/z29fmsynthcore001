"""tools/wopl_fmb.py: the WOPL format read and
written back byte for byte, our own .fmb image read and written, both
conversions between them, and the lint.

Most of it runs on hand-built WOPL images (no bank files needed). The nine
OPL3BankEditor example banks are used when they are there: local/ is out of
git, so those tests skip without it."""
import pathlib
import re
import struct
import sys

import pytest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import wopl_fmb  # noqa: E402

EXAMPLES = ROOT / "local" / "opl3-bank-editor-dev-win64" / "Bank_Examples"
EXTRACTS = ROOT / "local" / "extracts"		# learned game banks (.fmb), out of git

# measured mode-byte histograms, over every instrument of every bank in the
# file: the oracle for the parser walking the instruments in the right order
# with the right stride
MODES = {
    "Earthsieg": {0: 256},
    "Hisymak": {3: 93, 0: 77, 4: 86},
    "Mobilnik": {0: 189, 4: 67},
    "Mobilnik-v2": {0: 189, 4: 67},
    "SuperSapi": {3: 116, 0: 56, 4: 81, 16: 1, 40: 2},
    "d3dtimbr-modded": {0: 217, 1: 27, 3: 12},
    "example": {0: 8, 4: 234, 1: 4, 3: 5, 8: 1, 16: 1, 28: 1, 32: 1, 44: 1},
    "test-2": {0: 380, 1: 3, 3: 1},
    "test": {0: 105, 1: 148, 3: 3},
}
needs_examples = pytest.mark.skipif(not EXAMPLES.is_dir(), reason="local/ bank examples not here")
# sorted so the parametrize ids are stable; the names have spaces in them
LEARNED = sorted(EXTRACTS.rglob("*.fmb")) if EXTRACTS.is_dir() else []
needs_learned = pytest.mark.skipif(not LEARNED, reason="local/extracts learned banks not here")

# an operator's five register bytes, distinct per operator so a swap shows
OPS = ((0x21, 0x10, 0xF1, 0x51, 1), (0x22, 0x20, 0xF2, 0x52, 2),
       (0x23, 0x30, 0xF3, 0x53, 3), (0x24, 0x40, 0xF4, 0x54, 0))


def raw_instr(name=b"", no1=0, no2=0, velofs=0, detune=0, perckey=0, mode=0, fb1=0, fb2=0,
              ops=(), on=0, off=0, version=3):
    """one instrument record, packed here by hand so wopl_fmb.py is checked
    against bytes rather than against itself"""
    d = bytes(name).ljust(32, b"\x00")
    d += struct.pack(">hhbbBBBB", no1, no2, velofs, detune, perckey, mode, fb1, fb2)
    for o in (list(ops) + [(0, 0, 0, 0, 0)] * 4)[:4]:
        d += bytes(o)
    return d + (struct.pack(">HH", on, off) if version >= 3 else b"")


def raw_bank(instrs=(), version=3, nmel=1, nperc=1, gflags=0, vmodel=0, names=(), ver_bytes=None,
             fill=None):
    """a .wopl image: instrs {(percussion?, bank, slot 0..127): record bytes},
    every other slot marked blank (fill: another record for them)"""
    blank = fill if fill is not None else raw_instr(mode=wopl_fmb.M_BLANK, version=version)
    out = (b"WOPL3-BANK\x00" + (ver_bytes or struct.pack("<H", version))
           + struct.pack(">HH", nmel, nperc) + bytes([gflags, vmodel]))
    if version >= 2:
        for i in range(nmel + nperc):
            out += bytes(names[i] if i < len(names) else b"").ljust(32, b"\x00") + b"\x00\x00"
    for perc, nb in ((False, nmel), (True, nperc)):
        for b in range(nb):
            for s in range(128):
                out += dict(instrs).get((perc, b, s), blank)
    return out


# ------------------------------------------------------------------ wopl_fmb.py

def test_header_version_is_little_endian_the_counts_big():
    d = raw_bank(version=2, nmel=2, nperc=1, names=[b"mel A", b"mel B", b"drums"])
    b = wopl_fmb.parse_wopl(d)
    assert (b.version, len(b.melodic), len(b.percussion)) == (2, 2, 1)
    assert [m.text for m in b.melodic_meta] == ["mel A", "mel B"]
    assert b.percussion_meta[0].text == "drums"
    # the same version read the other way round is not a version we know
    with pytest.raises(ValueError):
        wopl_fmb.parse_wopl(raw_bank(version=2, ver_bytes=b"\x00\x02"))
    with pytest.raises(ValueError):
        wopl_fmb.parse_wopl(b"WOPL2-BANK\x00" + raw_bank()[11:])


@pytest.mark.parametrize("version,size", [(1, 62), (2, 62), (3, 66)])
def test_instrument_stride_and_fields(version, size):
    ins = raw_instr(name=b"thing", no1=-12, no2=7, velofs=-3, detune=5, perckey=60, mode=0x09,
                    fb1=0x26, fb2=0x01, ops=OPS, on=40, off=4000, version=version)
    assert len(ins) == size
    b = wopl_fmb.parse_wopl(raw_bank({(False, 0, 9): ins}, version=version))
    i = b.melodic[0][9]
    assert (i.text, i.note_offset1, i.note_offset2, i.velocity_offset) == ("thing", -12, 7, -3)
    assert (i.detune, i.perc_key, i.mode, i.fbconn1, i.fbconn2) == (5, 60, 0x09, 0x26, 0x01)
    assert [tuple(o.pack()) for o in i.ops] == list(OPS)
    assert (i.delay_on, i.delay_off) == ((40, 4000) if version >= 3 else (0, 0))
    assert (i.four_op, i.pseudo_four_op, i.blank, i.rhythm) == (True, False, False, wopl_fmb.RM_BASS_DRUM)
    assert b.melodic[0][8].mode == wopl_fmb.M_BLANK and b.melodic[0][8].ops[0].pack() == b"\0" * 5


def test_mode_byte_shapes():
    def m(v):
        return wopl_fmb.Instrument(mode=v)
    assert (m(0).four_op, m(0).pseudo_four_op) == (False, False)
    assert (m(1).four_op, m(1).pseudo_four_op) == (True, False)
    assert (m(3).four_op, m(3).pseudo_four_op) == (False, True)
    assert m(0x2C).blank and m(0x2C).rhythm == wopl_fmb.RM_HI_HAT
    assert m(0x38).rhythm == 7 and m(0x20).rhythm == wopl_fmb.RM_CYMBAL


@pytest.mark.parametrize("version", [1, 2, 3])
def test_serialise_is_byte_exact_on_hand_built_banks(version):
    d = raw_bank({(False, 0, 0): raw_instr(name=b"a", no1=-1, mode=1, fb1=0x3F, ops=OPS,
                                           on=1, off=2, version=version),
                  (True, 0, 35): raw_instr(name=b"bd", perckey=36, mode=0x08, version=version)},
                 version=version, nmel=1, nperc=2)
    assert wopl_fmb.build_wopl(wopl_fmb.parse_wopl(d)) == d


def test_trailing_bytes_survive():
    d = raw_bank() + b"junk"
    b = wopl_fmb.parse_wopl(d)
    assert b.tail == b"junk" and wopl_fmb.build_wopl(b) == d


def test_truncated_bank_is_rejected():
    with pytest.raises(ValueError):
        wopl_fmb.parse_wopl(raw_bank()[:-1])
    with pytest.raises(ValueError):
        wopl_fmb.parse_wopl(raw_bank(version=2, nmel=1, nperc=1)[:30])


@needs_examples
@pytest.mark.parametrize("stem", sorted(MODES))
def test_example_banks_round_trip_byte_identical(stem):
    d = (EXAMPLES / f"{stem}.wopl").read_bytes()
    assert wopl_fmb.build_wopl(wopl_fmb.parse_wopl(d)) == d


@needs_examples
@pytest.mark.parametrize("stem", sorted(MODES))
def test_example_bank_mode_histograms(stem):
    b = wopl_fmb.read_wopl(EXAMPLES / f"{stem}.wopl")
    got = {}
    for _perc, _n, _i, ins in b.all_instruments():
        got[ins.mode] = got.get(ins.mode, 0) + 1
    assert got == MODES[stem]


# ---------------------------------------------------- patches and drum types

def test_patch_is_sbi_order_with_the_modulator_first():
    """WOPL keeps a voice's carrier before its modulator; .fmb / SBI patches
    interleave modulator first (fm_patch.h)"""
    i = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(mode=1, fb1=0x26, fb2=0x01, ops=OPS)})).melodic[0][0]
    car1, mod1, car2, mod2 = OPS
    assert wopl_fmb.patch_of(i, 0) == bytes([mod1[0], car1[0], mod1[1], car1[1], mod1[2], car1[2],
                                             mod1[3], car1[3], mod1[4], car1[4], 0x26])
    assert wopl_fmb.patch_of(i, 1) == bytes([mod2[0], car2[0], mod2[1], car2[1], mod2[2], car2[2],
                                             mod2[3], car2[3], mod2[4], car2[4], 0x01])
    assert wopl_fmb.patch_bytes(i) == wopl_fmb.patch_of(i, 0) + wopl_fmb.patch_of(i, 1)


def test_put_patch_is_the_inverse():
    i = wopl_fmb.Instrument()
    r = wopl_fmb.patch_of(wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(ops=OPS, fb1=0x26)})).melodic[0][0], 0)
    wopl_fmb.put_patch(i, 0, r)
    assert wopl_fmb.patch_of(i, 0) == r and i.fbconn1 == 0x26


def test_perc_rhythm_mirrors_fm_synth_c():
    """our note -> rhythm drum table must stay the firmware's s_perc_map"""
    src = (ROOT / "fmmidi" / "fm_synth.c").read_text(encoding="utf-8")
    body = src.split("s_perc_map[FM_PERC_COUNT] = {", 1)[1].split("};", 1)[0]
    names = re.findall(r"\{\s*(FM_DRUM_\w+|NO_DRUM)\s*,", body)
    want = {"FM_DRUM_BD": wopl_fmb.RM_BASS_DRUM, "FM_DRUM_SD": wopl_fmb.RM_SNARE,
            "FM_DRUM_TOM": wopl_fmb.RM_TOM_TOM, "FM_DRUM_TC": wopl_fmb.RM_CYMBAL,
            "FM_DRUM_HH": wopl_fmb.RM_HI_HAT, "NO_DRUM": wopl_fmb.RM_NONE}
    assert len(names) == wopl_fmb.PERC_COUNT
    assert [want[x] for x in names] == list(wopl_fmb.PERC_RHYTHM)
    assert wopl_fmb.perc_rhythm(34) == wopl_fmb.RM_NONE and wopl_fmb.perc_rhythm(82) == wopl_fmb.RM_NONE


# ------------------------------------------------------- the .fmb image: wopl_fmb.py

def test_build_fmb_takes_an_entry_without_a_flags_byte():
    """a writer with no flags to set passes 5-tuples (nothing sets FM_INSTR_*);
    the flags byte defaults to 0 rather than every caller padding its tuples"""
    r = bytes([0x21, 0x31, 0x10, 0x04, 0xF2, 0xF3, 0x24, 0x25, 0, 0, 0x06])
    short = wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL2, [(False, 5, r, -12, 0), (True, 36, r, 0, 36)])
    assert short == wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL2, [(False, 5, r, -12, 0, 0),
                                                     (True, 36, r, 0, 36, 0)])
    assert [e[5] for e in wopl_fmb.parse_fmb(short)[3]] == [0, 0]


def test_build_fmb_writes_the_fixed_note_byte_as_given():
    """fm_bank.c masks bit 7 off on load, and to-fmb masks a WOPL percussion
    key itself (it counts what it masked); build_fmb must not mask behind a
    caller's back, or that caller's bytes would change under it"""
    r = bytes(11)
    assert wopl_fmb.parse_fmb(wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL2, [(True, 36, r, 0, 0x95)]))[3][0][4] == 0x95
    b = wopl_fmb.parse_wopl(raw_bank({(True, 0, 36): raw_instr(perckey=0x95, ops=OPS, fb1=0x06)}))
    img, n, _chip, _why = wopl_fmb.to_fmb(b)
    assert n["fixed_masked"] == 1 and wopl_fmb.parse_fmb(img)[3][0][4] == 0x15


# ------------------------------------------------------------------- to-fmb

P2 = raw_instr(name=b"two op", ops=OPS, fb1=0x06)
P4 = raw_instr(name=b"four op", mode=wopl_fmb.M_4OP, ops=OPS, fb1=0x26, fb2=0x01)
PSEUDO = raw_instr(name=b"pseudo", mode=wopl_fmb.M_4OP | wopl_fmb.M_PSEUDO4OP, detune=7, no2=12,
                   ops=OPS, fb1=0x06, fb2=0x08)
BLANK_RHYTHM = raw_instr(mode=wopl_fmb.M_BLANK | wopl_fmb.RM_HI_HAT << 3, ops=OPS, fb1=0x06)


def fmb_entries(img):
    return wopl_fmb.parse_fmb(img)[3]


def test_to_fmb_entry_shapes_and_degradation():
    b = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): P2, (False, 0, 1): P4, (False, 0, 2): PSEUDO,
                             (True, 0, 36): raw_instr(perckey=60, mode=wopl_fmb.RM_BASS_DRUM << 3,
                                                      ops=OPS, fb1=0x06)}))
    img, n, chip, _why = wopl_fmb.to_fmb(b)
    assert (n["two_op"], n["four_op"], n["pseudo_4op"]) == (2, 1, 1)
    es = fmb_entries(img)
    assert [(e[0], e[1], len(e[2])) for e in es] == [(False, 0, 11), (False, 1, 22),
                                                     (False, 2, 11), (True, 36, 11)]
    # a pseudo-4op instrument keeps voice 1 alone: 11 bytes, voice 1's fbconn
    assert es[2][2] == wopl_fmb.patch_of(b.melodic[0][2], 0)
    assert es[1][2] == wopl_fmb.patch_of(b.melodic[0][1], 0) + wopl_fmb.patch_of(b.melodic[0][1], 1)
    assert es[3][4] == 60 and es[0][4] == 0		# the fixed note is the percussion key
    assert chip == wopl_fmb.CHIP_OPL3		# the 4-op entry and its pan bits
    assert n["blank"] == (128 - 3) + (128 - 1) and n["outside_window"] == 0


def test_to_fmb_drops_percussion_outside_the_window_and_counts_it():
    b = wopl_fmb.parse_wopl(raw_bank({(True, 0, 34): P2, (True, 0, 35): P2, (True, 0, 81): P2,
                             (True, 0, 82): P2}))
    img, n, _chip, _why = wopl_fmb.to_fmb(b)
    assert [e[1] for e in fmb_entries(img)] == [35, 81]
    assert n["outside_window"] == 2 and n["two_op"] == 2


def test_to_fmb_clamps_note_offsets_to_a_signed_byte():
    b = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(no1=300, ops=OPS),
                             (False, 0, 1): raw_instr(no1=-300, ops=OPS),
                             (False, 0, 2): raw_instr(no1=-12, ops=OPS)}))
    img, n, _chip, _why = wopl_fmb.to_fmb(b)
    assert [e[3] for e in fmb_entries(img)] == [127, -128, -12]
    assert n["clamped"] == 2


def test_melodic_drums_flag_is_derived_and_a_blank_drum_does_not_count():
    """a blank slot is not an instrument, so its rhythm nibble must not drag
    the bank into rhythm mode"""
    rhythm = raw_instr(mode=wopl_fmb.RM_SNARE << 3, ops=OPS, fb1=0x06)
    both = {(False, 0, 0): P2, (True, 0, 38): rhythm}
    img, n, _c, _w = wopl_fmb.to_fmb(wopl_fmb.parse_wopl(raw_bank(both)))
    assert wopl_fmb.parse_fmb(img)[1] == 0 and n["rhythm"] == 1	# OPL rhythm mode
    blanked = {(False, 0, 0): P2, (True, 0, 38): BLANK_RHYTHM, (True, 0, 40): P2}
    img, n, _c, _w = wopl_fmb.to_fmb(wopl_fmb.parse_wopl(raw_bank(blanked)))
    assert wopl_fmb.parse_fmb(img)[1] == wopl_fmb.F_MELODIC_DRUMS and n["rhythm"] == 0
    assert [(e[0], e[1]) for e in fmb_entries(img)] == [(False, 0), (True, 40)]
    # with no percussion at all there is nothing to play on channel 10 either
    # way (fm_bank_apply wants nperc too), and the flag stays clear
    img, n, _c, _w = wopl_fmb.to_fmb(wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): P2}, nperc=0)))
    assert wopl_fmb.parse_fmb(img)[1] == 0 and n["perc"] == 0


def test_to_fmb_chip_choice():
    plain = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(ops=OPS, fb1=0x06)}))
    assert wopl_fmb.to_fmb(plain)[2] == wopl_fmb.CHIP_OPL2
    assert wopl_fmb.parse_fmb(wopl_fmb.to_fmb(plain)[0])[0] == 1		# a v1 bank
    assert wopl_fmb.to_fmb(plain, chip=wopl_fmb.CHIP_OPL3)[2] == wopl_fmb.CHIP_OPL3
    # waveforms 4-7 and pan bits need an OPL3 just as a 4-op entry does
    wave = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(ops=((0, 0, 0, 0, 5),), fb1=0x06)}))
    pan = wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): raw_instr(ops=OPS, fb1=0x26)}))
    for b in (wave, pan, wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): P4}))):
        assert wopl_fmb.to_fmb(b)[2] == wopl_fmb.CHIP_OPL3
    # --ref wins over inference, --chip over both
    ref = wopl_fmb.parse_fmb(wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL3, [(False, 0, b"\0" * 11, 0, 0, 0)]))
    assert wopl_fmb.to_fmb(plain, ref=ref)[2] == wopl_fmb.CHIP_OPL3
    assert wopl_fmb.to_fmb(plain, chip=wopl_fmb.CHIP_OPL2, ref=ref)[2] == wopl_fmb.CHIP_OPL2
    # an OPL2 bank has no 4-op entry to hold (fm_bank_entry_len)
    with pytest.raises(ValueError):
        wopl_fmb.to_fmb(wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): P4})), chip=wopl_fmb.CHIP_OPL2)


def test_to_fmb_picks_the_bank_asked_for():
    d = raw_bank({(False, 0, 0): P2, (False, 1, 7): P2, (True, 0, 36): P2, (True, 1, 40): P2},
                 nmel=2, nperc=2)
    b = wopl_fmb.parse_wopl(d)
    assert [e[1] for e in fmb_entries(wopl_fmb.to_fmb(b)[0])] == [0, 36]
    assert [e[1] for e in fmb_entries(wopl_fmb.to_fmb(b, melodic_bank=1, perc_bank=1)[0])] == [7, 40]
    with pytest.raises(ValueError):
        wopl_fmb.to_fmb(b, melodic_bank=2)


# ------------------------------------------------- to-wopl and the round trip

CL = wopl_fmb.FM_INSTR_CARRIER_LEVEL
ORIG = [(False, 5, bytes([0x21, 0x31, 0x10, 0x04, 0xF2, 0xF3, 0x24, 0x25, 0, 0, 0x26]), -12, 0, CL),
        (False, 6, bytes([0x22, 0x32, 0x11, 0x05, 0xF2, 0xF3, 0x24, 0x25, 1, 2, 0x06]) * 2, 0, 0, 0),
        (True, 36, bytes([0x00, 0x01, 0x0A, 0x08, 0xA8, 0xD6, 0x4C, 0x4F, 0, 0, 0x08]), 0, 36, CL)]


def test_to_wopl_fills_the_slots_and_blanks_the_rest():
    parsed = wopl_fmb.parse_fmb(wopl_fmb.build_fmb(wopl_fmb.F_MELODIC_DRUMS, wopl_fmb.CHIP_OPL3, ORIG))
    b, n = wopl_fmb.to_wopl(parsed, "a name")
    assert (b.version, len(b.melodic), len(b.percussion)) == (3, 1, 1)
    assert b.melodic_meta[0].text == "a name" and b.percussion_meta[0].text == "a name"
    assert (n["two_op"], n["four_op"], n["perc"], n["rhythm"]) == (2, 1, 1, 0)
    assert b.melodic[0][5].text == "prog 005" and b.percussion[0][36].text == "drum 036"
    assert b.melodic[0][5].note_offset1 == -12 and b.percussion[0][36].perc_key == 36
    assert b.melodic[0][6].four_op and b.melodic[0][6].fbconn2 == 0x06
    assert b.melodic[0][5].fbconn1 == 0x26		# the pan bits ride along in the same byte
    for ins in (b.melodic[0][0], b.percussion[0][35], b.melodic[0][127]):
        assert ins.blank and ins.mode == wopl_fmb.M_BLANK and ins.fbconn1 == 0 and ins.note_offset1 == 0
    # version 3 round-trips as a file
    assert wopl_fmb.build_wopl(wopl_fmb.parse_wopl(wopl_fmb.build_wopl(b))) == wopl_fmb.build_wopl(b)


def test_to_wopl_marks_rhythm_drum_types_only_in_rhythm_mode():
    entries = [(True, n, b"\x00" * 11, 0, 0, 0) for n in (35, 38, 41, 42, 49, 71)]
    melodic = wopl_fmb.to_wopl(wopl_fmb.parse_fmb(
        wopl_fmb.build_fmb(wopl_fmb.F_MELODIC_DRUMS, 0, entries)))[0]
    assert all(melodic.percussion[0][n].rhythm == wopl_fmb.RM_NONE for n in (35, 38, 41, 42, 49, 71))
    rhythm, n = wopl_fmb.to_wopl(wopl_fmb.parse_fmb(wopl_fmb.build_fmb(0, 0, entries)))
    assert [rhythm.percussion[0][x].rhythm for x in (35, 38, 41, 42, 49, 71)] == [
        wopl_fmb.RM_BASS_DRUM, wopl_fmb.RM_SNARE, wopl_fmb.RM_TOM_TOM, wopl_fmb.RM_HI_HAT, wopl_fmb.RM_CYMBAL,
        wopl_fmb.RM_NONE]
    assert n["rhythm"] == 5		# note 71 (short whistle) is no rhythm-mode drum


@pytest.mark.parametrize("flags", [0, wopl_fmb.F_MELODIC_DRUMS])
def test_fmb_round_trip_needs_ref_for_chip_pan_and_entry_flags(flags):
    """.fmb -> .wopl -> .fmb is exact with --ref. Without it the three things
    WOPL cannot carry are gone: the chip byte, the 0x30 pan bits (an editor
    rewriting the 0xC0 byte drops them, and then nothing is left to infer an
    OPL3 from) and the per-entry FM_INSTR_* flags byte."""
    orig = wopl_fmb.build_fmb(flags, wopl_fmb.CHIP_OPL3, ORIG[:1] + ORIG[2:])
    ref = wopl_fmb.parse_fmb(orig)
    bank = wopl_fmb.to_wopl(ref, "x")[0]
    for _p, _b, _i, ins in bank.all_instruments():	# as OPL3BankEditor would: no pan
        ins.fbconn1 &= ~wopl_fmb.PAN_BITS
        ins.fbconn2 &= ~wopl_fmb.PAN_BITS
    reread = wopl_fmb.parse_wopl(wopl_fmb.build_wopl(bank))
    img, n, _chip, _why = wopl_fmb.to_fmb(reread, ref=ref)
    assert img == orig and n["flags_restored"] == 2 and n["pan_restored"] == 1
    assert n["header_flags_restored"] == 0		# the derivation got this one right
    bare = wopl_fmb.to_fmb(reread)[0]
    assert bare != orig
    assert wopl_fmb.parse_fmb(bare)[0] == 1 and wopl_fmb.parse_fmb(bare)[2] == wopl_fmb.CHIP_OPL2
    assert wopl_fmb.parse_fmb(bare)[3][0][2][wopl_fmb.FM_P_FBCNT] == 0x06	# pan gone
    assert wopl_fmb.parse_fmb(orig)[3][0][2][wopl_fmb.FM_P_FBCNT] == 0x26
    assert [e[5] for e in wopl_fmb.parse_fmb(bare)[3]] == [0, 0]			# flags gone
    assert [e[5] for e in wopl_fmb.parse_fmb(orig)[3]] == [CL, CL]


def test_ref_restores_a_header_flag_a_no_drum_drum_note_cannot_carry():
    """note 71 (short whistle) is NO_DRUM in s_perc_map, so WOPL has no way to
    say "rhythm mode" for a bank whose only drum note is that one: the
    derivation reads it back as melodic drums. With nperc > 0 fm_bank_apply's
    guard passes, so that really does move channel 10 off OPL rhythm mode --
    not a cosmetic byte. Only --ref knows."""
    orig = wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL2, [(True, 71, ORIG[2][2], 0, 0, 0)])
    ref = wopl_fmb.parse_fmb(orig)
    assert ref[1] == 0 and wopl_fmb.perc_rhythm(71) == wopl_fmb.RM_NONE
    bank = wopl_fmb.parse_wopl(wopl_fmb.build_wopl(wopl_fmb.to_wopl(ref, "x")[0]))
    assert bank.percussion[0][71].rhythm == wopl_fmb.RM_NONE
    img, n, _chip, _why = wopl_fmb.to_fmb(bank, ref=ref)
    assert img == orig and n["header_flags_restored"] == 1
    bare = wopl_fmb.to_fmb(bank)[0]
    assert wopl_fmb.parse_fmb(bare)[1] == wopl_fmb.F_MELODIC_DRUMS
    assert bare != orig and bare[6:] == orig[6:]	# the header flags byte alone


def test_ref_does_not_restore_the_4op_flag_the_loader_derives():
    """FM_INSTR_4OP comes from the entry kind; fm_bank.c masks it out of the
    file's flags byte, so --ref must not write it back in"""
    orig = wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL3,
                              [(False, 6, ORIG[1][2], 0, 0, CL | wopl_fmb.FM_INSTR_4OP)])
    ref = wopl_fmb.parse_fmb(orig)
    assert ref[3][0][5] == CL | wopl_fmb.FM_INSTR_4OP
    bank = wopl_fmb.parse_wopl(wopl_fmb.build_wopl(wopl_fmb.to_wopl(ref, "x")[0]))
    img, n, _chip, _why = wopl_fmb.to_fmb(bank, ref=ref)
    es = wopl_fmb.parse_fmb(img)[3]
    assert [e[5] for e in es] == [CL] and n["flags_restored"] == 1
    assert len(es[0][2]) == 22 and img != orig		# only that flags bit differs


@needs_examples
@pytest.mark.parametrize("stem", sorted(MODES))
def test_example_banks_survive_fmb_to_wopl_to_fmb(stem):
    b = wopl_fmb.read_wopl(EXAMPLES / f"{stem}.wopl")
    img = wopl_fmb.to_fmb(b)[0]
    ref = wopl_fmb.parse_fmb(img)
    again = wopl_fmb.parse_wopl(wopl_fmb.build_wopl(wopl_fmb.to_wopl(ref, stem)[0]))
    assert wopl_fmb.to_fmb(again, ref=ref)[0] == img


@needs_learned
@pytest.mark.parametrize("path", LEARNED, ids=lambda p: p.name)
def test_learned_game_banks_survive_fmb_to_wopl_to_fmb(path):
    """every real learned bank in local/extracts through to-wopl and back with
    --ref must come out byte for byte. The Dark Seed banks are the ones that
    care: their entries carry FM_INSTR_CARRIER_LEVEL, which WOPL has nowhere
    to keep, so only --ref can put it back"""
    orig = path.read_bytes()
    ref = wopl_fmb.parse_fmb(orig)
    again = wopl_fmb.parse_wopl(wopl_fmb.build_wopl(wopl_fmb.to_wopl(ref, path.stem)[0]))
    assert wopl_fmb.to_fmb(again, ref=ref)[0] == orig


@needs_learned
def test_some_learned_bank_actually_uses_the_entry_flags_byte():
    """the guard above is only a guard if at least one bank exercises it"""
    flagged = 0
    for path in LEARNED:
        flagged += sum(1 for e in wopl_fmb.parse_fmb(path.read_bytes())[3] if e[5])
    assert flagged, "no learned bank sets an entry flags byte: the --ref test proves nothing"


# -------------------------------------------------------------------- check

def test_check_lines_are_stable_key_value_pairs():
    d = raw_bank({(False, 0, 0): P2, (False, 0, 1): P4, (False, 0, 2): PSEUDO,
                  (False, 0, 3): raw_instr(ops=((0, 0, 0, 0, 6),) * 2, velofs=-4, on=10),
                  (False, 0, 4): raw_instr(no1=300, ops=OPS),
                  (True, 0, 20): P2, (True, 0, 38): raw_instr(mode=wopl_fmb.RM_SNARE << 3, ops=OPS),
                  (True, 0, 40): BLANK_RHYTHM},
                 nmel=2, gflags=wopl_fmb.G_DEEP_VIBRATO, names=[b"m0", b"m1", b"p0"])
    lines = wopl_fmb.check_lines("t.wopl", wopl_fmb.parse_wopl(d))
    got = dict(ln.split(": ", 1) for ln in lines if not ln.startswith(("warning:", "note:")))
    assert got["file"] == "t.wopl" and got["version"] == "3"
    assert (got["melodic_banks"], got["percussion_banks"]) == ("2", "1")
    assert (got["deep_tremolo"], got["deep_vibrato"]) == ("0", "1")
    assert got["instruments"] == "384" and got["blank"] == str(384 - 7)
    assert (got["two_op"], got["four_op"], got["pseudo_four_op"]) == ("5", "1", "1")
    assert got["rhythm_mode"] == "1" and got["waves_4_7"] == "2"
    assert (got["velocity_offset"], got["key_delays"], got["detune"]) == ("1", "1", "1")
    assert got["note_offset_out_of_range"] == "1"
    assert got["percussion_outside_window"] == "1"
    assert got["chip"] == "opl3" and got["opl3_only"] == "2"
    assert got["fmb_entries"] == "6" and got["fmb_pool_entries"] == "7"	# the 4-op one takes two
    warns = [ln for ln in lines if ln.startswith("warning:")]
    assert len(warns) == int(got["warnings"]) == 6
    assert any("percussion bank" in w for w in warns)		# more than one bank in the file
    assert any("pseudo-4op" in w for w in warns) and any("velocity offset" in w for w in warns)
    assert any("key-on" in w for w in warns) and any("detune" in w for w in warns)
    assert any("signed byte" in w for w in warns)
    # out-of-window percussion is told, not warned about
    assert not any("outside GM" in w for w in warns)
    assert any("outside GM 35..81" in ln for ln in lines if ln.startswith("note:"))


def test_check_warns_when_the_entry_pool_would_overflow():
    full = {(False, 0, i): P4 for i in range(128)}
    lines = wopl_fmb.check_lines("big.wopl", wopl_fmb.parse_wopl(raw_bank(full, nperc=0)))
    assert "fmb_pool_entries: 256" in lines
    # too big for the 175-entry pool, not for the OPL3 default's 350: the
    # warning names both, so the reader knows which builds it fails on
    full_warn = [ln for ln in lines if "FM_BANK_E_FULL" in ln]
    assert len(full_warn) == 1
    assert str(wopl_fmb.FM_BANK_SLOTS_OPL3) in full_warn[0]
    assert str(wopl_fmb.FM_BANK_SLOTS_SMALL) in full_warn[0]
    # the most a bank can need is what the OPL3 default holds
    assert wopl_fmb.FM_BANK_SLOTS_OPL3 == 2 * wopl_fmb.FM_BANK_MAX
    assert not any("FM_BANK_E_FULL" in ln for ln in
                   wopl_fmb.check_lines("s.wopl", wopl_fmb.parse_wopl(raw_bank({(False, 0, 0): P2}))))


def test_cli_end_to_end(tmp_path, capsys):
    src, dst, back = tmp_path / "a.wopl", tmp_path / "a.fmb", tmp_path / "b.wopl"
    src.write_bytes(raw_bank({(False, 0, 0): P4, (True, 0, 36): P2}))
    wopl_fmb.main(["check", str(src)])
    assert "chip: opl3" in capsys.readouterr().out
    wopl_fmb.main(["to-fmb", str(src), str(dst)])
    assert "chip: opl3" in capsys.readouterr().out
    wopl_fmb.main(["to-wopl", str(dst), str(back), "--name=mine"])
    assert "mine" in capsys.readouterr().out
    wopl_fmb.main(["to-fmb", str(back), str(dst) + "2", f"--ref={dst}"])
    assert pathlib.Path(str(dst) + "2").read_bytes() == dst.read_bytes()
    assert wopl_fmb.read_wopl(back).melodic_meta[0].text == "mine"
    with pytest.raises(SystemExit):
        wopl_fmb.main(["to-fmb", str(dst), str(back)])		# an .fmb is not a WOPL bank


def test_bank_c():
    """to-c: every entry where the loader would put it, and 4-op refused"""
    banks = ROOT / "banks"
    data = (banks / "fatman-2op.fmb").read_bytes()
    text = wopl_fmb.bank_c(data, "g_x", "fatman-2op.fmb")
    live = wopl_fmb.load_fmb(data).live
    mel, perc = text.split("s_perc[FM_PERC_COUNT]")
    for part, is_perc, first in ((mel, False, 0), (perc, True, wopl_fmb.PERC_FIRST)):
        rows = re.findall(r"\[(\d+)\] = \{ \{ \{ (.*?) \} \}, (-?\d+), (\d+), (\d+) \},", part)
        got = {int(i) + first: (bytes(int(x, 16) for x in r.split(", ")), int(tr), int(fx), int(fl))
               for i, r, tr, fx, fl in rows}
        assert got == {i: (e.patch, e.transpose, e.fixed, e.flags)
                       for (p, i), e in live.items() if p == is_perc}
    assert "const fm_bank_t g_x = " in text and "FM_DRUMS_MELODIC" in text
    with pytest.raises(ValueError, match="4-op"):
        wopl_fmb.bank_c((banks / "fatman-4op.fmb").read_bytes(), "g_x", "x")
