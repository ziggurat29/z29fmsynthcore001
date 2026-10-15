"""WOPL instrument banks (Wohlstand's OPL3 bank, as written by OPL3BankEditor
and read by libADLMIDI): parse and serialise, byte for byte.

    import wopl
    b = wopl.read('Earthsieg.wopl')
    wopl.write('copy.wopl', b)        # the same bytes back, v1 / v2 / v3 alike

The format (this is the one place in the repo that spells it out; note the
mixed endianness -- the version is little-endian and every other multi-byte
field in the whole format is big-endian):

    header, 19 bytes:  magic "WOPL3-BANK" + a NUL (11 bytes), u16 LE version,
                       u16 BE melodic bank count, u16 BE percussion bank
                       count, u8 global flags (G_*), u8 volume model
    version >= 2:      one 34-byte bank-meta record per bank -- a 32-byte
                       NUL-padded name, u8 bank LSB, u8 bank MSB -- all the
                       melodic banks first, then the percussion ones
    instruments:       128 per bank, all the melodic banks' first, then the
                       percussion banks'; 62 bytes in version 1 and 2, 66
                       from version 3 (the two extra fields are the delays)

    instrument:  32-byte NUL-padded name, s16 BE note offset of voice 1,
                 s16 BE note offset of voice 2, s8 velocity offset, s8
                 second-voice detune, u8 percussion key number, u8 mode
                 (M_*), u8 feedback/connection of voice 1 (the channel's 0xC0
                 register byte), u8 of voice 2, four 5-byte operators (0x20
                 AVEKM, 0x40 KSL/TL, 0x60 AR/DR, 0x80 SL/RR, 0xE0 waveform),
                 and from version 3 u16 BE key-on and u16 BE key-off delay,
                 both in ms.

The operator order is the surprise: the carrier of a voice comes before its
modulator (OP_CARRIER1, OP_MODULATOR1, OP_CARRIER2, OP_MODULATOR2), where
SBI / .fmb patches (fm_patch.h) interleave modulator first. Checked against
OPL3BankEditor's own Bank_Examples: d3dtimbr.tmb (Apogee TMB, plain SBI
order) against d3dtimbr-modded.wopl for voice 1, and for voice 2 against the
level operator 4 carries (it is the only operator the output hears) in the
true 4-op instruments of the example banks.

Names are kept as raw 32-byte fields, not str, so whatever follows the NUL
round-trips; pad_name() builds one. Anything past the last instrument is
kept in Bank.tail, so serialise() is exact even for a file with a surprise
in it.
"""
import struct
from dataclasses import dataclass, field

MAGIC = b'WOPL3-BANK\x00'
HDR_LEN = 19
META_LEN = 34
INSTR_LEN = 62			# version 1 and 2
INSTR_LEN3 = 66			# version 3: two key delays on the end
BANK_INSTRS = 128
NAME_LEN = 32
MAX_VERSION = 3

# header global flags
G_DEEP_TREMOLO = 0x01
G_DEEP_VIBRATO = 0x02

# instrument mode byte
M_4OP = 0x01			# 4-operator (with M_PSEUDO4OP: two 2-op voices instead)
M_PSEUDO4OP = 0x02		# a second, detuned 2-op voice in unison (needs M_4OP too)
M_BLANK = 0x04			# an empty slot, not an instrument
M_RHYTHM = 0x38			# rhythm-mode drum type: RM_* << 3

# rhythm-mode drum type, (mode & M_RHYTHM) >> 3
RM_NONE, RM_BASS_DRUM, RM_SNARE, RM_TOM_TOM, RM_CYMBAL, RM_HI_HAT = range(6)

# operator slots, in file order
OP_CARRIER1, OP_MODULATOR1, OP_CARRIER2, OP_MODULATOR2 = range(4)

_OPS_AT = 42			# an instrument's first operator byte
_INSTR_FIELDS = struct.Struct('>hhbbBBBB')	# note offsets .. fbconn2
_DELAYS = struct.Struct('>HH')


def instr_len(version):
    """an instrument record's size in bytes in a file of this version"""
    return INSTR_LEN3 if version >= 3 else INSTR_LEN


