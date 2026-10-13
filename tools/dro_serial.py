"""Stream a .DRO capture at the board's 'opl listen', over a serial port.

    python tools/dro_serial.py PORT SONG.dro [--opl2] [--arm PORT]
    python tools/dro_serial.py COM17 "Dune - Wormintr-opl3.dro" --arm COM9

By default this sends the capture's register writes and nothing else, in one of
the two wire formats 'opl listen' decodes: --opl3 (3 framed bytes, both banks,
the default) or --opl2 (2 raw bytes, bank 0). --oplemu instead impersonates one
of DOSBox-X's serial backends exactly -- the same bytes, plus the 255- or
433-write reset burst it opens a connection with -- so a run can be compared
against the real thing.

Why bother, when DOSBox-X is right there: a .dro is a known, repeatable OPL
stream that can be rendered offline by 'make -C host dro' for comparison, and
it needs no game to cooperate. An OPL3 capture is the only easy way to exercise
the second register bank.

Nothing silences the chip between runs (see 'What to expect' in the README), so
--reset is there to do it by hand after an interrupted stream leaves a note on.

--arm names the board's OTHER console (the UART), and if given, the tool arms
the listener there before streaming, prints 'opl listen status' after (which is
the whole measurement) and then stops it again, ctrl-c included. Arming must
happen before the reset burst, so letting the tool do it in the right order
removes the easiest mistake, and stopping it afterwards means an interrupted run
cannot leave the USB port a silent byte sink.

Needs pyserial (in the venv). Timing is the capture's own, to the millisecond.
"""
import argparse
import os
import sys
import time

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dro_split import read_dro


def enc_opl2(reg, val):
    """the 2-byte form: register byte then value byte, bank 0 only (which is
    also what DOSBox-X's oplemu=opl2board sends)"""
    return bytes((reg & 0xFF, val))


def enc_opl3(reg, val):
    """the 3-byte form, as OPL3DuoBoard::write() builds it: a 10-bit register
    and 8-bit value in three bytes, bit 7 set on the first alone (which is also
    what DOSBox-X's oplemu=opl3duoboard sends)"""
    return bytes(((reg >> 6) | 0x80, ((reg & 0x3F) << 1) | (val >> 7), val & 0x7F))


def reset_writes(proto):
    """the burst DOSBox-X's driver sends on connect, write for write: every
    register zeroed and every total level silenced"""
    if proto == "opl2":
        # OPL2AudioBoard::reset(): every register, total levels silenced
        return [(i, 0x3F if 0x40 <= i <= 0x55 else 0x00) for i in range(0xFF)]
    # Opl3DuoBoard::reset(): NEW on so bank 1 answers, both banks cleared, off again
    w = [(0x105, 0x01), (0x104, 0x00)]
    for bank in (0x000, 0x100):
        for r in range(0x20, 0xF6):
            w.append((bank + r, 0xFF if 0x40 <= r <= 0x55 else 0x00))
    return w + [(0x105, 0x00), (0x001, 0x00), (0x008, 0x00)]


