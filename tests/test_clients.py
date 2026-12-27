"""tools/oplsend.py and tools/midisend.py: the wire format (oplport/), checked
on fixed vectors. No device is needed; skipped without the tools' packages."""
import pathlib
import sys

import pytest

pytest.importorskip("serial")

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import oplsend  # noqa: E402


def test_crc16_is_ccitt_false():
    assert oplsend.crc16(b"123456789") == 0x29B1


def test_register_frame_has_bit_7_on_its_first_byte_only():
    assert oplsend.frame(0x1B0, 0xA5) == bytes((0x86, 0x61, 0x25))


def test_pack7_round_trips_and_stays_in_seven_bits():
    data = bytes(range(256))
    syms = oplsend.pack7(data)
    assert max(syms) < 0x80
    assert oplsend.unpack7(syms) == data


def test_packet_header_carries_the_symbol_count():
    pkt = oplsend.packet(oplsend.PKT_IDENTIFY, 5)
    assert pkt == bytes((0xF0, 3 << 1, 0x00, 0x01, 0x05))


def test_midisend_imports():
    pytest.importorskip("mido")
    import midisend
    assert midisend.SYSEX_ID == (0x7D, 0x46, 0x4D)
