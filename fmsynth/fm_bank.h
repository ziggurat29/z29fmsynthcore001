/* Instrument bank files ("FMBK", portable).
 *
 * A small binary format for fm_bank_t contents, so banks load at run time
 * (host tools, the board's file store) instead of being compiled in:
 *
 *   header  8 bytes: "FMBK", u8 version (1), u8 flags, u16 LE entry count
 *   entry  16 bytes: u8 kind (0 melodic, 1 percussion), u8 index (GM program
 *                    0..127, or GM drum note 35..81), 11 patch bytes (SBI
 *                    order, fm_patch.h), s8 transpose, u8 fixed note,
 *                    u8 flags (FM_INSTR_*; 0 in older files)
 *
 * flags bit 0: play channel 10 with the bank's percussion (FM_DRUMS_MELODIC).
 * Without it channel 10 plays OPL rhythm mode, and a percussion entry is a
 * rhythm-mode drum patch for its note's drum type: the bass drum uses both
 * operators, the snare / hi-hat / tom / cymbal (one slot each) the first
 * operator's bytes; a fixed note tunes the drum's OPL channel (shared by
 * hi-hat + snare and by tom + cymbal), as game drivers do.
 * Programs a bank leaves out play the built-in patch for their GM family;
 * drum notes it leaves out borrow its bass drum / snare / hi-hat / cymbal /
 * tom (by GM drum type), and in rhythm mode, failing that, the built-in drum.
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
	FM_BANK_E_FULL = -4,	/* more entries than the pool given has room for */
};

/* most entries a bank can have: every program and drum note */
#define FM_BANK_MAX (128u + FM_PERC_COUNT)

/* A loaded bank: its index here (~190 bytes; b is the sparse fm_bank_t), its
 * entries in a pool the caller gives (14 bytes each), so banks can share one
 * pool sized for what they hold rather than 175 entries each. */
typedef struct {
	uint8_t mel_ix[128];
	uint8_t perc_ix[FM_PERC_COUNT];
	fm_bank_t b;
	uint8_t flags;
	uint16_t nmel, nperc;	/* entries loaded (pool entries used: their sum) */
} fm_bank_store_t;

/* Load a bank image, its entries into pool[0..cap) (cap up to FM_BANK_MAX;
 * a repeated program / drum note replaces the earlier one). FM_BANK_OK or
 * FM_BANK_E_* (the store is then empty). */
int fm_bank_load(fm_bank_store_t *st, fm_instr_t *pool, unsigned cap, const uint8_t *img, uint32_t len);

/* Use a loaded bank: fm_synth_bank, and the drum mode its flags ask for. */
void fm_bank_apply(const fm_bank_store_t *st, fm_synth_t *s);

#ifdef __cplusplus
}
#endif

#endif /* FM_BANK_H */
