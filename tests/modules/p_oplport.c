/* Module-isolation probe: fw/core/oplport over core/stream's packing alone.
 *
 * A LINK probe, not a test (see p_fmopl.c): it decodes nothing and proves
 * nothing about the protocol. tests/test_opl_listen.c exercises that.
 *
 * The property under guard: the remote-OPL conversation -- packets, replies,
 * transfers -- is framing and bookkeeping over a byte pipe, and knows the
 * device only through the callbacks its owner hands it. So it needs pkt7's
 * 8-to-7 packing and nothing else: no FM group, no synth, and no RTOS (which
 * is why the files moved out of fw/app in the first place -- a host test can
 * link them as they are). A tool on the other end of the wire, or another
 * firmware entirely, can take this directory and talk the same protocol.
 * See `make -C host modules` for why the gate exists at all.
 */
#include "opl_sysex.h"

static opl_link_t g_link;
static opl_link_ops_t g_ops;	/* a port that sends but answers nothing: say only */
static uint8_t g_wire[2u + (OPL_LINK_REPLY_MAX / 7u + 1u) * 8u];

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

int main(void)
{
	static const uint8_t body[2] = { OPL_LINK_IDENTIFY, 0 };
	static const uint8_t pkt[4] = { 0x04, 0xF0, OPL_SYSEX_ID0, OPL_SYSEX_ID1 };

	g_ops.say = say;
	opl_link_init(&g_link, &g_ops);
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
