/* Packets on the OPL port: the half of our protocol that is a conversation.
 *
 * The port's register frames -- chip writes and the command page -- are
 * write-only: fire and forget, applied in order with the music (opl_listen.h).
 * Anything that wants an answer is a PACKET instead, and packets are the only
 * thing the port ever sends back, so both directions speak one framing.
 *
 * On the wire a packet is a frame in the address range 0x1C00-0x1FFF whose
 * low 10 address bits are a length (opl_listen.c decodes it):
 *
 *	b0 = 0xF0 | (N >> 6)	b1 = (N & 0x3F) << 1 | 0	then N symbols, bit 7 clear
 *
 * The N symbols are the body, packed 8-to-7 (pkt7.h). The body is
 *
 *	u8 type, u8 seq, payload
 *
 * Requests (host to device):
 *	IDENTIFY, STATUS	no payload; answered with one line of text
 *	BEGIN	u8 kind, u32 LE length	open a transfer of that many bytes
 *	DATA	1+ bytes		the next part of it (no reply)
 *	END	u16 LE CRC-16 (pkt7.h) over every DATA byte, in order
 *	ABORT	no payload
 *
 * Every request but DATA gets exactly one reply: type | 0x80, the request's
 * seq, a code (OPL_LINK_OK or OPL_LINK_E_*), then any text. An unknown type
 * is answered with E_TYPE, so a newer host degrades rather than hangs.
 *
 * A transfer is BEGIN at seq s, DATA at s+1, s+2, ..., END at the next (mod
 * 256). Its first error sticks: later DATA is ignored and the END (or ABORT)
 * answers that error. There is no retransmission -- the host starts again
 * from BEGIN. DATA goes to the sink a byte at a time as it is unpacked, so
 * nothing buffers a packet: the sequence catches a packet lost, the length a
 * transfer cut short, the CRC anything else.
 *
 * Runs on the task that feeds the decoder (the port task) and on it alone;
 * a sink that must hand off to another task does so itself. */
#ifndef OPL_LINK_H
#define OPL_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OPL_LINK_MAX_SYMS	1023u	/* N is 10 bits */
#define OPL_LINK_REPLY_MAX	200u	/* reply body bytes: 2 + 229 wire bytes fit a 256 B CDC FIFO */
#define OPL_LINK_TEXT_MAX	(OPL_LINK_REPLY_MAX - 3u)

enum {	/* request types; a reply is the type | OPL_LINK_REPLY */
	OPL_LINK_IDENTIFY = 0x01,
	OPL_LINK_STATUS = 0x02,
	OPL_LINK_BEGIN = 0x10,
	OPL_LINK_DATA = 0x11,
	OPL_LINK_END = 0x12,
	OPL_LINK_ABORT = 0x13,
	OPL_LINK_REPLY = 0x80,
};

enum {	/* reply codes */
	OPL_LINK_OK = 0,
	OPL_LINK_E_TYPE = 1,	/* unknown request type */
	OPL_LINK_E_KIND = 2,	/* no sink for that transfer kind */
	OPL_LINK_E_SIZE = 3,	/* transfer too big for the sink, or empty */
	OPL_LINK_E_STATE = 4,	/* END with no transfer open */
	OPL_LINK_E_SEQ = 5,	/* a packet missing from the transfer */
	OPL_LINK_E_LEN = 6,	/* more or fewer bytes than BEGIN declared */
	OPL_LINK_E_CRC = 7,
	OPL_LINK_E_SINK = 8,	/* the sink refused the data (text: why) */
	OPL_LINK_E_BUSY = 9,	/* the sink cannot take a transfer now */
	OPL_LINK_E_PKT = 10,	/* a truncated or malformed packet during the transfer */
	OPL_LINK_E_ARG = 11,	/* request payload the wrong size */
};

enum {	/* transfer kinds */
	OPL_LINK_KIND_BANK = 1,	/* an FMBK image (fm_bank.h), used once it is complete */
};

/* Where one kind of transfer goes. begin returns OPL_LINK_OK or a code
 * (E_SIZE, E_BUSY); feed and end return 0 or the sink's own negative error
 * (reported as E_SINK with it in the text). abort may be called at any time
 * after begin, more than once, and must leave nothing half used. */
typedef struct {
	uint8_t kind;
	int (*begin)(uint32_t len);
	int (*feed)(const uint8_t *p, uint32_t n);
	int (*end)(void);
	void (*abort)(void);
} opl_link_sink_t;

/* What the owner of the port provides. identity and status write one line of
 * text (a trailing CR/LF is dropped); say sends the encoded reply, never
 * waiting (usb_cdc_say). Any may be NULL. */
typedef struct {
	bool (*say)(const void *buf, size_t n);
	size_t (*identity)(char *buf, size_t cap);
	size_t (*status)(char *buf, size_t cap);
	const opl_link_sink_t *sinks;
	unsigned nsinks;
} opl_link_ops_t;

/* Before the port is first fed. ops must outlive the link. */
void opl_link_init(const opl_link_ops_t *ops);

/* The decoder's side (opl_listen.c), port task only. */
void opl_link_start(void);		/* a header was read: a body of symbols follows */
void opl_link_sym(uint8_t sym);		/* the next body symbol */
void opl_link_done(void);		/* the last of the header's N symbols came */
void opl_link_cut(void);		/* the packet ended early (a start byte, the frame guard) */
void opl_link_malformed(void);		/* a header no sender could have written */
void opl_link_reset(void);		/* arming: drop the packet in hand, abort a transfer */

/* packets decoded whole, and bad ones (cut, malformed); zeroed by arming */
uint32_t opl_link_ok(void);
uint32_t opl_link_bad(void);
void opl_link_zero(void);

/* Encode a whole packet (header + packed body) into out (room for
 * 2 + pkt7_packed_len(n)); returns its length, 0 if the body is too long. */
size_t opl_link_encode(const uint8_t *body, size_t n, uint8_t *out);

#endif