def pad_name(text):
    """a 32-byte NUL-padded name field from a str or bytes"""
    b = text.encode('utf-8') if isinstance(text, str) else bytes(text)
    return b[:NAME_LEN].ljust(NAME_LEN, b'\x00')


def name_text(field_bytes):
    """a name field as str, up to the first NUL"""
    return bytes(field_bytes).split(b'\x00', 1)[0].decode('utf-8', 'replace')


@dataclass
class Operator:
    """one operator's five register bytes"""
    avekm: int = 0		# 0x20: AM, VIB, EGT, KSR, MULT
    ksltl: int = 0		# 0x40: KSL, TL
    ardr: int = 0		# 0x60: AR, DR
    slrr: int = 0		# 0x80: SL, RR
    wave: int = 0		# 0xE0: waveform

    def pack(self):
        return bytes((self.avekm, self.ksltl, self.ardr, self.slrr, self.wave))

    @classmethod
    def unpack(cls, d, at):
        return cls(*d[at:at + 5])


@dataclass
class Instrument:
    name: bytes = b'\x00' * NAME_LEN
    note_offset1: int = 0		# semitones, voice 1
    note_offset2: int = 0		# semitones, voice 2 (pseudo-4op)
    velocity_offset: int = 0
    detune: int = 0			# voice 2's fine detune (pseudo-4op)
    perc_key: int = 0			# percussion key number: the fixed note
    mode: int = 0			# M_*
    fbconn1: int = 0			# voice 1's 0xC0 register byte
    fbconn2: int = 0			# voice 2's
    ops: list = field(default_factory=lambda: [Operator() for _ in range(4)])
    delay_on: int = 0			# ms, version >= 3
    delay_off: int = 0

    @property
    def blank(self):
        return bool(self.mode & M_BLANK)

    @property
    def four_op(self):
        """a true 4-operator instrument (one 4-op voice)"""
        return bool(self.mode & M_4OP) and not self.mode & M_PSEUDO4OP

    @property
    def pseudo_four_op(self):
        """two 2-operator voices in unison, the second detuned"""
        return self.mode & (M_4OP | M_PSEUDO4OP) == M_4OP | M_PSEUDO4OP

    @property
    def rhythm(self):
        """RM_*: the rhythm-mode drum this instrument is, or RM_NONE"""
        return (self.mode & M_RHYTHM) >> 3

    @property
    def text(self):
        return name_text(self.name)

    def pack(self, version):
        d = (pad_name(self.name)
             + _INSTR_FIELDS.pack(self.note_offset1, self.note_offset2, self.velocity_offset,
                                  self.detune, self.perc_key, self.mode, self.fbconn1, self.fbconn2)
             + b''.join(op.pack() for op in self.ops))
        if version >= 3:
            d += _DELAYS.pack(self.delay_on, self.delay_off)
        return d

    @classmethod
    def unpack(cls, d, at, version):
        n1, n2, vo, dt, pk, mode, fb1, fb2 = _INSTR_FIELDS.unpack_from(d, at + NAME_LEN)
        ops = [Operator.unpack(d, at + _OPS_AT + 5 * k) for k in range(4)]
        on, off = _DELAYS.unpack_from(d, at + INSTR_LEN) if version >= 3 else (0, 0)
        return cls(bytes(d[at:at + NAME_LEN]), n1, n2, vo, dt, pk, mode, fb1, fb2, ops, on, off)


@dataclass
class BankMeta:
    """one bank's name and MIDI bank select (CC0 / CC32); version >= 2 only"""
    name: bytes = b'\x00' * NAME_LEN
    lsb: int = 0
    msb: int = 0

    @property
    def text(self):
        return name_text(self.name)

    def pack(self):
        return pad_name(self.name) + bytes((self.lsb, self.msb))

    @classmethod
    def unpack(cls, d, at):
        return cls(bytes(d[at:at + NAME_LEN]), d[at + NAME_LEN], d[at + NAME_LEN + 1])


