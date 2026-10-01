/* DOSBox raw OPL capture (.DRO v2) player on the OPL2 core (portable).
 *
 * DOSBox records every OPL register write with millisecond timing; replaying
 * them reproduces what the game told the chip. The player walks a DRO image
 * in memory (no copy) and interleaves register writes with rendering.
 *
 * Format v2.0: "DBRAWOPL", u16 major 2, u16 minor 0, u32 pairs, u32 ms,
 * u8 hardware (0 OPL2, 1 dual OPL2, 2 OPL3), u8 format (0 interleaved),
 * u8 compression (0), u8 short-delay code, u8 long-delay code, u8 codemap
 * length, codemap (code -> register); then (code, value) pairs. Short delay:
 * value + 1 ms; long: (value + 1) * 256 ms. Code bit 7 = second chip / OPL3
 * high bank (not supported: skipped and counted).
 */
#ifndef FM_DRO_H
#define FM_DRO_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_opl.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	FM_DRO_OK = 0,
	FM_DRO_E_MAGIC = -1,	/* not a DRO */
	FM_DRO_E_VERSION = -2,	/* not v2.0 (v1 not supported) */
	FM_DRO_E_FORMAT = -3,	/* compressed or non-interleaved */
	FM_DRO_E_SHORT = -4,	/* truncated */
};

typedef struct {
	const uint8_t *pairs;	/* first (code, value) pair */
	const uint8_t *codemap;
	uint32_t npairs, pos;	/* pairs total, next pair */
	uint32_t length_ms;	/* from the header */
	uint32_t fs_q8;
	uint32_t wait;		/* frames until the next command */
	uint32_t frac;		/* delay remainder, ms * fs_q8 units below one frame */
	uint32_t elapsed_ms;	/* sum of delays so far */
	uint32_t skipped;	/* writes not applied (second chip / high bank) */
	uint8_t hw;
	uint8_t short_code, long_code, codemap_len;
} fm_dro_t;

/* Parse the header of a DRO image of len bytes; FM_DRO_OK or FM_DRO_E_*. */
int fm_dro_open(fm_dro_t *d, const uint8_t *img, uint32_t len, uint32_t fs_q8);

static inline bool fm_dro_done(const fm_dro_t *d)
{
	return d->pos >= d->npairs && !d->wait;
}

/* Apply due register writes and render n (any count) mono samples. After the
 * end it renders silence-tail from the chip (notes still releasing). */
void fm_dro_render(fm_dro_t *d, fm_opl_t *o, int16_t *out, unsigned n);

/* back to the start (the chip is not reset: call fm_opl_init too) */
void fm_dro_rewind(fm_dro_t *d);

#ifdef __cplusplus
}
#endif

#endif /* FM_DRO_H */
