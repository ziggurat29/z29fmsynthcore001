# oplport -- the packet half of the OPL port protocol

**Read this first: this group is half a protocol, not all of it.**

The OPL port is a serial link that a PC (DOSBox-X's `oplemu=opl2board`, or our
own tools) writes OPL register frames to. Those frames are write-only: fire and
forget, applied in order with the music. Anything that needs an *answer* --
identify, status, diagnostics, uploading an instrument bank -- is a **packet**
instead, and packets are the only thing the port ever sends back, so both
directions speak one framing.

What lives here is that packet layer: the conversation. What does **not** live
here is the register wire format the packets share the link with. See "The
other half" below before you assume this directory is the protocol.

## Files

| file | purpose |
| --- | --- |
| `opl_link.[ch]` | one port's conversation: packet assembly, request dispatch, replies, and the chunked transfer state machine (BEGIN / DATA / END / ABORT) with its CRC and sequence checks |
| `opl_sysex.[ch]` | the same packets wrapped as MIDI System Exclusive on the USB-MIDI port, for a sender that has only MIDI; plus a reply to MIDI's own Identity Request |

## What the packet layer is

On the OPL port's wire, a packet is a register frame in the address range
`0x1C00`-`0x1FFF` whose low 10 address bits are a length:

```
b0 = 0xF0 | (N >> 6)    b1 = (N & 0x3F) << 1 | 0    then N symbols, bit 7 clear
```

The `N` symbols are the packet body, packed 8-to-7 (`core/stream/pkt7.h`), and
the body is `u8 type, u8 seq, payload`.

Requests, host to device: `IDENTIFY`, `STATUS`, `DIAG` (each answered with one
line of text), and `BEGIN` / `DATA` / `END` / `ABORT` for a transfer. Every
request but `DATA` gets **exactly one** reply: `type | 0x80`, the request's own
`seq`, a result code, then any text. An unknown type is answered with `E_TYPE`,
so a newer host degrades rather than hangs.

A transfer is `BEGIN` at seq *s*, `DATA` at *s+1*, *s+2*, ..., `END` at the
next (mod 256), carrying a CRC-16 over every `DATA` byte in order. The first
error sticks: later `DATA` is ignored and the `END` reports that error. There
is **no retransmission** -- the host starts again from `BEGIN`. `DATA` reaches
the sink a byte at a time as it is unpacked, so nothing buffers a whole packet:
the sequence catches a lost packet, the declared length catches a transfer cut
short, the CRC catches anything else.

`opl_sysex` is the same body, the same `pkt7` packing and the same decoder,
wrapped as `F0 7D 46 4D <symbols> F7` with no length (the `F7` ends it).

## The other half, which is not here

The **register wire format** is still in `fw/app/opl_listen.[ch]`:

- the 3-byte framed write and its 13-bit address field;
- the chip's own `0x000`-`0x1FF`, and `0x200`-`0x3FF` reserved for a real OPL3
  Duo's second chip;
- our command page at `0x1800`-`0x1BFF` (`0x400`-`0x17FF` is reserved and
  unused), with the packet headers above documented here starting at `0x1C00`.

It is still there because in `opl_listen.c` that decoding is entangled with
things that are not portable at all: arming and disarming the port, the 250 ms
frame guard, the byte and error counters, and FreeRTOS park/resume so the one
USB console can be a command line again. Extracting it as `opl_wire.[ch]` is
planned as its own commit; until that happens, lifting `oplport` into another
project gets you the conversation and leaves you to supply the frame decoder
that feeds it.

`core/stream/pkt7.[ch]` is a third piece, and it stayed put deliberately:
8-to-7 packing and CRC-16/CCITT-FALSE are generic (MIDI SysEx needs them as
much as our port does), so they live where other code can reach them rather
than being pulled in here. `oplport` depends on it; that is the one in-repo
dependency.

## Depends on exactly this

- `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`, `<string.h>`.
- `core/stream/pkt7.[ch]` -- the only in-tree dependency, and a deliberate one.
- No `fmopl`, no `fmmidi`, no chip and no synth. Bank images are carried as
  opaque bytes to a caller-supplied sink; what an `"FMBK"` image means is
  `fmmidi`'s business.
- No HAL, no RTOS, no board header. Where two links run on two tasks, the
  caller installs a mutex through `opl_link_set_lock()` -- two function
  pointers, no RTOS type crosses the boundary.

Build-time configuration, and here the group is **less clean than the FM
groups, measured**: both translation units are wrapped in app-level gates, and
`opl_sysex.c` reads two more macros it does not define or include a default
for. Compiling it with only `-DAPP_SYSEX=1` fails:

```
opl_sysex.c:116: error: 'APP_DEVICE' undeclared
opl_sysex.c:116: error: 'FM_OPL3' undeclared
```

| macro | needed by | effect |
| --- | --- | --- |
| `APP_OPL_LISTEN` | `opl_link.c` | 0 compiles the file to nothing |
| `APP_SYSEX` | `opl_sysex.c` | 0 compiles the file to nothing |
| `APP_DEVICE` | `opl_sysex.c` | the Identity Reply's member code: device build or full build |
| `FM_OPL3` | `opl_sysex.c` | the Identity Reply's chip byte (`0x03` or `0x02`) |