def console(port, cmd, wait=1.5):
    """one command on the board's UART console; returns what it printed"""
    with serial.Serial(port, 115200, timeout=0.1) as s:
        s.dtr = s.rts = True
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write(cmd.encode("ascii") + b"\r")
        out, end = bytearray(), time.time() + wait
        while time.time() < end:
            chunk = s.read(512)
            if chunk:
                out += chunk
                end = time.time() + 0.35
    return out.decode("utf-8", "replace").replace("\r\n", "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port", help="the board's USB CDC port (what DOSBox-X's oplport names), "
                                 "or - with --dump")
    ap.add_argument("dro")
    ap.add_argument("--dump", metavar="FILE", help="write the wire bytes to FILE instead of a "
                                                   "port, as fast as possible (for tests)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--opl3", dest="mode", action="store_const", const="opl3",
                   help="3-byte framed form, both banks: the writes alone (the default)")
    g.add_argument("--opl2", dest="mode", action="store_const", const="opl2",
                   help="2-byte form, bank 0 only: the writes alone")
    g.add_argument("--oplemu", dest="mode", choices=("opl2board", "opl3duoboard"),
                   help="impersonate that DOSBox-X backend instead: the same bytes as "
                        "the matching raw mode, plus the reset burst it opens with")
    ap.set_defaults(mode="opl3")
    ap.add_argument("--arm", metavar="PORT", help="board's UART console: arm the listener there")
    ap.add_argument("--keep-armed", action="store_true",
                    help="leave the listener armed afterwards (it is stopped by default, "
                         "including on ctrl-c: an armed port prints nothing)")
    ap.add_argument("--reset", action="store_true",
                    help="send the reset burst first anyway (silences every register; "
                         "--oplemu always sends it)")
    ap.add_argument("--speed", type=float, default=1.0, help="time scale (2 = twice as fast)")
    ap.add_argument("--max-gap", type=float, default=0.0,
                    help="clamp silences to this many seconds (0: keep them)")
    a = ap.parse_args()

    _hw, len_ms, evs = read_dro(a.dro)
    # The mode is two independent things: which format the bytes take, and
    # whether DOSBox-X's opening burst comes first. Impersonating a backend is
    # just its format plus that burst -- the burst is writes, not framing.
    proto = "opl2" if a.mode in ("opl2", "opl2board") else "opl3"
    burst = a.reset or a.mode.endswith("board")
    enc = enc_opl2 if proto == "opl2" else enc_opl3
    bank1 = sum(1 for _t, b, _r, _v in evs if b)
    print("%s: %d writes, %d ms, %d of them bank 1" % (a.dro, len(evs), len_ms, bank1))
    print("sending the %s form%s" % ("2-byte" if proto == "opl2" else "3-byte framed",
                                     ", after DOSBox-X's reset burst" if burst else
                                     ", writes only"))
    if proto == "opl2" and bank1:
        print("  WARNING: the 2-byte form cannot address bank 1; those %d writes"
              " will be dropped" % bank1)

    if a.arm and not a.dump:
        cmd = "opl listen" + (" --opl2" if proto == "opl2" else "")
        print("arming on %s: %s" % (a.arm, cmd))
        sys.stdout.write("  " + console(a.arm, cmd).strip().replace("\n", "\n  ") + "\n")

    if a.dump:
        s = open(a.dump, "wb")
    else:
        # DTR down, as DOSBox-X leaves it: the firmware must not treat that as a
        # closed port while armed, and this is the only place that gets tested.
        s = serial.Serial(a.port, 115200, timeout=0, write_timeout=10)
        s.dtr = False
    sent = dropped = 0

    def put(reg, val):
        nonlocal sent, dropped
        if proto == "opl2" and reg > 0xFF:
            dropped += 1
            return
        s.write(enc(reg, val))
        sent += 1

    try:
        if burst:
            for reg, val in reset_writes(proto):
                put(reg, val)
            s.flush()
            print("reset burst: %d writes" % sent)

        t0, last_ms, wall0 = time.perf_counter(), 0, time.perf_counter()
        for t_ms, bank, reg, val in evs:
            gap = (t_ms - last_ms) / 1000.0
            if a.max_gap and gap > a.max_gap:
                t0 -= gap - a.max_gap          # shift the clock, keep later timing
            last_ms = t_ms
            if not a.dump:
                due = t0 + (t_ms / 1000.0) / a.speed
                while True:
                    left = due - time.perf_counter()
                    if left <= 0:
                        break
                    time.sleep(min(left, 0.02))
            put((bank << 8) | reg, val)
        s.flush()
        took = time.perf_counter() - wall0
    except KeyboardInterrupt:
        took = time.perf_counter() - wall0
        print("\ninterrupted")
    finally:
        s.close()

    print("sent %d writes (%d bytes) in %.1f s%s"
          % (sent, sent * (2 if proto == "opl2" else 3), took,
             ", %d dropped (bank 1, which the 2-byte form cannot carry)" % dropped
             if dropped else ""))
    if a.arm and not a.dump:
        print(console(a.arm, "opl listen status").strip())
        # Stopping is the safe default even after ctrl-c: while armed the USB
        # port swallows input and prints nothing, so it is not obvious from the
        # other end that it is still a byte sink. The counters survive the stop,
        # so the status above (and any later 'opl dump') still reads.
        if not a.keep_armed:
            console(a.arm, "opl listen stop")
            print("listener stopped ('opl dump' still holds the capture)")


main()
