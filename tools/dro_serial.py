"""Stream a .DRO capture at the board's 'opl listen', over a serial port.

    python tools/dro_serial.py PORT SONG.dro [--proto=NAME] [--arm PORT]
    python tools/dro_serial.py COM17 "Dune - Wormintr-opl3.dro" --arm COM9
    python tools/dro_serial.py COM17 --identify --arm COM9     (commands only)

By default this sends the capture's register writes and nothing else, in our own
protocol (--proto=native): 3 framed bytes, both banks, and the command page
below. --proto also speaks the two protocols of Maarten Janssen's boards, which
are what DOSBox-X's serial backends send: opl3duoboard, whose frames are byte
for byte ours without the page, and opl2board, 2 raw bytes reaching bank 0 only.
Add --burst to open as those backends do, with their 255- or 433-write reset,
so that a run can be compared against the real thing.

Why bother, when DOSBox-X is right there: a .dro is a known, repeatable OPL
stream that can be rendered offline by 'make -C host dro' for comparison, and
it needs no game to cooperate. An OPL3 capture is the only easy way to exercise
the second register bank.

--identify, --reset, --silence, --stereo and --volume send the firmware's own
command frames (the command page, fw/app/opl_listen.h), one frame each, before
the capture. That page is part of the port's protocol rather than of any chip,
so nothing but this tool and the firmware speaks it -- and --identify is the
one thing an armed port ever answers, which makes it the way to ask "is there
anything there, and what can it do?" before sending it a thing.

The page is ours, so only --proto=native has it: under opl2board the addresses
stop at 0xFF and cannot reach it at all, and under opl3duoboard an armed port
counts it 'no register here', as a real Duo would. Either way the tool says so
rather than streaming on regardless. --burst is what is left there: DOSBox-X's
opening reset, as 255 register writes rather than one frame.

Arming and stopping the listener now silence the chip at both ends by
themselves, so the usual tidy-up needs nothing here. --silence (envelopes only,
registers kept, to pick over with 'opl r') and --reset (every register to zero)
are for a stream interrupted while the listener stays armed -- ctrl-c with
--keep-armed, or DOSBox-X killed -- and for starting a run from a known state.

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


def enc_pairs(reg, val):
    """the opl2board protocol: register byte then value byte, bank 0 only
    (which is what DOSBox-X's oplemu=opl2board sends)"""
    return bytes((reg & 0xFF, val))


def enc_framed(reg, val):
    """the framed protocols -- ours and opl3duoboard, which are the same bytes
    -- as OPL3DuoBoard::write() builds them: an address and an 8-bit value in
    three bytes, bit 7 set on the first alone. Ours differs only in using more
    of the 13-bit address space than a Duo has chips for (the command page)"""
    return bytes(((reg >> 6) | 0x80, ((reg & 0x3F) << 1) | (val >> 7), val & 0x7F))


# The command page (fw/app/opl_listen.h). Commands are ADDRESSES in the same
# 13-bit space the framed form already carries, not flags in spare bits, so a
# command rides in a byte-identical frame -- which is why there is nothing to
# encode here beyond the numbers, and why only the framed form can reach them.
# 'p=1', as 'identify' reports it, was exactly the first five at these
# addresses; 'p=2' adds 'park'. They are ours: --proto=native, no one else's
# protocol.
CMD_IDENTIFY = 0x1F00		# trigger: say what this port is and what it can do
CMD_SILENCE = 0x1F01		# trigger: cut every envelope, keep the registers
CMD_RESET = 0x1F02		# trigger: every register to zero, as a fresh chip
CMD_STEREO = 0x1F10		# setting: 0 folds to mono, else stereo
CMD_VOLUME = 0x1F11		# setting: output level in dB, as a signed byte
CMD_PARK = 0x1F80		# trigger: give the port back to its console, still armed


def reset_writes(pairs):
    """the burst DOSBox-X's driver sends on connect, write for write: every
    register zeroed and every total level silenced. It is register writes, so
    it belongs to the board the bytes are shaped for, not to the protocol"""
    if pairs:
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


def answer(s, wait=0.8):
    """whatever the armed port says back. It only ever says one thing -- the
    answer to an 'identify' frame -- so anything at all arriving here is that,
    and nothing arriving is its own answer: not armed, armed '--silent', or
    firmware older than the command page."""
    out, end = bytearray(), time.perf_counter() + wait
    while time.perf_counter() < end:
        chunk = s.read(256)
        if chunk:
            out += chunk
            end = time.perf_counter() + 0.2
    return bytes(out).decode("ascii", "replace").strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port", help="the board's USB CDC port (what DOSBox-X's oplport names), "
                                 "or - with --dump")
    ap.add_argument("dro", nargs="?", help="a .DRO capture to stream (omit to send commands only)")
    ap.add_argument("--dump", metavar="FILE", help="write the wire bytes to FILE instead of a "
                                                   "port, as fast as possible (for tests)")
    # One axis, one switch. 'native' is ours (and so the only one with the
    # command page); the other two are the protocols of the boards DOSBox-X's
    # oplemu backends impersonate, which is what --burst goes with.
    ap.add_argument("--proto", choices=("native", "opl3duoboard", "opl2board"), default="native",
                    help="which protocol to speak: native (ours, the default: 3 framed "
                         "bytes, both banks, command page), opl3duoboard (the same bytes "
                         "without the page) or opl2board (2 raw bytes, bank 0 only)")
    ap.add_argument("--arm", metavar="PORT", help="board's UART console: arm the listener there")
    ap.add_argument("--keep-armed", action="store_true",
                    help="leave the listener armed afterwards (it is stopped by default, "
                         "including on ctrl-c: an armed port prints nothing)")
    ap.add_argument("--burst", action="store_true",
                    help="send DOSBox-X's opening reset burst first, write for write, as "
                         "its backends do (--reset is the one-frame version)")
    ap.add_argument("--speed", type=float, default=1.0, help="time scale (2 = twice as fast)")
    ap.add_argument("--max-gap", type=float, default=0.0,
                    help="clamp silences to this many seconds (0: keep them)")
    # The command page, in the order they are sent: ask first, then get the
    # chip to a known state, then set what belongs to the port rather than the
    # chip -- which is also why 'reset' does not undo 'stereo' or 'volume'.
    c = ap.add_argument_group("command frames (--proto=native only, one frame each)")
    c.add_argument("--identify", action="store_true",
                   help="ask what the port is and can do, and print its answer")
    c.add_argument("--reset", action="store_true",
                   help="every register to zero, as a fresh chip, in ONE frame")
    c.add_argument("--silence", action="store_true",
                   help="cut every envelope now; the registers keep their values")
    c.add_argument("--stereo", choices=("on", "off"),
                   help="stereo, or fold to mono (an OPL2 build is mono and says so)")
    c.add_argument("--volume", type=int, metavar="DB",
                   help="the board's own output level in dB, 0 loudest (the board clamps "
                        "it to the range 'identify' reports)")
    a = ap.parse_args()

    # The protocol decides which of these can be said at all, so they are
    # checked before anything is opened or streamed: refusing up front beats
    # finding out half an hour into a capture that the chip was never silenced.
    cmds = [("identify", CMD_IDENTIFY, 0)] if a.identify else []
    cmds += [("reset", CMD_RESET, 0)] if a.reset else []
    cmds += [("silence", CMD_SILENCE, 0)] if a.silence else []
    cmds += [("stereo", CMD_STEREO, 1 if a.stereo == "on" else 0)] if a.stereo else []
    cmds += [("volume", CMD_VOLUME, a.volume & 0xFF)] if a.volume is not None else []
    if a.volume is not None and not -128 <= a.volume <= 127:
        ap.error("--volume is dB in a signed byte: -128..127 (the board clamps it further)")
    if not a.dro and not (cmds or a.burst):
        ap.error("nothing to do: name a .DRO to stream, or a command to send")

    _hw, len_ms, evs = (0, 0, []) if not a.dro else read_dro(a.dro)
    # Two of the three protocols are the same bytes, so what the encoder needs
    # to know is only whether this one is framed. Whether DOSBox-X's opening
    # burst comes first is a separate question (--burst): the burst is register
    # writes, and register writes are no part of any framing.
    pairs = a.proto == "opl2board"
    burst = a.burst
    enc = enc_pairs if pairs else enc_framed
    # The page is ours, and the two reasons the others cannot have it are
    # different: opl2board's addresses stop at 0xFF, while opl3duoboard has the
    # address space but not the meaning -- a port armed for it counts the page
    # 'no register here'. Either way the answer is to name our protocol, not to
    # try harder, so this refuses rather than sending frames that go nowhere.
    if cmds and a.proto != "native":
        ap.error("--%s need%s --proto=native: %s. Drop them, or --proto=native"
                 " (--burst is a reset in plain register writes, which any protocol has)."
                 % (", --".join(n for n, _r, _v in cmds), "s" if len(cmds) == 1 else "",
                    "the 2-byte form's addresses stop at 0xFF, short of the command page"
                    if pairs else
                    "the command page is ours, and an opl3duoboard port ignores it"))
    bank1 = sum(1 for _t, b, _r, _v in evs if b)
    if a.dro:
        print("%s: %d writes, %d ms, %d of them bank 1" % (a.dro, len(evs), len_ms, bank1))
    what = [n for n, _r, _v in cmds] + (["the capture's writes"] if a.dro else [])
    what = ", ".join(what) if what else "nothing else"
    print("speaking %s (%s)%s: %s" % (a.proto, "2 raw bytes" if pairs else "3 framed bytes",
                                      ", after DOSBox-X's reset burst" if burst else "",
                                      what))
    if pairs and bank1:
        print("  WARNING: the 2-byte form cannot address bank 1; those %d writes"
              " will be dropped" % bank1)

    if a.arm and not a.dump:
        # Arming names the same protocol at the other end, by the same name:
        # nothing is sniffed, so the two have to agree (fw/app/opl_listen.h).
        cmd = "opl listen" + ("" if a.proto == "native" else " --proto=" + a.proto)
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
        if pairs and reg > 0xFF:
            dropped += 1
            return
        s.write(enc(reg, val))
        sent += 1

    def command(name, reg, val):
        """one command frame, named and shown as bytes: a command is a frame
        like any other, which is the whole point of putting them in the
        address space, and seeing the three bytes says so"""
        f = enc_framed(reg, val)
        s.write(f)
        s.flush()
        print("  %-8s %03x = %02x  ->  %s" % (name, reg, val, " ".join("%02x" % b for b in f)))

    wall0 = time.perf_counter()		# before the try: ctrl-c can land in the burst
    try:
        for name, reg, val in cmds:
            command(name, reg, val)
            if name != "identify":
                continue
            if a.dump:
                print("           (no port to answer: the frame is in the dump)")
                continue
            said = answer(s)
            # Nothing coming back is a diagnosis, not a failure of the frame:
            # the port answers only while armed and sounding (see opl_listen.h).
            print("           %s" % (said if said else
                                     "no answer: not armed, armed '--silent', or"
                                     " firmware without the command page"))
        if burst:
            for reg, val in reset_writes(pairs):
                put(reg, val)
            s.flush()
            print("reset burst: %d writes" % sent)

        t0, last_ms = time.perf_counter(), 0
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

    print("sent %d writes (%d bytes)%s in %.1f s%s"
          % (sent, sent * (2 if pairs else 3),
             " and %d command frame(s)" % len(cmds) if cmds else "", took,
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
