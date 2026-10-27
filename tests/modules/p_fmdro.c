/* Module-isolation probe: fw/core/fmdro over fmplay and fmopl.
 *
 * A LINK probe, not a test (see p_fmopl.c): it says nothing about whether a
 * DRO capture plays correctly, only that this much of the tree builds and
 * links on its own. tests/test_synth.c's test_dro() is the real coverage.
 *
 * The property under guard, and the reason the gate was written: a DOSBox
 * capture is register writes with waits between them, so a player for one
 * needs the chip (fmopl) and the timed-event machinery (fmplay) and NOT the
 * General MIDI layer (fmmidi) -- there is no MIDI anywhere in a DRO file.
 * That held only on paper until it did not: fm_evplay.c named the GM synth
 * directly, so every DRO-only build dragged the whole MIDI layer in behind
 * it, around 11.8 KB of code that could never run. fmmidi is deliberately
 * absent from this probe's -I paths and from its link, so an #include of it
 * cannot compile and a call into it cannot link.
 */
#include "fm_dro.h"

static fm_opl_t o;
static fm_dro_t d;
static int16_t buf[64];
/* not a DRO file, and it does not matter: nothing here is run */
static const uint8_t img[32] = { 'D', 'B', 'R', 'A', 'W', 'O', 'P', 'L' };

int main(void)
{
	fm_opl_init(&o, 32000u * 256u);
	if (fm_dro_open(&d, img, sizeof img, 32000u * 256u) != FM_DRO_OK)
		return 1;
	fm_dro_render(&d, &o, buf, sizeof buf / sizeof buf[0]);
	return 0;
}