@dataclass
class Bank:
    version: int = MAX_VERSION
    global_flags: int = 0		# G_*
    volume_model: int = 0
    melodic_meta: list = field(default_factory=list)	# [BankMeta] per melodic bank
    percussion_meta: list = field(default_factory=list)
    melodic: list = field(default_factory=list)		# [[Instrument] * 128] per melodic bank
    percussion: list = field(default_factory=list)
    tail: bytes = b''			# anything past the last instrument

    def all_instruments(self):
        """(percussion?, bank number, slot 0..127, instrument) over the whole file"""
        for perc, banks in ((False, self.melodic), (True, self.percussion)):
            for n, b in enumerate(banks):
                for i, ins in enumerate(b):
                    yield perc, n, i, ins


def new_bank(version=MAX_VERSION, melodic=1, percussion=1):
    """a bank of empty (all-zero, not M_BLANK) instruments"""
    return Bank(version=version,
                melodic_meta=[BankMeta() for _ in range(melodic)],
                percussion_meta=[BankMeta() for _ in range(percussion)],
                melodic=[[Instrument() for _ in range(BANK_INSTRS)] for _ in range(melodic)],
                percussion=[[Instrument() for _ in range(BANK_INSTRS)] for _ in range(percussion)])


def parse(data):
    """a .wopl image -> Bank; ValueError on anything this code cannot put back"""
    if len(data) < HDR_LEN or data[:len(MAGIC)] != MAGIC:
        raise ValueError('not a WOPL bank (bad magic)')
    version = struct.unpack_from('<H', data, len(MAGIC))[0]	# the one little-endian field
    nmel, nperc = struct.unpack_from('>HH', data, 13)
    if not 1 <= version <= MAX_VERSION:
        raise ValueError(f'WOPL version {version}: this code knows 1..{MAX_VERSION}')
    b = Bank(version=version, global_flags=data[17], volume_model=data[18])
    at = HDR_LEN
    if version >= 2:
        if len(data) < at + META_LEN * (nmel + nperc):
            raise ValueError('WOPL bank truncated in the bank-meta records')
        for metas, n in ((b.melodic_meta, nmel), (b.percussion_meta, nperc)):
            for _ in range(n):
                metas.append(BankMeta.unpack(data, at))
                at += META_LEN
    else:
        b.melodic_meta = [BankMeta() for _ in range(nmel)]
        b.percussion_meta = [BankMeta() for _ in range(nperc)]
    isz = instr_len(version)
    end = at + isz * BANK_INSTRS * (nmel + nperc)
    if len(data) < end:
        raise ValueError(f'WOPL bank truncated: {len(data)} bytes, {end} for '
                         f'{nmel} melodic + {nperc} percussion bank(s)')
    for banks, n in ((b.melodic, nmel), (b.percussion, nperc)):
        for _ in range(n):
            banks.append([Instrument.unpack(data, at + isz * i, version) for i in range(BANK_INSTRS)])
            at += isz * BANK_INSTRS
    b.tail = bytes(data[end:])
    return b


def serialise(b):
    """Bank -> a .wopl image (the same bytes parse() was given)"""
    nmel, nperc = len(b.melodic), len(b.percussion)
    if b.version >= 2 and (len(b.melodic_meta) != nmel or len(b.percussion_meta) != nperc):
        raise ValueError('one bank-meta record per bank is needed from version 2')
    for banks in (b.melodic, b.percussion):
        if any(len(x) != BANK_INSTRS for x in banks):
            raise ValueError(f'every bank holds exactly {BANK_INSTRS} instruments')
    out = [MAGIC, struct.pack('<H', b.version), struct.pack('>HH', nmel, nperc),
           bytes((b.global_flags, b.volume_model))]
    if b.version >= 2:
        out += [m.pack() for m in b.melodic_meta + b.percussion_meta]
    out += [ins.pack(b.version) for bank in b.melodic + b.percussion for ins in bank]
    out.append(b.tail)
    return b''.join(out)


def read(path):
    with open(path, 'rb') as f:
        return parse(f.read())


def write(path, bank):
    with open(path, 'wb') as f:
        f.write(serialise(bank))
