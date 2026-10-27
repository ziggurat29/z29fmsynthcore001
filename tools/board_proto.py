"""Our OPL port's protocol, host side: frames, packets, and a client for them.

The one Python implementation of the wire format (fw/core/oplport/opl_wire.h,
fw/core/oplport/opl_link.h); dro_serial.py and console_test.py use it rather than
keeping encoders of their own.

Two things travel on the port, told apart by their first byte (bit 7 set
marks the first byte of anything, and only that):

  frames   3 bytes: a 13-bit address and an 8-bit value. Chip registers
           (0x000-0x1FF) and our command page (0x1800-0x1BFF). Write-only:
           nothing is ever said back.
  packets  2-byte header in 0x1C00-0x1FFF whose low 10 bits are a length N,
           then N 7-bit symbols: the body, packed 8-to-7 as MIDI SysEx is.
           Everything that wants an answer is a packet, and packets are all
           the port ever sends back.

A packet's body is: u8 type, u8 seq, payload. Every request but DATA gets
one reply: type | 0x80, the same seq, a code, then any text.

'bank' sends an .fmb (fm_bank.h) as a transfer -- BEGIN, DATA..., END with a
CRC-16 over it all -- and the board uses it once the END checks out. Any
error fails the whole transfer; this tool reports it and you send it again.
The bank lives in RAM: power off and the board is back to its built-in
patches.

The same packets go as MIDI SysEx on the board's USB-MIDI port, for a
sender that has only MIDI (fw/core/oplport/opl_sysex.h): F0 7D 46 4D, the packet's
symbols without its header, F7. 7D is MIDI's non-commercial ID; "FM" says the
message is ours. Replies come back the same way on the MIDI input, so the
board's MIDI must be two-way. --midi picks that instead of a serial port.
"""
import struct
import time

# ---- the address space (fw/core/oplport/opl_wire.h) ----
CMD_PAGE = 0x1800
CMD_SILENCE = 0x1801		# trigger: cut every envelope, keep the registers
CMD_RESET = 0x1802		# trigger: every register to zero, as a fresh chip
CMD_STEREO = 0x1810		# setting: 0 folds to mono, else stereo
CMD_VOLUME = 0x1811		# setting: output level in dB, as a signed byte
CMD_PARK = 0x1880		# trigger: give the port back to its console, still armed
CMD_END = 0x1C00		# past the page: packet headers
PKT_B0 = 0xF0

# ---- packets (fw/core/oplport/opl_link.h) ----
MAX_SYMS = 1023
IDENTIFY, STATUS, DIAG, BEGIN, DATA, END, ABORT = 0x01, 0x02, 0x03, 0x10, 0x11, 0x12, 0x13
REPLY = 0x80
KIND_BANK = 1
CODES = {0: "OK", 1: "E_TYPE", 2: "E_KIND", 3: "E_SIZE", 4: "E_STATE", 5: "E_SEQ",
         6: "E_LEN", 7: "E_CRC", 8: "E_SINK", 9: "E_BUSY", 10: "E_PKT", 11: "E_ARG"}
WHY = {1: "the board does not know this request (older firmware?)",
       2: "the board takes no transfers of this kind",
       3: "too big for the board, or empty",
       4: "no transfer was open (the BEGIN was lost?)",
       5: "a packet went missing",
       6: "the board got more or fewer bytes than declared",
       7: "the data arrived corrupted",
       8: "the board refused the data",
       9: "the board cannot take it right now (audio not running?)",
       10: "a packet arrived cut short",
       11: "a request with the wrong arguments (tool bug)"}


def frame(addr, val):
    """one 3-byte frame: a write to a chip register or a command"""
    return bytes(((addr >> 6) | 0x80, ((addr & 0x3F) << 1) | (val >> 7), val & 0x7F))


def crc16(data, crc=0xFFFF):
    """CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no xorout"""
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def pack7(data):
    """8-bit bytes as 7-bit symbols: groups of up to 7, each an MSB symbol (bit
    k = bit 7 of the group's byte k) then the bytes with bit 7 cleared"""
    out = bytearray()
    for i in range(0, len(data), 7):
        g = data[i:i + 7]
        out.append(sum(((b >> 7) & 1) << k for k, b in enumerate(g)))
        out += bytes(b & 0x7F for b in g)
    return bytes(out)


def unpack7(syms):
    out, msb = bytearray(), 0
    for i, s in enumerate(syms):
        k = i % 8
        if k == 0:
            msb = s
        else:
            out.append(s | (((msb >> (k - 1)) & 1) << 7))
    return bytes(out)


def packet(body):
    """a whole packet on the wire: header, then the body packed"""
    syms = pack7(body)
    if not 1 <= len(syms) <= MAX_SYMS:
        raise ValueError("packet body of %d bytes does not fit" % len(body))
    return bytes((PKT_B0 | (len(syms) >> 6), (len(syms) & 0x3F) << 1)) + syms


def request(rtype, seq, payload=b""):
    return packet(bytes((rtype, seq & 0xFF)) + bytes(payload))


