/* Packets on the OPL port: requests, transfers, replies (opl_link.h). */
#include <string.h>
#include "opl_link.h"
#include "pkt7.h"

#if APP_OPL_LISTEN

#define ARGS_MAX 8u		/* the longest non-DATA payload is BEGIN's 5 */
#define STAGE 16u		/* DATA bytes collected before a sink feed */

static const opl_link_ops_t *s_ops;
static uint32_t s_ok, s_bad;

/* the packet in hand */
static bool s_in;
static pkt7_rx_t s_rx;
static uint16_t s_nbytes;	/* body bytes so far */
static uint8_t s_type, s_seq;
static uint8_t s_args[ARGS_MAX];
static uint8_t s_nargs;
static bool s_args_over;

/* the transfer, if one is open */
static struct {
	const opl_link_sink_t *sink;
	bool open;
	uint8_t err;		/* first error, sticky; OPL_LINK_OK */
	int sink_rc;		/* the sink's own error behind E_SINK */
	uint8_t next;		/* seq the next packet must have */
	uint32_t len, got;
	uint16_t crc;
	uint8_t stage[STAGE];
	uint8_t nstage;
} s_x;

static char s_text[OPL_LINK_TEXT_MAX + 1u];
static uint8_t s_body[OPL_LINK_REPLY_MAX];
static uint8_t s_wire[2u + (OPL_LINK_REPLY_MAX / 7u + 1u) * 8u];

size_t opl_link_encode(const uint8_t *body, size_t n, uint8_t *out)
{
	size_t syms = pkt7_packed_len(n);

	if (n == 0 || syms > OPL_LINK_MAX_SYMS)
		return 0;
	out[0] = (uint8_t)(0xF0u | (syms >> 6));
	out[1] = (uint8_t)((syms & 0x3Fu) << 1);
	return 2u + pkt7_pack(body, n, out + 2);
}

static void reply(uint8_t code, const char *text, size_t tn)
{
	if (!s_ops || !s_ops->say)
		return;
	while (tn && (text[tn - 1u] == '\n' || text[tn - 1u] == '\r'))
		tn--;
	if (tn > OPL_LINK_TEXT_MAX)
		tn = OPL_LINK_TEXT_MAX;
	s_body[0] = (uint8_t)(s_type | OPL_LINK_REPLY);
	s_body[1] = s_seq;
	s_body[2] = code;
	if (tn)
		memcpy(s_body + 3, text, tn);
	size_t n = opl_link_encode(s_body, 3u + tn, s_wire);

	if (n)
		(void)s_ops->say(s_wire, n);	/* dropped if the peer is not reading */
}

/* "rc=-3": the sink's own error, for E_SINK's text */
static size_t rc_text(int rc, char *buf)
{
	char tmp[12];
	size_t n = 0, k = 0;
	unsigned v = rc < 0 ? (unsigned)-rc : (unsigned)rc;

	memcpy(buf, "rc=", 3);
	n = 3;
	if (rc < 0)
		buf[n++] = '-';
	do
		tmp[k++] = (char)('0' + v % 10u);
	while ((v /= 10u) != 0);
	while (k)
		buf[n++] = tmp[--k];
	return n;
}

static void reply_code(uint8_t code)
{
	if (code == OPL_LINK_E_SINK) {
		char t[16];

		reply(code, t, rc_text(s_x.sink_rc, t));
	} else {
		reply(code, NULL, 0);
	}
}

static void x_close(void)
{
	if (s_x.open && s_x.sink && s_x.sink->abort)
		s_x.sink->abort();
	s_x.open = false;
	s_x.sink = NULL;
}

static void x_fail(uint8_t err)
{
	if (!s_x.open || s_x.err)
		return;
	s_x.err = err;
	if (s_x.sink->abort)
		s_x.sink->abort();	/* nothing half used from here on */
}

static void x_flush(void)
{
	if (s_x.nstage && s_x.open && !s_x.err) {
		int rc = s_x.sink->feed ? s_x.sink->feed(s_x.stage, s_x.nstage) : 0;

		if (rc) {
			s_x.sink_rc = rc;
			x_fail(OPL_LINK_E_SINK);
		}
	}
	s_x.nstage = 0;
}

static void x_byte(uint8_t b)
{
	if (!s_x.open || s_x.err)
		return;
	if (s_x.got >= s_x.len) {
		x_fail(OPL_LINK_E_LEN);
		return;
	}
	s_x.got++;
	s_x.crc = pkt7_crc16(s_x.crc, &b, 1);
	s_x.stage[s_x.nstage++] = b;
	if (s_x.nstage == STAGE)
		x_flush();
}

/* the seq of a packet that belongs to the open transfer */
static void x_seq(uint8_t seq)
{
	if (!s_x.open)
		return;
	if (seq != s_x.next)
		x_fail(OPL_LINK_E_SEQ);
	s_x.next = (uint8_t)(seq + 1u);
}

