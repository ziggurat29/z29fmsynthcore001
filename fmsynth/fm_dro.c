/* DOSBox .DRO v2 player -- see fm_dro.h */
#include <string.h>
#include "fm_dro.h"

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(p + 2) << 16); }

int fm_dro_open(fm_dro_t *d, const uint8_t *img, uint32_t len, uint32_t fs_q8)
{
	uint32_t hdr;

	memset(d, 0, sizeof(*d));
	if (len < 26u || memcmp(img, "DBRAWOPL", 8))
		return FM_DRO_E_MAGIC;
	if (rd16(img + 8) != 2u || rd16(img + 10) != 0u)
		return FM_DRO_E_VERSION;
	if (img[21] != 0u || img[22] != 0u)
		return FM_DRO_E_FORMAT;
	d->npairs = rd32(img + 12);
	d->length_ms = rd32(img + 16);
	d->hw = img[20];
	d->short_code = img[23];
	d->long_code = img[24];
	d->codemap_len = img[25];
	hdr = 26u + d->codemap_len;
	if (d->codemap_len > 128u || len < hdr || (len - hdr) / 2u < d->npairs)
		return FM_DRO_E_SHORT;
	d->codemap = img + 26;
	d->pairs = img + hdr;
	d->fs_q8 = fs_q8;
	return FM_DRO_OK;
}

void fm_dro_rewind(fm_dro_t *d)
{
	d->pos = 0;
	d->wait = 0;
	d->frac = 0;
	d->elapsed_ms = 0;
	d->skipped = 0;
}

/* run commands until a delay (sets wait) or the end */
static void run(fm_dro_t *d, fm_opl_t *o)
{
	while (!d->wait && d->pos < d->npairs) {
		const uint8_t *p = d->pairs + 2u * d->pos++;
		uint8_t c = p[0], v = p[1];
		uint32_t ms;

		if (c == d->short_code)
			ms = v + 1u;
		else if (c == d->long_code)
			ms = (v + 1u) << 8;
		else {
			if ((c & 0x80u) || (c & 0x7Fu) >= d->codemap_len)
				d->skipped++;
			else
				fm_opl_write(o, d->codemap[c], v);
			continue;
		}
		/* ms -> frames, keeping the remainder so long songs don't drift */
		{
			uint64_t u = (uint64_t)ms * d->fs_q8 + d->frac;
			d->wait = (uint32_t)(u / 256000u);
			d->frac = (uint32_t)(u % 256000u);
		}
		d->elapsed_ms += ms;
	}
}

void fm_dro_render(fm_dro_t *d, fm_opl_t *o, int16_t *out, unsigned n)
{
	while (n) {
		unsigned k;

		run(d, o);
		k = n < FM_BLOCK_MAX ? n : FM_BLOCK_MAX;
		if (d->wait && d->wait < k)
			k = d->wait;
		fm_opl_render(o, out, k);
		if (d->wait)
			d->wait -= k;
		out += k;
		n -= k;
	}
}