class Replies:
    """Picks reply packets out of what the port says. Anything else (there
    should be nothing else) is counted as junk rather than guessed at."""

    def __init__(self):
        self.buf = bytearray()
        self.junk = 0

    def feed(self, data):
        self.buf += data
        out = []
        while True:
            # skip to a packet header
            while self.buf and self.buf[0] < PKT_B0:
                self.buf.pop(0)
                self.junk += 1
            if len(self.buf) < 2:
                return out
            b0, b1 = self.buf[0], self.buf[1]
            if b1 & 0x81:
                self.buf.pop(0)
                self.junk += 1
                continue
            n = ((b0 & 0x0F) << 6) | (b1 >> 1)
            body = self.buf[2:2 + n]
            if any(b & 0x80 for b in body):	# cut short: resync at that byte
                cut = next(i for i, b in enumerate(body) if b & 0x80)
                del self.buf[:2 + cut]
                self.junk += 2 + cut
                continue
            if len(body) < n:
                return out
            del self.buf[:2 + n]
            body = unpack7(bytes(body))
            if len(body) >= 3:
                out.append((body[0], body[1], body[2], bytes(body[3:])))
            else:
                self.junk += 2 + n


class LinkError(Exception):
    pass


class Link:
    """A client for the port. 'port' is any object with write, read and flush: a
    pyserial port (timeout 0 is fine), or board_port.MidiPort; every request
    waits for its own reply, by type and seq."""

    def __init__(self, port, timeout=1.0):
        self.s = port
        self.timeout = timeout
        self.seq = 0
        self.rx = Replies()

    def _next(self):
        s = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return s

    def send(self, rtype, payload=b"", seq=None):
        seq = self._next() if seq is None else seq
        self.s.write(request(rtype, seq, payload))
        return seq

    def wait(self, rtype, seq, timeout=None):
        """(code, text bytes) of the reply to (rtype, seq); LinkError on silence"""
        end = time.perf_counter() + (self.timeout if timeout is None else timeout)
        while time.perf_counter() < end:
            for t, q, code, rest in self.rx.feed(self.s.read(512)):
                if t == rtype | REPLY and q == seq:
                    return code, rest
            time.sleep(0.002)
        raise LinkError("no answer to %s (seq %d): not our port, not armed, armed"
                        " '--silent', or firmware older than packets (p=4)"
                        % ({IDENTIFY: "identify", STATUS: "status", DIAG: "diag", BEGIN: "BEGIN",
                            END: "END", ABORT: "ABORT"}.get(rtype, "0x%02x" % rtype), seq))

    def ask(self, rtype, payload=b""):
        seq = self.send(rtype, payload)
        self.s.flush()
        return self.wait(rtype, seq)

    def text(self, rtype):
        code, rest = self.ask(rtype)
        if code:
            raise LinkError("%s: %s" % (CODES.get(code, code), WHY.get(code, "")))
        return rest.decode("ascii", "replace")

    def identify(self):
        return self.text(IDENTIFY)

    def status(self):
        return self.text(STATUS)

    def diag(self):
        """memory, every stack and buffer at its high-water mark (sys/diag.h);
        an empty line from a build that has no report, E_TYPE from one older"""
        return self.text(DIAG)

    def transfer(self, kind, data, chunk=128, progress=None):
        """send data as one transfer; returns None on success, else
        (code name, explanation, any text the board added)"""
        seq = self.send(BEGIN, struct.pack("<BI", kind, len(data)))
        self.s.flush()
        code, rest = self.wait(BEGIN, seq)
        if code:
            return CODES.get(code, code), WHY.get(code, ""), rest.decode("ascii", "replace")
        for off in range(0, len(data), chunk):
            self.send(DATA, data[off:off + chunk])
            if progress:
                progress(min(off + chunk, len(data)), len(data))
        seq = self.send(END, struct.pack("<H", crc16(data)))
        self.s.flush()
        code, rest = self.wait(END, seq, timeout=self.timeout + 2.0)
        if code:
            return CODES.get(code, code), WHY.get(code, ""), rest.decode("ascii", "replace")
        return None

    def release(self, kind):
        """let the board go back to its built-in patches: a transfer begun and
        then aborted at once, which hands the sink's store back empty (the
        BEGIN makes it let go, fw/app/bank_rx.c bank_begin, and the ABORT
        leaves it that way, bank_abort). Same shape as a failed transfer, which
        the board is built to survive.

        The declared length is 1 rather than 0 because opl_link.c's do_begin
        answers E_SIZE to a zero-length BEGIN before the sink ever sees it. No
        DATA follows either way, so nothing is written.

        Returns None on success, else (code name, explanation, board's text)."""
        seq = self.send(BEGIN, struct.pack("<BI", kind, 1))
        self.s.flush()
        code, rest = self.wait(BEGIN, seq)
        if code:
            return CODES.get(code, code), WHY.get(code, ""), rest.decode("ascii", "replace")
        seq = self.send(ABORT)
        self.s.flush()
        code, rest = self.wait(ABORT, seq)
        if code:
            return CODES.get(code, code), WHY.get(code, ""), rest.decode("ascii", "replace")
        return None


# ---- the same packets as SysEx (fw/core/oplport/opl_sysex.h) ----
SYSEX_ID = bytes((0x7D, 0x46, 0x4D))


def sysex_of(pkt):
    """a whole packet (header + symbols) -> the SysEx's data, F0 and F7 left
    out (as mido wants it)"""
    n = ((pkt[0] & 0x0F) << 6) | (pkt[1] >> 1)
    if pkt[0] < PKT_B0 or len(pkt) != 2 + n:
        raise ValueError("not one whole packet")
    return SYSEX_ID + bytes(pkt[2:])


def packet_of_sysex(data):
    """a SysEx's data (no F0/F7) -> the packet it carries, None if not ours"""
    data = bytes(data)
    if not data.startswith(SYSEX_ID):
        return None
    syms = data[len(SYSEX_ID):]
    if not 1 <= len(syms) <= MAX_SYMS:
        return None
    return bytes((PKT_B0 | (len(syms) >> 6), (len(syms) & 0x3F) << 1)) + syms
