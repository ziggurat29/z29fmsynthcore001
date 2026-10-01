/* MIDI byte-stream parser (portable): serial MIDI / raw byte streams -> fm_synth.
 *
 * Running status, realtime bytes (0xF8..0xFF) anywhere, system common
 * messages and SysEx skipped. A GM System On SysEx (F0 7E xx 09 01 F7) resets
 * the synth. Messages arriving whole (USB MIDI, SMF events) can go straight
 * to fm_synth_midi() instead.
 */
#ifndef FM_MIDI_H
#define FM_MIDI_H

#include <stdint.h>
#include "fm_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	uint8_t status;		/* running status, 0 = none */
	uint8_t d[2];
	uint8_t n;		/* data bytes so far */
	uint8_t skip;		/* system common data bytes still to drop */
	uint8_t sx[5];		/* first SysEx bytes after F0 */
	uint8_t sxn;		/* SysEx bytes seen, 0xFF = not in SysEx */
} fm_midi_in_t;

void fm_midi_in_init(fm_midi_in_t *p);
void fm_midi_in_byte(fm_midi_in_t *p, fm_synth_t *s, uint8_t b);

#ifdef __cplusplus
}
#endif

#endif /* FM_MIDI_H */
