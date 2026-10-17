"""Play MIDI files to a MIDI output port (e.g. the board's USB-MIDI "FM Synth").

    python tools/midi_send.py SONG.mid [SONG2.mid ...] [--port NAME] [--loop]
    python tools/midi_send.py --list

Plays formats 0, 1 and 2 (format 2 files, like the Dune II ones, play their
tracks one after another, as the board's own 'play midi' does). Sends a GM
System On first, and all notes off at the end or on ctrl-c. --port picks the
first output whose name contains NAME (default: the board's name, USB_NAME in
fw/identity.mk).

Needs mido and python-rtmidi (in the venv).
"""
import argparse
import glob
import os
import sys
import time

import mido

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from identity import USB_NAME  # noqa: E402


def find_port(want):
    names = mido.get_output_names()
    for n in names:
        if want.lower() in n.lower():
            return n
    sys.exit(f'no MIDI output matching "{want}"; outputs: {", ".join(names) or "none"}')


def sequences(mf):
    """lists of messages, delta times in seconds, to play one after another"""
    tracks = mf.tracks if mf.type == 2 else [mido.merge_tracks(mf.tracks)]
    for tr in tracks:
        tempo, seq = 500000, []
        for msg in tr:
            dt = mido.tick2second(msg.time, mf.ticks_per_beat, tempo)
            if msg.type == 'set_tempo':
                tempo = msg.tempo
            seq.append((dt, msg))
        yield seq


def play(out, path):
    mf = mido.MidiFile(path)
    if mf.type == 2:
        print(f'{path}: format 2, {len(mf.tracks)} track(s) played in sequence')
    else:
        print(f'{path}: format {mf.type}, {len(mf.tracks)} track(s), {mf.length:.0f} s')
    n, t0 = 0, time.time()
    due = t0
    for seq in sequences(mf):
        for dt, msg in seq:
            due += dt
            wait = due - time.time()
            if wait > 0:
                time.sleep(wait)
            if not msg.is_meta:
                out.send(msg)
                n += 1
    print(f'  {n} messages in {time.time() - t0:.1f} s')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('files', nargs='*')
    ap.add_argument('--port', default=USB_NAME, help=f'output name (substring, default "{USB_NAME}")')
    ap.add_argument('--loop', action='store_true', help='repeat until ctrl-c')
    ap.add_argument('--list', action='store_true', help='list MIDI outputs')
    a = ap.parse_args()

    if a.list:
        for n in mido.get_output_names():
            print(n)
        return
    files = []
    for pat in a.files:		# PowerShell passes wildcards through unexpanded
        files += sorted(glob.glob(pat)) or [pat]
    if not files:
        ap.error('no MIDI files given')
    for f in files:
        if not os.path.isfile(f):
            sys.exit(f'no such file: {f}')
    name = find_port(a.port)
    print(f'output: {name}')
    with mido.open_output(name) as out:
        try:
            out.send(mido.Message('sysex', data=[0x7E, 0x7F, 0x09, 0x01]))	# GM System On
            while True:
                for f in files:
                    play(out, f)
                if not a.loop:
                    break
        except KeyboardInterrupt:
            print('\nstopped')
        finally:
            for ch in range(16):
                out.send(mido.Message('control_change', channel=ch, control=64, value=0))	# sustain off
                out.send(mido.Message('control_change', channel=ch, control=123, value=0))	# all notes off


if __name__ == '__main__':
    main()
