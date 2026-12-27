"""tools/wopl_fmb.py: an .fmb bank decoded to text as the loader (fm_bank.c)
and the synth (fm_synth.c, fm_opl.c) see it. Every bank here is built by
tools/wopl_fmb.py build_fmb, so nothing outside git is needed."""
import pathlib
import sys

import pytest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import wopl_fmb  # noqa: E402


def patch(mchar=0x01, cchar=0x01, mtl=0x10, ctl=0x00, mardr=0xF2, cardr=0xF3,
          mslrr=0x45, cslrr=0x56, mwave=0, cwave=0, fbcnt=0x00):
    """11 bytes in SBI order (fm_patch.h)"""
    return bytes((mchar, cchar, mtl, ctl, mardr, cardr, mslrr, cslrr, mwave, cwave, fbcnt))


def run(entries, flags=0, chip=wopl_fmb.CHIP_OPL3, **kw):
    lines = []
    wopl_fmb.dump('t.fmb', wopl_fmb.build_fmb(flags, chip, entries), out=lines.append, **kw)
    return lines


def block(lines, label):
    """the lines of one instrument's full listing, its label line first"""
    i = next(i for i, ln in enumerate(lines) if ln.startswith(label))
    out = [lines[i]]
    for ln in lines[i + 1:]:
        if not ln.strip():
            break
        out.append(ln)
    return out


def roles(blk):
    """the role column of an instrument's operator rows"""
    return [ln.split()[1] for ln in blk if ln.split() and ln.split()[0].isdigit()]


def test_operator_fields_decode():
    # op 1: tremolo + sustain + mult 2, KSL reg 1 (3 dB/oct) TL 20, AR 15 DR 2,
    # SL 4 RR 5, waveform 6 (OPL3 square); feedback 5, FM
    r = patch(mchar=0xA2, mtl=0x40 | 20, mardr=0xF2, mslrr=0x45, mwave=6, fbcnt=5 << 1)
    blk = block(run([(False, 0, r, 0, 0)]), 'prog   0')
    assert '2-op FM 1>2' in blk[1] and 'feedback 5' in blk[1]
    op1 = blk[3].split()
    # op role mult AR DR SL RR TL -dB KSL wave name TVSK
    assert op1 == ['1', 'mod', '2', '15', '2', '4', '5', '20', '15.00', '3', '6', 'square', 'T.S.']


def test_ksl_register_order_is_not_monotonic():
    # register value 1 = 3 dB/oct, 2 = 1.5, 3 = 6 (fm_opl.c s_ksl_shift)
    assert wopl_fmb.KSL == ('0', '3', '1.5', '6')


def test_additive_two_op_both_heard():
    blk = block(run([(False, 5, patch(fbcnt=0x01), 0, 0)]), 'prog   5')
    assert '2-op AM 1 + 2' in blk[1]
    assert roles(blk) == ['car', 'car']


@pytest.mark.parametrize('cnt1, cnt2, name, want', [
    (0, 0, 'FM-FM', ['mod', 'mod', 'mod', 'car']),
    (0, 1, 'FM-AM', ['mod', 'car', 'mod', 'car']),
    (1, 0, 'AM-FM', ['car', 'mod', 'mod', 'car']),
    (1, 1, 'AM-AM', ['car', 'mod', 'car', 'car']),
])
def test_four_op_algorithm_and_carriers(cnt1, cnt2, name, want):
    r = patch(fbcnt=cnt1) + patch(fbcnt=cnt2)
    blk = block(run([(False, 9, r, 0, 0)]), 'prog   9')
    assert f'4-op {name}' in blk[1]
    assert roles(blk) == want


def test_pool_counts_four_op_twice_and_pool_fit():
    four = patch() + patch()
    es = [(False, i, four, 0, 0) for i in range(88)]		# 176 pool entries
    head = run(es, brief=True)
    assert head[3] == '  pool: 176 entries -- fits a 350-entry pool, REFUSED by a 175-entry pool'
    head = run(es[:87] + [(False, 87, patch(), 0, 0)], brief=True)	# 175
    assert 'fits a 175-entry pool' in head[3]


def test_repeat_same_size_reuses_other_size_allocates():
    four = patch() + patch()
    # same size: the later entry wins, no more pool
    lines = run([(False, 1, patch(mchar=0x01), 0, 0), (False, 1, patch(mchar=0x07), 0, 0)])
    assert '  pool: 1 entries' in lines[3]
    assert block(lines, 'prog   1')[3].split()[2] == '7'	# the later one's mult
    assert any('entry 1 replaces entry 0' in ln and 'another size' not in ln for ln in lines)
    # other size: fresh entries, the old one stays allocated (put_entry)
    lines = run([(False, 1, patch(), 0, 0), (False, 1, four, 0, 0)])
    assert '  pool: 3 entries' in lines[3]
    assert any('its 1 pool entry stays allocated' in ln for ln in lines)


def test_opl2_bank_masks_like_the_loader():
    r = patch(mwave=6, cwave=1, fbcnt=0x30 | 0x02)		# pan bits + waveform 6
    lines = run([(False, 2, r, 0, 0)], chip=wopl_fmb.CHIP_OPL2)
    blk = block(lines, 'prog   2')
    assert 'pan' not in blk[1]					# an OPL2 bank has no pan
    assert blk[3].split()[10:12] == ['2', 'abs-sine']		# 6 & 3
    assert any('masks its OPL3-only bits' in ln for ln in lines)
    assert not any('refuses it' in ln for ln in lines)


