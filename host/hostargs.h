/* The command-line handling the host renderers share, so that an option
 * spelled one way in one of them is spelled the same way in the others, and
 * the same way again in the Python tools that drive them (tools/render_game.py,
 * tools/midi_send.py).
 *
 * Every option has a long spelling and most have a one-letter one; both work,
 * and options may come before, after or between the file names. The renderers
 * used to insist that the file names come first -- "mid_render -r 32000 IN OUT"
 * tried to open "-r" as the song -- which the Python tools never did.
 *
 * Header-only on purpose: these are harnesses the Makefile builds from one .c
 * file each, not a library.
 */
#ifndef HOSTARGS_H
#define HOSTARGS_H

#include <stdio.h>
#include <string.h>

/* Is 'arg' this option? 'lng' is the --spelling, NULL for an option that has
 * only a letter; 'shrt' is the letter, 0 for one that has only a --spelling. */
static inline int arg_is(const char *arg, const char *lng, char shrt)
{
	if (lng && !strcmp(arg, lng))
		return 1;
	return shrt && arg[0] == '-' && arg[1] == shrt && !arg[2];
}

/* The value belonging to the option at argv[*i], *i left on it; NULL, having
 * said which option it was, if the option ends the command line. */
static inline const char *arg_val(int argc, char **argv, int *i)
{
	if (*i + 1 >= argc) {
		fprintf(stderr, "%s: %s needs a value\n", argv[0], argv[*i]);
		return NULL;
	}
	return argv[++*i];
}

/* Is 'arg' meant as an option at all? Anything starting with '-' is, so an
 * unrecognised one is a mistake rather than a file name with a surprising
 * name -- except "-" by itself, which is left to be a file name. */
static inline int arg_is_opt(const char *arg)
{
	return arg[0] == '-' && arg[1] != '\0';
}

#endif /* HOSTARGS_H */
