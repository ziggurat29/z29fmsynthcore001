/* Host unit tests for the FM operator (build: make -C tests test). */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fm_op.h"

#define FS_Q8 9000000u	/* 35156.25 Hz: a PWM output rate, non-integer on purpose */
#define FS ((double)FS_Q8 / 256.0)

static int g_fail;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail = 1; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

/* frequency from rising zero crossings (linear interpolation), 1 s render */
static double measure_freq(double hz, int *peak_pos, int *peak_neg, double *mean)
{
	fm_op_t op = { 0, fm_phase_inc((uint32_t)(hz * 256.0 + 0.5), FS_Q8), 0 };
	int n = (int)FS, first = 1, ncross = 0, pmax = -99999, pmin = 99999;
	double t0 = 0, t1 = 0, sum = 0, sum0 = 0, sum1 = 0;
	int i0 = 0, i1 = 0;
	int32_t prev = fm_op_step(&op, 0);
	for (int i = 1; i < n; ++i) {
		int32_t s = fm_op_step(&op, 0);
		if (s > pmax) pmax = s;
		if (s < pmin) pmin = s;
		if (prev < 0 && s >= 0) {
			double t = (i - 1) + (double)(-prev) / (double)(s - prev);
			if (first) { t0 = t; i0 = i; sum0 = sum; first = 0; }
			else       { t1 = t; i1 = i; sum1 = sum; }
			++ncross;
		}
		sum += s;
		prev = s;
	}
	/* DC over whole cycles only (first..last rising crossing) */
	*peak_pos = pmax; *peak_neg = pmin; *mean = i1 > i0 ? (sum1 - sum0) / (i1 - i0) : 0.0;
	return ncross > 1 ? (ncross - 1) * FS / (t1 - t0) : 0.0;
}

static void test_frequency(void)
{
	static const double freqs[] = { 27.5, 110.0, 440.0, 1000.0, 4186.0, 8000.0 };
	for (unsigned i = 0; i < sizeof freqs / sizeof freqs[0]; ++i) {
		int pp, pn; double mean;
		double f = measure_freq(freqs[i], &pp, &pn, &mean);
		double err = fabs(f - freqs[i]);
		printf("  %8.2f Hz -> %10.4f Hz (err %.4f) peak %+d/%+d mean %+.3f\n",
		       freqs[i], f, err, pp, pn, mean);
		CHECK(err < 0.01 * freqs[i] / 100.0 + 0.01, "freq %.2f measured %.4f", freqs[i], f);
		if (freqs[i] <= 1000.0) {   /* higher: too few samples/cycle to hit the crest */
			CHECK(pp >= FM_OP_FULL_SCALE - 2 && pp <= FM_OP_FULL_SCALE, "peak+ %d", pp);
			CHECK(pn <= -(FM_OP_FULL_SCALE - 2) && pn >= -FM_OP_FULL_SCALE, "peak- %d", pn);
		}
		CHECK(fabs(mean) < 2.0, "dc offset %.3f", mean);
	}
}

/* every table point vs. ideal sine; attenuation of 256 halves amplitude */
static void test_shape_and_atten(void)
{
	double maxerr = 0;
	for (uint32_t p = 0; p < 1024; ++p) {
		double ideal = FM_OP_FULL_SCALE * sin((p + 0.5) * 2.0 * M_PI / 1024.0);
		double e = fabs(fm_sin_atten(p, 0) - ideal);
		if (e > maxerr) maxerr = e;
		int32_t full = fm_sin_atten(p, 0), half = fm_sin_atten(p, 256);
		CHECK(abs(half - full / 2) <= 1, "atten256 p=%u full %d half %d", p, full, half);
	}
	printf("  max |table - ideal sine| = %.3f LSB of %d\n", maxerr, FM_OP_FULL_SCALE);
	CHECK(maxerr < 8.0, "shape error %.3f", maxerr);   /* log quantization, ~0.3%% FS */
	CHECK(fm_sin_atten(256, FM_ATTEN_SILENT) == 0, "silent atten not silent");
	CHECK(fm_sin_atten(256, 0xFFFFu) == 0, "huge atten not silent");
}

int main(void)
{
	printf("test_frequency\n");        test_frequency();
	printf("test_shape_and_atten\n");  test_shape_and_atten();
	printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
	return g_fail;
}