static void do_begin(void)
{
	if (s_nargs != 5u || s_args_over) {
		reply_code(OPL_LINK_E_ARG);
		return;
	}
	x_close();		/* a BEGIN abandons whatever was open */
	const opl_link_sink_t *sink = NULL;
	uint32_t len = (uint32_t)s_args[1] | (uint32_t)s_args[2] << 8 | (uint32_t)s_args[3] << 16
			| (uint32_t)s_args[4] << 24;

	for (unsigned i = 0; s_ops && i < s_ops->nsinks; i++)
		if (s_ops->sinks[i].kind == s_args[0])
			sink = &s_ops->sinks[i];
	if (!sink) {
		reply_code(OPL_LINK_E_KIND);
		return;
	}
	if (len == 0) {
		reply_code(OPL_LINK_E_SIZE);
		return;
	}
	int rc = sink->begin ? sink->begin(len) : OPL_LINK_OK;

	if (rc != OPL_LINK_OK) {
		reply_code((uint8_t)rc);
		return;
	}
	memset(&s_x, 0, sizeof s_x);
	s_x.sink = sink;
	s_x.open = true;
	s_x.len = len;
	s_x.crc = PKT7_CRC_INIT;
	s_x.next = (uint8_t)(s_seq + 1u);
	reply_code(OPL_LINK_OK);
}

static void do_end(void)
{
	if (!s_x.open) {
		reply_code(OPL_LINK_E_STATE);
		return;
	}
	x_flush();
	if (s_nargs != 2u || s_args_over)
		x_fail(OPL_LINK_E_ARG);
	else if (s_x.got != s_x.len)
		x_fail(OPL_LINK_E_LEN);
	else if (s_x.crc != (uint16_t)(s_args[0] | s_args[1] << 8))
		x_fail(OPL_LINK_E_CRC);
	if (!s_x.err) {
		int rc = s_x.sink->end ? s_x.sink->end() : 0;

		if (rc) {
			s_x.sink_rc = rc;
			x_fail(OPL_LINK_E_SINK);
		} else {
			s_x.open = false;	/* complete: the sink keeps it, no abort */
		}
	}
	uint8_t err = s_x.err;

	x_close();
	reply_code(err);
}

static void dispatch(void)
{
	size_t n;

	switch (s_type) {
	case OPL_LINK_IDENTIFY:
	case OPL_LINK_STATUS: {
		size_t (*fn)(char *, size_t) = !s_ops ? NULL
				: s_type == OPL_LINK_IDENTIFY ? s_ops->identity : s_ops->status;

		if (s_nargs || s_args_over) {
			reply_code(OPL_LINK_E_ARG);
			break;
		}
		n = fn ? fn(s_text, sizeof s_text) : 0;
		reply(OPL_LINK_OK, s_text, n < sizeof s_text ? n : sizeof s_text - 1u);
		break;
	}
	case OPL_LINK_BEGIN:
		do_begin();
		break;
	case OPL_LINK_DATA:
		x_flush();
		if (s_nbytes == 2u)
			x_fail(OPL_LINK_E_ARG);	/* no data: a sender bug, not a gap */
		break;			/* never answered */
	case OPL_LINK_END:
		do_end();
		break;
	case OPL_LINK_ABORT:
		x_close();
		reply_code(s_nargs || s_args_over ? OPL_LINK_E_ARG : OPL_LINK_OK);
		break;
	default:
		reply_code(OPL_LINK_E_TYPE);
		break;
	}
}

void opl_link_init(const opl_link_ops_t *ops)
{
	s_ops = ops;
}

void opl_link_start(void)
{
	s_in = true;
	pkt7_rx_init(&s_rx);
	s_nbytes = 0;
	s_nargs = 0;
	s_args_over = false;
}

void opl_link_sym(uint8_t sym)
{
	uint8_t b;

	if (!s_in || !pkt7_rx_sym(&s_rx, sym, &b))
		return;
	switch (s_nbytes++) {
	case 0:
		s_type = b;
		return;
	case 1:
		s_seq = b;
		/* A transfer's packets are checked as soon as their seq is known,
		 * so that DATA can stream into the sink behind it. */
		if (s_type == OPL_LINK_DATA || s_type == OPL_LINK_END)
			x_seq(b);
		return;
	default:
		break;
	}
	if (s_type == OPL_LINK_DATA)
		x_byte(b);
	else if (s_nargs < ARGS_MAX)
		s_args[s_nargs++] = b;
	else
		s_args_over = true;
}

void opl_link_done(void)
{
	if (!s_in)
		return;
	s_in = false;
	if (s_nbytes < 2u) {		/* not even a type and a seq */
		s_bad++;
		x_fail(OPL_LINK_E_PKT);
		return;
	}
	s_ok++;
	dispatch();
}

void opl_link_cut(void)
{
	if (!s_in)
		return;
	s_in = false;
	s_bad++;
	x_flush();
	x_fail(OPL_LINK_E_PKT);	/* it may have been one of the transfer's */
}

void opl_link_malformed(void)
{
	s_bad++;
	x_fail(OPL_LINK_E_PKT);
}

void opl_link_reset(void)
{
	s_in = false;
	x_close();
}

uint32_t opl_link_ok(void) { return s_ok; }
uint32_t opl_link_bad(void) { return s_bad; }
void opl_link_zero(void) { s_ok = s_bad = 0; }
#endif
