# Instrument banks

General MIDI banks in the `.fmb` format that `fmmidi/fm_bank.h` loads. Both
hold 128 programs and 47 drum notes (GM 35..81).

| file | chip | instruments | size | pool entries |
|------|------|-------------|------|--------------|
| `fatman-2op.fmb` | OPL2 or OPL3 | 175 two-operator | 2808 bytes | 175 |
| `fatman-4op.fmb` | OPL3 only | 174 four-operator, 1 two-operator | 4726 bytes | 349 |

**Which one.** The 4-op bank has the fuller sound, at two costs. It needs a
pool of at least 349 entries (`FM_BANK_SLOTS_MAX`), and a build with
`FM_OPL3=0` refuses it. A four-operator note also takes two of the chip's 18
voices, and one chip plays at most six such notes at once, so busy songs steal
voices much sooner than with the 2-op bank.

## Using a bank

Neither is built into the core. Load one with `fm_bank_load()` from wherever
your project keeps it: a file, or a copy linked into the program. A 2-op bank
can also be built in as a const table, which needs no loader and no RAM:

    python tools/wopl_fmb.py to-c banks/fatman-2op.fmb my_bank.c --symbol g_my_bank

The host
renderer takes one on its command line:

    mid_render song.mid song.wav -b banks/fatman-4op.fmb

It is built to play across three chips (`FM_SYNTH_CHIPS`), which removes nearly
all of the 4-op bank's voice stealing. A device with one chip can be heard with
`FM_SYNTH_CHIPS=1`.

## Where they come from

They are The Fat Man's General MIDI sets, by K. Weston Phelan and George
Alistair Sanger, under the MIT licence: see `LICENSE-TheFatMan.txt`. That
notice must stay with the banks, including in a product that embeds one.

The sources are `fm_banks/wopl_files/fatman-2op.wopl` and `fatman-4op.wopl`
from [libADLMIDI](https://github.com/Wohlstand/libADLMIDI) at commit
`117a2d7506ec`, converted with:

    python tools/wopl_fmb.py to-fmb fatman-2op.wopl fatman-2op.fmb
    python tools/wopl_fmb.py to-fmb fatman-4op.wopl fatman-4op.fmb

A `.wopl` file is what
[OPL3 Bank Editor](https://github.com/Wohlstand/OPL3BankEditor) edits, and
`wopl_fmb.py to-wopl` goes the other way, so a bank can be taken out, edited,
auditioned and converted back.
