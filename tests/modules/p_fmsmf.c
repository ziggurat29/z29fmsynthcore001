/* Module-isolation probe: fw/core/fmmidi's file player over fmplay and fmopl.
 *
 * A LINK probe, not a test (see p_fmopl.c): it plays nothing and checks
 * nothing. tests/test_synth.c's test_smf_* are the real coverage.
 *
 * The property under guard: an SMF (.mid) player is the GM layer plus the
 * timed-event machinery, and that is all. fmdro is absent -- the two file
 * formats share fmplay and must not learn about each other -- and so is the
 * wire MIDI parser, since a song arrives as events already parsed from the
 * file, not as bytes off a cable. A build that plays .mid files off a drive
 * pays for neither. See `make -C host modules` for why this is gated.
 */
#include "fm_smf.h"

static fm_synth_t s;
static fm_smf_t m;
static int16_t buf[64];
/* not a MIDI file, and it does not matter: nothing here is run */
static const uint8_t img[32] = { 'M', 'T', 'h', 'd' };

int main(void)
{
	fm_synth_init(&s, 32000u * 256u);
	if (fm_smf_open(&m, img, sizeof img, 32000u * 256u) != FM_SMF_OK)
		return 1;
	fm_smf_render(&m, &s, buf, sizeof buf / sizeof buf[0]);
	return 0;
}