All four must be defined on the command line (or by a build header the caller
supplies). These are built facts reported in an identity reply, not behaviour,
but the build will not compile without them. A consumer lifting this group out
either defines them or trims the identity reply.

## Integration contract

The caller owns the state and drives everything.

```c
static const opl_link_sink_t k_sinks[] = { { OPL_LINK_KIND_BANK, bank_begin, bank_feed, bank_end, bank_abort } };
static const opl_link_ops_t k_ops = { my_say, my_identity, my_status, k_sinks, 1, my_diag };
static opl_link_t s_link;        /* the caller allocates it: ~720 bytes on the host */

opl_link_init(&s_link, &k_ops);  /* ops must outlive the link */
```

`opl_link_ops_t` is what the owner of the port provides: `say` sends an encoded
reply and must **never block** (on this board it drops instead);
`identity`, `status` and `diag` each write one line of text; `sinks` say where
each kind of transfer goes. Any of the text callbacks may be NULL -- a request
with no answer gets an empty line.

The decoder side is fed from whatever reads the wire (`fw/app/opl_listen.c` for
the OPL port, `opl_sysex.c` for USB-MIDI), from that link's task and no other:

```c
opl_link_start(&s_link);              /* a header was read; symbols follow */
opl_link_sym(&s_link, sym);           /* each body symbol */
opl_link_done(&s_link);               /* the body ended normally */
opl_link_cut(&s_link);                /* it ended early (a start byte, the frame guard) */
opl_link_malformed(&s_link);          /* a header no sender could have written */
opl_link_reset(&s_link);              /* arming: drop the packet, abort the transfer */
```

`opl_link_encode()` is the other direction, for a sender: header plus packed
body into a caller-supplied buffer.

Two pieces of state are **not** caller-owned, and you should know which:

- `opl_link.c` keeps one file-scope transfer owner, because the sinks are the
  *device's* and not a port's. One transfer at a time, device-wide; the most
  recent `BEGIN` wins and aborts the other port's, whose next `DATA` or `END`
  then finds `E_BUSY`. That is what stops an abandoned transfer on one port
  from locking the other out, and it is why there is a lock hook at all.
- `opl_sysex.c` is a singleton: one static link, one static reply buffer, ~1072
  bytes of bss. `opl_sysex_init(ops, put)` installs the caller's ops and a
  `put` for one USB-MIDI event packet at a time; `opl_sysex_usb(pkt)` takes a
  packet from the PC and says whether it was ours; `opl_sysex_pump()` sends
  what of a reply now fits. It runs on the USB task alone. A reply nobody
  collects waits in that buffer, and a reply due while one waits is dropped --
  nothing here ever waits for the PC.

Reference integration: `fw/app/opl_listen.c` (the OPL port's frame decoder
feeding `opl_link_*`), `fw/app/bank_rx.c` (a sink: a bank image arriving in
pieces, handed to `fm_bank_feed()`), and `tests/test_opl_listen.c`, which
exercises the whole conversation on the host. `tools/board_proto.py` is the
host-side sender.

## Measured code size

Host x86-64, gcc 13.3, `-Os`, with `-DAPP_OPL_LISTEN=1 -DAPP_SYSEX=1
-DAPP_DEVICE=0 -DFM_OPL3=1` (`size`, bytes). Indicative of relative weight, not
ARM truth; there is no `make` target for them -- `fw/core/README.md` gives the
command.

| translation unit | text | data | bss |
| --- | --- | --- | --- |
| `opl_link.c` | 2618 | 0 | 24 |
| `opl_sysex.c` | 1668 | 1 | 1072 |
| total | 4286 | 1 | 1096 |
| `core/stream/pkt7.c` (not in this group) | 364 | 0 | 0 |

`opl_link.c`'s 24 bytes of bss are the device-wide transfer owner and the lock
hooks. `opl_sysex.c`'s 1072 are its static link and reply buffer. RAM otherwise
is one `opl_link_t` per port, which the caller allocates: 720 bytes on the
host, most of it the reply text, reply body and encoded wire buffers sized by
`OPL_LINK_REPLY_MAX`.

With `APP_OPL_LISTEN=0` and `APP_SYSEX=0` both units compile to 32 bytes of
text and nothing else, which is how a board that has no OPL port pays nothing.

## Building it standalone

```sh
gcc -Os -DAPP_OPL_LISTEN=1 -DAPP_SYSEX=1 -DAPP_DEVICE=0 -DFM_OPL3=1 \
    -I fw/core/oplport -I fw/core/stream \
    -c fw/core/oplport/*.c
```

`tests/modules/p_oplport.c` is a link probe that compiles this group with only
those two `-I` paths and links it with only `oplport` and
`core/stream/pkt7.c`; `make -C host modules` builds it, with exactly the four
`-D`s above. That probe is what keeps "no chip, no synth, no RTOS in here"
true, and it is also what will need updating when the register wire format
moves out of `fw/app/opl_listen.c`. It is a link probe and is never run;
`tests/test_opl_listen.c` exercises the protocol itself.
