/* Instrument bank files -- see fm_bank.h */
#include <string.h>
#include "fm_bank.h"

static void empty(fm_bank_store_t *st, fm_instr_t *pool)
{
	memset(st, 0, sizeof(*st));
	st->b.mel_ix = st->mel_ix;
	st->b.perc_ix = st->perc_ix;
	st->b.pool = pool;
}

int fm_bank_load(fm_bank_store_t *st, fm_instr_t *pool, unsigned cap, const uint8_t *img, uint32_t len)
{
	uint32_t n;
	unsigned used = 0;

	empty(st, pool);
	if (cap > FM_BANK_MAX)
		cap = FM_BANK_MAX;
	if (len < FM_BANK_HDR || memcmp(img, "FMBK", 4) || img[4] != 1u)
		return FM_BANK_E_MAGIC;
	n = (uint32_t)img[6] | ((uint32_t)img[7] << 8);
	if ((len - FM_BANK_HDR) / FM_BANK_ENTRY < n)
		return FM_BANK_E_SHORT;
	for (uint32_t i = 0; i < n; i++) {
		const uint8_t *e = img + FM_BANK_HDR + i * FM_BANK_ENTRY;
		uint8_t *ix;
		fm_instr_t *ins;

		if (e[0] == 0u && e[1] < 128u) {
			ix = &st->mel_ix[e[1]];
		} else if (e[0] == 1u && e[1] >= FM_PERC_FIRST && e[1] < FM_PERC_FIRST + FM_PERC_COUNT) {
			ix = &st->perc_ix[e[1] - FM_PERC_FIRST];
		} else {
			empty(st, pool);
			return FM_BANK_E_ENTRY;
		}
		if (!*ix) {
			if (used == cap) {
				empty(st, pool);
				return FM_BANK_E_FULL;
			}
			*ix = (uint8_t)++used;
			if (e[0])
				st->nperc++;
			else
				st->nmel++;
		}
		ins = &pool[*ix - 1u];
		memcpy(ins->p.r, e + 2, FM_PATCH_BYTES);
		ins->transpose = (int8_t)e[13];
		ins->fixed = e[14] & 0x7Fu;
		ins->flags = e[15];
	}
	st->flags = img[5];
	return FM_BANK_OK;
}

void fm_bank_apply(const fm_bank_store_t *st, fm_synth_t *s)
{
	fm_synth_bank(s, &st->b);
	fm_synth_drum_mode(s, (st->flags & FM_BANK_F_MELODIC_DRUMS) && st->nperc ? FM_DRUMS_MELODIC
			: FM_DRUMS_RHYTHM);
}
