/* Module-isolation probe: fw/core/fmopl on its own.
 *
 * A LINK probe, not a test. It proves one thing -- that the group compiles
 * and links with nothing but its own directory on the include path and its
 * own translation units in the link -- and asserts nothing whatever about
 * what the code does. Passing it is not behavioural coverage of anything;
 * that is what tests/test_fmop.c and tests/test_synth.c are for.
 *
 * The property under guard: fmopl is the bottom of the stack, the OPL2/OPL3
 * chip at its register interface, and it depends on no other group. A
 * consumer who wants a chip to write registers to and nothing else gets
 * exactly that. See `make -C host modules` for why the gate exists at all.
 */
#include "fm_opl.h"

static fm_opl_t o;
static int16_t buf[64];

int main(void)
{
	fm_opl_init(&o, 32000u * 256u);
	fm_opl_write(&o, 0xB0, 0x31);	/* key on, block 1 */
	fm_opl_render(&o, buf, sizeof buf / sizeof buf[0]);
	return 0;
}
