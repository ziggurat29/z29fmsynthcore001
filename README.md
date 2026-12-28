# z29fmsynthcore001

A portable C FM synthesizer core (OPL2/OPL3 emulation), a General MIDI layer,
MIDI file and DRO players, and the OPL wire protocol.

## Layout

| directory | contents |
|-----------|----------|
| `fmopl/`   | OPL emulation |
| `fmmidi/`  | MIDI synthesizer, instrument banks, MIDI file player |
| `fmdro/`   | DRO capture player |
| `fmplay/`  | shared player plumbing and sample-rate conversion |
| `oplport/` | OPL register protocol over serial or SysEx |
| `banks/`   | General MIDI instrument banks, with their own licence |
| `tools/`   | Python tools; `tools/render/` holds the host renderers |
| `tests/`   | host tests |

Each group directory's README describes it.

## Building

Add the sources of the groups you need to your project and put their
directories on the include path. There is no separate library build.

    make -C tools/render          # host renderers (gcc)
    tools\render\build-win.bat    # host renderers (MSVC)
    make -C tests test            # C tests and module-isolation probes
    python -m pytest tests        # Python tests

`tools/README.md` covers the Python tools.
