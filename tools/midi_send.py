"""Play MIDI files to a MIDI output port (e.g. the board's USB-MIDI "FM Synth").

    python tools/midi_send.py --port NAME SONG.mid [SONG2.mid ...] [--loop]
    python tools/midi_send.py --port NAME --bank auto SONG.mid [SONG2.mid ...]
    python tools/midi_send.py --port NAME --bank BANK.fmb SONG.mid [...]
    python tools/midi_send.py --list

Plays formats 0, 1 and 2 (format 2 files, like the Dune II ones, play their
tracks one after another, as the board's own 'play midi' does). Sends a GM
System On first, and all notes off at the end or on ctrl-c. --port picks the
first output whose name contains NAME, and is required: --list says what is
there. The board's own name is its product name (USB_NAME in
fw/board_identity.mk), "FM Synth" unless that was changed.

--bank sends the instrument bank a song wants before playing it, over that same
USB-MIDI port as SysEx (board_port, board_proto). 'auto' gives each song its
own sidecar <song>.fmb, else default.fmb beside it, else the board's built-in
patches -- the chain the board's own player follows (fw/app/midi_cmds.c) and
render_game.py renders with. A path instead of 'auto' plays every song with
that bank, and wins over both.

The bank is let go again when a song has none of its own and when the run ends,
ctrl-c included, which mirrors what the board does with its per-song slot. Note
that a bank sent from here lands in the standing slot instead (fw/app/main.c),
so whatever was in that slot is gone for good -- --keep-bank at least leaves
the last one we sent in place.

Needs mido and python-rtmidi (in the venv).
"""
import argparse
import glob
import os
import sys
import time

import mido

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fmb  # noqa: E402
from board_port import pick_port  # noqa: E402
from board_proto import KIND_BANK, LinkError  # noqa: E402

BANK_AUTO = 'auto'		# --bank with no path: resolve one per song


def find_port(want):
    try:
        return pick_port(mido.get_output_names(), want)
    except LinkError as e:
        sys.exit(str(e))


def resolve_bank(song, bank):
    """(path or None, how) for 'song' under --bank 'bank': an explicit path
    wins outright, else sidecar, else default.fmb beside the song, else the
    board's built-in patches.

    Which names those are is fmb.song_paths' to say, which is the firmware's
    rule (fm_bank_song_path), so that a song auditioned here asks for the same
    bank it would ask for played off the board's own file tree."""
    if bank != BANK_AUTO:
        return bank, 'given'
    side, dflt = fmb.song_paths(song)
    if os.path.isfile(side):
        return side, 'sidecar'
    if os.path.isfile(dflt):
        return dflt, 'default.fmb'
    return None, 'built-in'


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


class Session:
    """The board as this tool uses it: the output we play to, and the bank slot
    if --bank was given.

    The two cannot be open at once -- a transfer goes through MidiPort, which
    opens the very output the player sends to -- so a bank change closes the
    player's output, talks, and opens it again. Reopening re-sends the GM
    System On, which costs nothing: it silences, restores channel defaults and
    clears rhythm mode, but leaves a sent bank alone (fm_synth_reset does not
    touch s->bank), so it cannot undo a push whichever order they fall in."""

    def __init__(self, want, bank, keep):
        self.want = want	# whatever the user gave --port
        self.bank = bank	# None, BANK_AUTO, or an explicit path
        self.keep = keep
        self.out = None
        self.held = None	# the bank the board is holding, as far as we know

    def output(self):
        if self.out is None:
            self.out = mido.open_output(find_port(self.want))
            self.out.send(mido.Message('sysex', data=[0x7E, 0x7F, 0x09, 0x01]))	# GM System On
        return self.out

    def close_output(self):
        if self.out is not None:
            self.out.close()
            self.out = None

    def quiet(self):
        if self.out is None:
            return
        for ch in range(16):
            self.out.send(mido.Message('control_change', channel=ch, control=64, value=0))	# sustain off
            self.out.send(mido.Message('control_change', channel=ch, control=123, value=0))	# all notes off

    def _talk(self, what):
        """what(Link) over the board's MIDI port, the player's output closed"""
        from board_port import MidiPort
        from board_proto import Link
        self.close_output()
        with MidiPort(self.want) as p:
            return what(Link(p))

    def want_bank(self, path, how):
        """have the board hold 'path' (or nothing, for None), if it does not
        hold it already"""
        if path == self.held:
            return
        if path is None:
            err = self._talk(lambda ln: ln.release(KIND_BANK))
            said = 'bank let go: built-in patches'
        else:
            with open(path, 'rb') as fh:
                data = fh.read()
            err = self._talk(lambda ln: ln.transfer(KIND_BANK, data))
            said = f'bank: {os.path.basename(path)} ({how}, {len(data)} B)'
        if err:
            sys.exit(('bank: %s -- %s %s' % err).rstrip())
        print(f'  {said}')
        self.held = path

    def give_back(self):
        """let the bank go when the run ends, unless --keep-bank"""
        if self.held is None:
            return
        if self.keep:
            print(f'  bank left on the board: {os.path.basename(self.held)}')
            return
        try:
            self.want_bank(None, 'end of run')
        except (LinkError, SystemExit, OSError) as e:
            print(f'  could not let the bank go: {e}', file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('files', nargs='*')
    ap.add_argument('--port', help='output name (substring); --list shows them')
    ap.add_argument('--loop', action='store_true', help='repeat until ctrl-c')
    ap.add_argument('--list', action='store_true', help='list MIDI outputs')
    ap.add_argument('--bank', metavar='auto|PATH',
                    help="send the bank a song wants before playing it. 'auto': the song's "
                         "own <song>.fmb, else default.fmb beside it, else the board's "
                         'built-in patches. PATH: that bank for every song, over both')
    ap.add_argument('--keep-bank', action='store_true',
                    help='when the run ends, leave the last bank on the board instead of '
                         'letting it go')
    a = ap.parse_args()

    if a.list:
        for n in mido.get_output_names():
            print(n)
        return
    if a.port is None:
        ap.error('which MIDI output? (--port NAME, or --list to see them)')
    # the bank is checked before the songs, so that '--bank song.mid' -- which
    # takes the song as the bank and leaves nothing to play -- says so, rather
    # than complaining that no songs were given
    if a.bank not in (None, BANK_AUTO):
        if os.path.splitext(a.bank)[1].lower() in ('.mid', '.midi', '.rmi'):
            ap.error(f'--bank wants a bank or the word auto, not a song ({a.bank}): '
                     "did you mean '--bank auto'?")
        if not os.path.isfile(a.bank):
            sys.exit(f'no such bank: {a.bank}')
    if a.keep_bank and a.bank is None:
        ap.error('--keep-bank says what to do with --bank, which was not given')
    files = []
    for pat in a.files:		# PowerShell passes wildcards through unexpanded
        files += sorted(glob.glob(pat)) or [pat]
    if not files:
        ap.error('no MIDI files given')
    for f in files:
        if not os.path.isfile(f):
            sys.exit(f'no such file: {f}')
    print(f'output: {find_port(a.port)}')
    s = Session(a.port, a.bank, a.keep_bank)
    try:
        while True:
            for f in files:
                if a.bank is not None:
                    s.want_bank(*resolve_bank(f, a.bank))
                play(s.output(), f)
            if not a.loop:
                break
    except KeyboardInterrupt:
        print('\nstopped')
    finally:
        s.quiet()
        s.give_back()
        s.close_output()


if __name__ == '__main__':
    main()
