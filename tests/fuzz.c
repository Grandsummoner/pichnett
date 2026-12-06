// Fuzz test for pichnett.c on the desktop: AddressSanitizer + UBSan, random params / engagement / block sizes / resets.
// Checks (1) memory safety, (2) finite and bounded output, (3) the output never depends on what the buffer held before
// (i.e. nothing is read before it is written), (4) grain invariants after every block.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../plugins/pichnett/pichnett.c"

static unsigned long long rs = 88172645463325252ULL;
static unsigned long long rnd64(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static float frand(void) { return (float)(rnd64() >> 40) * (1.0f / 16777216.0f); }

typedef struct { unsigned long long hash; double peak; int bad; } result;

static result run(unsigned seed, unsigned garbage, float sr)
{
	rs = 88172645463325252ULL ^ ((unsigned long long)seed * 0x9E3779B97F4A7C15ULL);
	unsigned long long g = garbage * 0x2545F4914F6CDD1DULL + 1;
	short* buf = (short*)malloc(kBufferFrames * 4);
	for (unsigned i = 0; i < kBufferFrames * 2; i++) { g ^= g << 13; g ^= g >> 7; g ^= g << 17; buf[i] = (short)(g >> 33); }
	unsigned char* state = (unsigned char*)malloc(1024);
	memset(state, 0xA5, 1024);
	mp_init_info info = { sr, buf, kBufferFrames * 4, 0 };
	mp_pichnett_desc.init(state, &info);
	pichnett_state* st = (pichnett_state*)state;
	result r = { 1469598103934665603ULL, 0, 0 };
	float in_l[512], in_r[512], out_l[512], out_r[512], params[kParamCount];
	mp_transport tr = { sr, 120.0f, 0, 1 };
	unsigned engaged = 1;
	for (unsigned blk_no = 0; blk_no < 600; blk_no++)
	{
		unsigned frames = 1 + (unsigned)(rnd64() % 300);
		if (rnd64() % 4 == 0) frames = 128;
		for (unsigned i = 0; i < frames; i++)
		{
			float m = (rnd64() % 50 == 0) ? 1.0f : 0.5f;
			in_l[i] = (frand() * 2 - 1) * m; in_r[i] = (frand() * 2 - 1) * m;
			if (rnd64() % 400 == 0) { in_l[i] = 1.0f; in_r[i] = -1.0f; }
		}
		if (rnd64() % 3 == 0)			// change params, often to the extremes
			for (unsigned k = 0; k < kParamCount; k++)
			{
				float lo = k_params[k].min, hi = k_params[k].max, v = lo + (hi - lo) * frand();
				unsigned c = (unsigned)(rnd64() % 6);
				if (c == 0) v = lo; else if (c == 1) v = hi;
				params[k] = v;
			}
		else if (blk_no == 0)
			for (unsigned k = 0; k < kParamCount; k++) params[k] = k_params[k].def;
		if (rnd64() % 9 == 0) engaged ^= 1;
		if (rnd64() % 150 == 0) mp_pichnett_desc.reset(state);
		mp_fx_block blk = { in_l, in_r, out_l, out_r, frames, params, 0xffffffffu, &tr, engaged, 0, 0 };
		mp_pichnett_desc.process(state, &blk);
		for (unsigned i = 0; i < frames; i++)
		{
			float a = out_l[i], b = out_r[i];
			if (!isfinite(a) || !isfinite(b) || fabsf(a) > 6.0f || fabsf(b) > 6.0f) r.bad++;
			if (fabsf(a) > r.peak) r.peak = fabsf(a);
			if (fabsf(b) > r.peak) r.peak = fabsf(b);
			unsigned ia, ib; memcpy(&ia, &a, 4); memcpy(&ib, &b, 4);
			r.hash = (r.hash ^ ia) * 1099511628211ULL; r.hash = (r.hash ^ ib) * 1099511628211ULL;
		}
		// invariants of every playing grain
		if (st->n_active > kNumGrains) r.bad++;
		for (unsigned k = 0; k < st->n_active; k++)
		{
			const grain* gr = &st->grains[k];
			if (gr->stage > 2 || gr->delay < (2 << 10) || gr->delay > (int)((st->filled - 2) << 10)) r.bad++;
			if (!(gr->env >= -1e-3f && gr->env <= 1.001f)) r.bad++;
		}
		if (st->filled > kBufferFrames || st->write_index >= kBufferFrames) r.bad++;
	}
	free(buf); free(state);
	return r;
}

int main(void)
{
	const float rates[] = { 48000.0f, 44100.0f, 96000.0f, 32000.0f };
	int total_bad = 0, mismatches = 0, runs = 0; double peak = 0;
	for (unsigned seed = 1; seed <= 120; seed++)
	{
		const float sr = rates[seed % 4];
		result a = run(seed, 1, sr), b = run(seed, 2, sr);		// same input, different buffer garbage
		total_bad += a.bad + b.bad; runs++;
		if (a.hash != b.hash) { mismatches++; printf("seed %u: output depends on the buffer's old contents\n", seed); }
		if (a.peak > peak) peak = a.peak;
	}
	printf("%d scenarios x 2 buffer fills, 600 blocks each: invariant/finite/bounded violations = %d, buffer-content dependence = %d, peak output %.2f\n", runs, total_bad, mismatches, peak);
	return (total_bad || mismatches) ? 1 : 0;
}