def test_opl3_pan_bits():
    for bits, word in ((0, 'CC10'), (0x10, 'left'), (0x20, 'right'), (0x30, 'centre')):
        assert f'pan {word}' in block(run([(False, 0, patch(fbcnt=bits), 0, 0)]), 'prog   0')[1]


def test_rhythm_mode_drums():
    es = [(True, 36, patch(), 0, 0), (True, 38, patch(), 0, 40), (True, 71, patch(), 0, 0),
          (True, 49, patch() + patch(), 0, 0)]
    lines = run(es)						# flags 0: rhythm mode
    assert 'OPL rhythm mode' in lines[1]
    bd = block(lines, 'drum  36')
    assert 'rhythm mode: bass drum, operators 1-2' in bd[1] and roles(bd) == ['mod', 'car']
    sd = block(lines, 'drum  38')
    assert 'rhythm mode: snare, operator 1 only' in sd[1] and roles(sd) == ['slot', '-']
    assert 'fixed E2 (40)' in sd[1]
    assert roles(block(lines, 'drum  49')) == ['slot', '-', '-', '-']	# 4-op: ops 3-4 unused
    assert 'no drum, silent' in block(lines, 'drum  71')[1]
    assert any('drum  71' in ln and 'plays nothing' in ln for ln in lines)
    # the melodic-drums flag: no rhythm talk at all
    lines = run(es, flags=wopl_fmb.F_MELODIC_DRUMS)
    assert not any('rhythm mode:' in ln or 'plays nothing' in ln for ln in lines)


def test_four_op_second_half_pan_and_feedback_flagged():
    lines = run([(False, 0, patch() + patch(fbcnt=0x10 | (3 << 1)), 0, 0)])
    assert any('operators 3-4 carry pan bits' in ln for ln in lines)
    assert any('operators 3-4 carry feedback 3' in ln for ln in lines)


def test_fixed_note_bit7_and_flags():
    lines = run([(False, 0, patch(), -12, 0x80 | 60, wopl_fmb.FM_INSTR_CARRIER_LEVEL | 0x40)])
    blk = block(lines, 'prog   0')
    assert 'transpose -12' in blk[1] and 'fixed C4 (60)' in blk[1] and 'carrier-level' in blk[1]
    assert any('bit 7 masked off on load -> 60' in ln for ln in lines)
    assert any('has bits nothing reads' in ln for ln in lines)


def test_refuses_what_the_loader_refuses():
    with pytest.raises(ValueError, match='FM_BANK_E_ENTRY'):
        run([(True, 34, patch(), 0, 0)])			# below GM drum 35
    img = bytearray(wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL3, [(False, 0, patch() + patch(), 0, 0)]))
    img[8] = wopl_fmb.CHIP_OPL2			# a v2 header's chip byte: a 4-op entry in an OPL2 bank
    with pytest.raises(ValueError, match='FM_BANK_E_ENTRY'):
        wopl_fmb.load_fmb(bytes(img))
    img[8] = 1					# dual OPL2: no such bank chip
    with pytest.raises(ValueError, match='FM_BANK_E_CHIP'):
        wopl_fmb.load_fmb(bytes(img))


def test_trailing_bytes_warned():
    img = wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL3, [(False, 0, patch(), 0, 0)]) + b'\0\0\0'
    lines = []
    wopl_fmb.dump('t.fmb', img, out=lines.append)
    assert any('3 byte(s) after the last entry' in ln for ln in lines)


def test_filters():
    es = [(False, 0, patch(), 0, 0), (False, 30, patch(), 0, 0), (True, 36, patch(), 0, 0)]
    lines = run(es, brief=True, progs={30})
    assert [ln.split()[1] for ln in lines if ln.startswith(('prog', 'drum'))] == ['30']
    lines = run(es, brief=True, drums={36})
    assert [ln.split()[1] for ln in lines if ln.startswith(('prog', 'drum'))] == ['36']
    assert wopl_fmb.parse_list('0-2,30', 0, 127) == {0, 1, 2, 30}
    assert len(wopl_fmb.parse_list('all', 35, 81)) == wopl_fmb.PERC_COUNT
    with pytest.raises(ValueError):
        wopl_fmb.parse_list('120-130', 0, 127)


def test_raw_shows_file_bytes_not_masked():
    r = patch(fbcnt=0x32)
    lines = run([(False, 0, r, 0, 0)], chip=wopl_fmb.CHIP_OPL2, raw=True)
    assert '  raw: ' + ' '.join(f'{b:02x}' for b in r) in lines


def test_main_cli(tmp_path, capsys):
    p = tmp_path / 'b.fmb'
    p.write_bytes(wopl_fmb.build_fmb(0, wopl_fmb.CHIP_OPL3, [(False, 0, patch(), 0, 0)]))
    wopl_fmb.main(['dump', str(p), '--brief'])
    assert 'Acoustic Grand Piano' in capsys.readouterr().out
    with pytest.raises(SystemExit):
        wopl_fmb.main(['dump', str(p), '-p', '999'])
