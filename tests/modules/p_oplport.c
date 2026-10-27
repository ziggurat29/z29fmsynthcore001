/* Module-isolation probe: fw/core/oplport over core/stream's packing alone.
 *
 * A LINK probe, not a test (see p_fmopl.c): it decodes one frame to prove the
 * entry points are reachable and proves nothing whatever about the protocol.
 * tests/test_opl_listen.c exercises that.
 *
 * The property under guard: a whole OPL port -- the register wire format, and
 * the packets, replies and transfers that answer on the same wire -- is
 * framing and bookkeeping over a byte pipe, and knows the device only through
 * the callbacks its owner hands it. So it needs pkt7's 8-to-7 packing and
 * nothing else: no FM group, no synth, no chip, and no RTOS (which is why
 * these files are not in fw/app -- a host test, or a tool on the other end of
 * the wire, or another firmware entirely, can take this directory and talk
 * the same protocol). Nor any -D: every OPLPORT_* switch defaults to in, so
 * this link is also the check that the group arrives usable as it stands.
 * See `make -C host modules` for why the gate exists at all.
 */
#include "opl_sysex.h"
#include "opl_wire.h"

static opl_link_t g_link;
static opl_link_ops_t g_ops;	/* a port that sends but answers nothing: say only */
static uint8_t g_wire[2u + (OPL_LINK_REPLY_MAX / 7u + 1u) * 8u];
static opl_wire_t g_dec;

static bool say(const void *buf, size_t n)
{
	(void)buf;
	(void)n;
	return true;
}

static bool put(const uint8_t pkt[4])
{
	(void)pkt;
	return true;
}

/* a sink that keeps nothing and never asks the feed to stop */
static bool wrote(void *ctx, uint16_t reg, uint8_t val)
{
	(void)ctx;
	(void)reg;
	(void)val;
	return false;
}

int main(void)
{
	static const uint8_t body[2] = { OPL_LINK_IDENTIFY, 0 };
	static const uint8_t pkt[4] = { 0x04, 0xF0, OPL_SYSEX_ID0, OPL_SYSEX_ID1 };
	/* one framed write, reg 0x020 = 0x7F: b0 = (reg >> 6) | 0x80, then
	 * b1 = ((reg & 0x3F) << 1) | (val >> 7), then b2 = val & 0x7F */
	static const uint8_t frame[3] = { 0x80u, 0x40u, 0x7Fu };
	static const opl_wire_sink_t sink = { NULL, wrote };

	g_ops.say = say;
	opl_link_init(&g_link, &g_ops);
	opl_wire_init(&g_dec, OPL_PROTO_NATIVE, &sink, &g_link);
	if (opl_wire_feed(&g_dec, frame, sizeof frame) != sizeof frame)
		return 1;
	opl_wire_gap(&g_dec);		/* the caller's frame guard, with nothing owed */
	opl_wire_reset(&g_dec);
	if (opl_wire_desync(&g_dec) || opl_wire_stale(&g_dec))
		return 1;
	opl_link_start(&g_link);
	opl_link_sym(&g_link, body[0]);
	opl_link_done(&g_link);
	if (!opl_link_encode(body, sizeof body, g_wire))
		return 1;
	opl_sysex_init(&g_ops, put);
	(void)opl_sysex_usb(pkt);
	opl_sysex_pump();
	return 0;
}
