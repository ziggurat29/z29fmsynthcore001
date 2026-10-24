"""The two ways to reach the board: its USB CDC serial port, or its USB-MIDI port
as SysEx. Both look like a serial port to board_proto.Link."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_proto import LinkError, packet_of_sysex, sysex_of  # noqa: E402


def pick_port(names, want, what="output"):
    """The first of 'names' that contains 'want', ignoring case.

    The one matcher for MIDI port names, used by MidiPort below and by
    midi_send.py's player, so that a --port which plays is also a --port which
    can take a transfer: they disagreed once (substring here, prefix there),
    which only showed up when one tool did both."""
    for n in names:
        if want.lower() in n.lower():
            return n
    raise LinkError("no MIDI %s port matching %r (have: %s)"
                    % (what, want, ", ".join(names) or "none"))


class MidiPort:
    """The board's USB-MIDI port, looking like the serial one to Link: write()
    takes packets and sends each as our SysEx, read() gives back the replies
    that came as SysEx, as packets. 'name' matches any part of the port's
    name (Windows numbers them: 'FM Synth 1' out, 'FM Synth 0' in)."""

    def __init__(self, name):
        import mido

        self.mido = mido
        self.out = mido.open_output(pick_port(mido.get_output_names(), name, "output"))
        try:
            self.inp = mido.open_input(pick_port(mido.get_input_names(), name, "input"))
        except Exception:
            self.out.close()
            raise
        self.buf = bytearray()
        # MEASURED (2026-10-16, Windows 11, Windows MIDI Services): a request
        # sent at once after opening the input gets its reply lost -- the
        # input is not listening yet, and nothing queues it. 20 ms was enough
        # every time; 0 never was.
        time.sleep(0.05)

    def write(self, data):
        data = bytes(data)
        while data:
            n = 2 + (((data[0] & 0x0F) << 6) | (data[1] >> 1))
            self.out.send(self.mido.Message("sysex", data=sysex_of(data[:n])))
            data = data[n:]

    def read(self, n):
        for m in self.inp.iter_pending():
            if m.type == "sysex":
                p = packet_of_sysex(m.data)
                if p:
                    self.buf += p
        out, self.buf = bytes(self.buf[:n]), self.buf[n:]
        return out

    def flush(self):
        pass

    def close(self):
        self.inp.close()
        self.out.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def open_port(name):
    import serial
    # DTR down, as DOSBox-X leaves it: an armed port must not care
    s = serial.Serial(name, 115200, timeout=0, write_timeout=10)
    s.dtr = False
    return s
