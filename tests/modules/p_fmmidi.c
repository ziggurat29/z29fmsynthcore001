/* Module-isolation probe: fw/core/fmmidi's live side over fmopl alone.
 *
 * A LINK probe, not a test (see p_fmopl.c): nothing here checks a note, a
 * voice or a bank entry. tests/test_synth.c does all of that.
 *
 * The property under guard: the GM voice model, the wire MIDI parser and the
 * bank loader answer events as they arrive -- from a USB cable, a UART, a
 * console command -- and so have no business knowing about files or about the
 * timed-playback machinery that reads them. fmplay, fmdro and the file
 * players are all absent here: this is what a build that only plays what is
 * sent to it must be able to link, and no more. See `make -C host modules`.
 */
#include "fm_bank.h"
#include "fm_midi.h"
#include "fm_synth.h"

static fm_synth_t s;
static fm_midi_in_t in;
static fm_bank_store_t st;
static fm_instr_t pool[FM_BANK_MAX];
static int16_t buf[64];
/* not a bank image, and it does not matter: nothing here is run */
static const uint8_t img[16] = { 'F', 'M', 'B', 'K' };

int main(void)
{
	fm_synth_init(&s, 32000u * 256u);
	fm_midi_in_init(&in);
	fm_midi_in_byte(&in, &s, 0x90);		/* note on, channel 1 */
	fm_midi_in_byte(&in, &s, 60);
	fm_midi_in_byte(&in, &s, 100);
	if (fm_bank_load(&st, pool, FM_BANK_MAX, img, sizeof img) == FM_BANK_OK)
		fm_bank_apply(&st, &s);
	fm_synth_render(&s, buf, sizeof buf / sizeof buf[0]);
	return 0;
}
