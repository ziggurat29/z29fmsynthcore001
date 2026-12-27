# tools

Host-side Python. Each tool's `--help` (or its docstring) is the full story.

| file | what it does | needs |
|------|--------------|-------|
| `wopl_fmb.py`   | instrument banks: `to-fmb`, `to-wopl`, `check`, `dump` | nothing |
| `midisend.py`   | play MIDI and send banks to a device over MIDI | mido, python-rtmidi, pyserial |
| `oplsend.py`    | drive a device's OPL port over serial, stream DRO captures | pyserial |
| `gen_tables.py` | regenerate `fmopl/fm_tables.c` | nothing |
| `render/`       | C renderers: see `render/Makefile` and `build-win.bat` | a C compiler |

    pip install -r tools/requirements.txt

`wopl_fmb.py` and `oplsend.py` are single files to copy anywhere. `midisend.py`
also imports them both, so keep the three together.

## Banks

    python tools/wopl_fmb.py to-fmb  IN.wopl OUT.fmb [--chip=opl2|opl3] [--ref=ORIG.fmb]
    python tools/wopl_fmb.py to-wopl IN.fmb OUT.wopl [--name=NAME]
    python tools/wopl_fmb.py check   IN.wopl
    python tools/wopl_fmb.py dump    BANK.fmb [--brief] [--raw] [-p LIST] [-d LIST]

WOPL is the gateway to the banks that already exist: OPL3 Bank Editor converts
most other formats to it. A WOPL file has nowhere to keep four things an
`.fmb` has (the chip byte, the melodic-drums flag, a patch's pan bits, the
per-entry flags), so when a bank goes `.fmb` -> `.wopl` -> `.fmb`,
`--ref=ORIG.fmb` puts them back and the round trip is exact.

It is a module too: `parse_fmb` / `build_fmb`, `song_paths`, `read_wopl` /
`write_wopl`, `to_fmb` / `to_wopl`.

## Talking to a device

A device built on `oplport/` answers on a serial port, on MIDI SysEx, or both.

    python tools/oplsend.py  COM23 identify
    python tools/oplsend.py  COM23 play song.dro
    python tools/midisend.py list
    python tools/midisend.py --port NAME play --bank auto song.mid

## What must follow the C code

These restate facts the C sources own, and only some are checked by tests:

- `wopl_fmb.py`: the `.fmb` constants (`fmmidi/fm_bank.h`, `fm_patch.h`,
  `fm_synth.h`), `song_paths` (`fm_bank_song_path`), `PERC_RHYTHM`
  (`s_perc_map` in `fmmidi/fm_synth.c`).
- `oplsend.py` and `midisend.py`: the framing and request codes of
  `oplport/opl_wire.h`, `opl_link.h` and `opl_sysex.h`.
