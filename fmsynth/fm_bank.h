/* Instrument bank files ("FMBK", portable).
 *
 * A small binary format for fm_bank_t contents, so banks load at run time
 * (host tools, the board's file store) instead of being compiled in:
 *
 *   header  8 bytes: "FMBK", u8 version (1), u8 flags, u16 LE entry count
 *   entry  16 bytes: u8 kind (0 melodic, 1 percussion), u8 index (GM program
 *                    0..127, or GM drum note 35..81), 11 patch bytes (SBI
 *                    order, fm_patch.h), s8 transpose, u8 fixed note, u8 0
 *
 * flags bit 0: play channel 10 with the bank's percussion (FM_DRUMS_MELODIC).
 * Programs a bank leaves out play the built-in patch for their GM family;
 * drum notes it leaves out borrow its bass drum / snare / hi-hat / cymbal /
 * tom (by GM drum type).
 */
#ifndef FM_BANK_H
#define FM_BANK_H

#include <stdint.h>
#include "fm_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FM_BANK_HDR 8u
#define FM_BANK_ENTRY 16u
#define FM_BANK_F_MELODIC_DRUMS 0x01u

enum {
	FM_BANK_OK = 0,
	FM_BANK_E_MAGIC = -1,	/* not a bank file / unknown version */
	FM_BANK_E_SHORT = -2,	/* fewer bytes than the entry count says */
	FM_BANK_E_ENTRY = -3,	/* bad kind or index */
};

/* RAM for a loaded bank (~2.3 KB); b.mel / b.perc point into it */
typedef struct {
	fm_instr_t mel[128];
	fm_instr_t perc[FM_PERC_COUNT];
	fm_bank_t b;
	uint8_t flags;
	uint16_t nmel, nperc;	/* entries loaded */
} fm_bank_store_t;

/* Load a bank image; FM_BANK_OK or FM_BANK_E_* (the store is then empty). */
int fm_bank_load(fm_bank_store_t *st, const uint8_t *img, uint32_t len);

/* Use a loaded bank: fm_synth_bank, and the drum mode its flags ask for. */
void fm_bank_apply(const fm_bank_store_t *st, fm_synth_t *s);

#ifdef __cplusplus
}
#endif

#endif /* FM_BANK_H */
