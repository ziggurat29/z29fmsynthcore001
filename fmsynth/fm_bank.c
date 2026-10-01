/* Instrument bank files -- see fm_bank.h */
#include <string.h>
#include "fm_bank.h"

int fm_bank_load(fm_bank_store_t *st, const uint8_t *img, uint32_t len)
{
	uint32_t n;

	memset(st, 0, sizeof(*st));
	st->b.mel = st->mel;
	st->b.perc = st->perc;
	if (len < FM_BANK_HDR || memcmp(img, "FMBK", 4) || img[4] != 1u)
		return FM_BANK_E_MAGIC;
	n = (uint32_t)img[6] | ((uint32_t)img[7] << 8);
	if ((len - FM_BANK_HDR) / FM_BANK_ENTRY < n)
		return FM_BANK_E_SHORT;
	for (uint32_t i = 0; i < n; i++) {
		const uint8_t *e = img + FM_BANK_HDR + i * FM_BANK_ENTRY;
		fm_instr_t *ins;

		if (e[0] == 0u && e[1] < 128u) {
			ins = &st->mel[e[1]];
			st->nmel++;
		} else if (e[0] == 1u && e[1] >= FM_PERC_FIRST && e[1] < FM_PERC_FIRST + FM_PERC_COUNT) {
			ins = &st->perc[e[1] - FM_PERC_FIRST];
			st->nperc++;
		} else {
			memset(st, 0, sizeof(*st));
			st->b.mel = st->mel;
			st->b.perc = st->perc;
			return FM_BANK_E_ENTRY;
		}
		memcpy(ins->p.r, e + 2, FM_PATCH_BYTES);
		ins->transpose = (int8_t)e[13];
		ins->fixed = e[14] & 0x7Fu;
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
