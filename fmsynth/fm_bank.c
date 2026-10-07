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

int fm_bank_header(const uint8_t *img, uint32_t len, fm_bank_hdr_t *h)
{
	if (len < FM_BANK_HDR || memcmp(img, "FMBK", 4))
		return FM_BANK_E_MAGIC;
	h->version = img[4];
	h->flags = img[5];
	h->count = (uint16_t)(img[6] | (img[7] << 8));
	if (h->version == 1u) {
		h->chip = FM_BANK_CHIP_OPL2;
		h->len = FM_BANK_HDR;
	} else if (h->version == 2u && len >= FM_BANK_HDR2) {
		h->chip = img[8];
		h->len = FM_BANK_HDR2;
	} else {
		return FM_BANK_E_MAGIC;
	}
	return FM_BANK_OK;
}

unsigned fm_bank_entry_len(const fm_bank_hdr_t *h, uint8_t kind)
{
	if (kind & (uint8_t)~(FM_BANK_K_PERC | FM_BANK_K_4OP))
		return 0;
	if (kind & FM_BANK_K_4OP)
		return h->chip == FM_BANK_CHIP_OPL3 ? FM_BANK_ENTRY4 : 0u;
	return FM_BANK_ENTRY;
}

/* one 11-byte patch; an OPL2 bank loses what only OPL3 has: the 0xC0 pan
 * bits and waveforms 4-7 (an OPL2 ignores those bits; the synth runs the chip
 * as an OPL3, which would not) */
static void put_patch(fm_patch_t *p, const uint8_t *src, bool opl3)
{
	memcpy(p->r, src, FM_PATCH_BYTES);
	if (!opl3) {
		p->r[FM_P_FBCNT] &= 0x0Fu;
		p->r[FM_P_MWAVE] &= 0x03u;
		p->r[FM_P_CWAVE] &= 0x03u;
	}
}

int fm_bank_load(fm_bank_store_t *st, fm_instr_t *pool, unsigned cap, const uint8_t *img, uint32_t len)
{
	fm_bank_hdr_t h;
	uint32_t at;
	int rc;

	empty(st, pool);
	if (cap > FM_BANK_MAX)
		cap = FM_BANK_MAX;
	if ((rc = fm_bank_header(img, len, &h)) != FM_BANK_OK)
		return rc;
	if (h.chip != FM_BANK_CHIP_OPL2 && (h.chip != FM_BANK_CHIP_OPL3 || !FM_OPL3))
		return FM_BANK_E_CHIP;
	at = h.len;
	for (unsigned i = 0; i < h.count; i++) {
		const uint8_t *e = img + at;
		unsigned elen, need;
		uint8_t *ix;
		fm_instr_t *ins;

		if (at >= len) {
			rc = FM_BANK_E_SHORT;
			break;
		}
		if (!(elen = fm_bank_entry_len(&h, e[0]))) {
			rc = FM_BANK_E_ENTRY;
			break;
		}
		if (len - at < elen) {
			rc = FM_BANK_E_SHORT;
			break;
		}
		at += elen;
		if (!(e[0] & FM_BANK_K_PERC) && e[1] < 128u) {
			ix = &st->mel_ix[e[1]];
		} else if ((e[0] & FM_BANK_K_PERC) && e[1] >= FM_PERC_FIRST &&
				e[1] < FM_PERC_FIRST + FM_PERC_COUNT) {
			ix = &st->perc_ix[e[1] - FM_PERC_FIRST];
		} else {
			rc = FM_BANK_E_ENTRY;
			break;
		}
		need = (e[0] & FM_BANK_K_4OP) ? 2u : 1u;
		/* a repeat of the same size takes the earlier one's place; of another
		 * size it moves to fresh entries (the old ones stay unused) */
		if (!*ix || (pool[*ix - 1u].flags & FM_INSTR_4OP ? 2u : 1u) != need) {
			if (cap - st->used < need) {
				rc = FM_BANK_E_FULL;
				break;
			}
			if (!*ix) {
				if (e[0] & FM_BANK_K_PERC)
					st->nperc++;
				else
					st->nmel++;
			}
			*ix = (uint8_t)(st->used + 1u);
			st->used = (uint16_t)(st->used + need);
		}
		ins = &pool[*ix - 1u];
		put_patch(&ins->p, e + 2, h.chip == FM_BANK_CHIP_OPL3);
		ins->transpose = (int8_t)e[elen - 3u];
		ins->fixed = e[elen - 2u] & 0x7Fu;
		ins->flags = (uint8_t)(e[elen - 1u] & ~FM_INSTR_4OP);
		if (need == 2u) {
			ins->flags |= FM_INSTR_4OP;
			put_patch(&ins[1].p, e + 2 + FM_PATCH_BYTES, true);
			ins[1].transpose = ins->transpose;
			ins[1].fixed = ins->fixed;
			ins[1].flags = 0;
		}
	}
	if (rc != FM_BANK_OK) {
		empty(st, pool);
		return rc;
	}
	st->flags = h.flags;
	st->chip = h.chip;
	return FM_BANK_OK;
}

void fm_bank_apply(const fm_bank_store_t *st, fm_synth_t *s)
{
	fm_synth_bank(s, &st->b);
	fm_synth_drum_mode(s, (st->flags & FM_BANK_F_MELODIC_DRUMS) && st->nperc ? FM_DRUMS_MELODIC
			: FM_DRUMS_RHYTHM);
}
