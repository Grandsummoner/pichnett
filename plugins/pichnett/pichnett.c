//
//  pichnett.c
//  Pichnett: a granular texture Live FX for the 1010music Bento. It records the
//  incoming audio into a short buffer and plays it back as a cloud of small
//  overlapping grains. X moves where in the recent past the grains are taken
//  from, Y sets how long they are (short and grainy, long and smooth, or
//  reversed when pushed low).
//
//  This is a small port of the delay-granular mode of "Beads", written by Emilie
//  Gillet (pichenettes) and published at
//  https://github.com/pichenettes/eurorack/tree/master/beads under the MIT license.
//  The grain envelope, the size-to-duration mapping (with reverse), the head
//  crossing rules and the equal-power panning follow that code. Everything else
//  (a handful of grains instead of 32, linear interpolation, a single random
//  amount, a 16-bit stereo buffer) was reduced to fit a plugin's CPU and memory
//  budget. Pichnett is not affiliated with or endorsed by the original author.
//
//  Original work:
//    Copyright 2017 Emilie Gillet.
//    Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
//    Permission is hereby granted, free of charge, to any person obtaining a copy
//    of this software and associated documentation files (the "Software"), to deal
//    in the Software without restriction, including without limitation the rights
//    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
//    copies of the Software, and to permit persons to whom the Software is
//    furnished to do so, subject to the following conditions:
//
//    The above copyright notice and this permission notice shall be included in
//    all copies or substantial portions of the Software.
//
//    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
//    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
//    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
//    THE SOFTWARE.
//
//  This port: Copyright (c) 2026 Grand. MIT license, under the same terms.
//
//  Build:  python tools/mpsdk.py build pichnett
//  Test:   python tools/mpsdk.py test pichnett
//
#include "1010music_plugin.h"

#define kBufferFrames		64000		// 1.33 s at 48 kHz, 16-bit stereo: 256,000 bytes, fits MP_MAX_BUFFER_BYTES
#define kNumGrains			4			// grains playing at once; kept small so the cost stays inside the CPU budget
#define kEnvStride			16			// the envelope is evaluated every 16 frames and ramped in between
#define kSafety				256			// frames kept between a grain and the record head (Beads: head_crossing_safety_zone)
#define kMinAudio			(3 * kSafety + 64)	// no grain starts until this much audio has been recorded
#define kMaxGrainSeconds	0.6f		// longest grain (Beads allows 4 s; our buffer is 1.33 s)
#define kMakeup				1.25f		// the grain cloud is quieter than its input (envelopes, 1/sqrt(n) scaling)
#define kSampleScale		(1.0f / (32768.0f * 1024.0f))		// 16-bit sample with a 10-bit interpolation fraction -> +-1

enum
{
	kParamPos,
	kParamSize,
	kParamDensity,
	kParamShape,
	kParamPitch,
	kParamSpread,
	kParamMix,
	kParamCount
};

static const mp_param_desc k_params[kParamCount] =
{
	// key        label        min     max    default  unit              curve
	{ "pos",     "Position",   0.0f,   1.0f,  0.35f,   mp_unit_percent,  mp_curve_linear },	// where in the recent past grains start
	{ "size",    "Size",       0.0f,   1.0f,  0.5f,    mp_unit_percent,  mp_curve_linear },	// grain length: reversed in the bottom quarter, then short to long
	{ "density", "Density",    0.0f,   1.0f,  0.7f,    mp_unit_percent,  mp_curve_linear },	// grains per second, 1 to 128
	{ "shape",   "Shape",      0.0f,   1.0f,  0.6f,    mp_unit_percent,  mp_curve_linear },	// grain envelope: square, decay, bell, reverse
	{ "pitch",   "Pitch",      -24.0f, 24.0f, 0.0f,    mp_unit_int,      mp_curve_linear },	// semitones
	{ "spread",  "Random",     0.0f,   1.0f,  0.3f,    mp_unit_percent,  mp_curve_linear },	// randomness of timing, position, length and pan
	{ "mix",     "Dry/Wet",    0.0f,   1.0f,  0.65f,   mp_unit_percent,  mp_curve_linear },
};


//-----------------------------------------------------------------------------
// State. Everything that changes lives here; there are no globals.
//-----------------------------------------------------------------------------

typedef struct
{
	int			delay;		// frames behind the newest frame, in 1/1024 frame
	int			speed;		// read speed in 1/1024 (1024 = as recorded, negative = reversed)
	unsigned	stage;		// 0 attack, 1 sustain, 2 release, 3 done
	float		phase;		// position in the current stage, 0..1
	float		inc[3];		// phase increment per frame for each stage
	float		smooth;		// 0 = linear/power curve, 1 = smoothstep (Beads' "smoothness")
	float		env;		// envelope value now
	float		denv;		// change per frame until the next evaluation
	unsigned	env_left;	// frames until the next evaluation
	unsigned	last;		// 1 while the final release segment plays
	float		gain[4];	// out_l = l * gain[0] + r * gain[1]; out_r = l * gain[2] + r * gain[3]
} grain;

typedef struct
{
	short*		buffer;			// interleaved stereo ring, kBufferFrames frames
	float		sample_rate;
	unsigned	write_index;	// frame the next input sample is written to
	unsigned	filled;			// frames of valid audio in the ring (never read beyond this)
	unsigned	rng;
	float		countdown;		// frames until the next grain
	float		mix;			// smoothed dry/wet
	unsigned	was_engaged;
	unsigned	n_active;		// grains[0 .. n_active-1] are playing
	grain		grains[kNumGrains];
} pichnett_state;


//-----------------------------------------------------------------------------
// Small helpers
//-----------------------------------------------------------------------------

#if defined(__ARM_FEATURE_SAT)
#include <arm_acle.h>
static short to_short(float x)		// float to int saturates in hardware; ssat then clamps to 16 bits (2 instructions)
{
	return (short)__ssat((int)(x * 32768.0f), 16);
}
#else
static short to_short(float x)
{
	x *= 32768.0f;
	if (32767.0f < x)
		x = 32767.0f;
	if (x < -32768.0f)
		x = -32768.0f;
	return (short)x;
}
#endif

static float rnd(pichnett_state* st)		// 0 <= x < 1 (xorshift32)
{
	unsigned x = st->rng;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	st->rng = x;
	return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static float clampf(float x, float lo, float hi)
{
	return (x < lo) ? lo : ((hi < x) ? hi : x);
}

static float pow2(float x)		// 2^x: exp2f is not among the functions a plugin may call
{
	return expf(x * 0.6931472f);
}

static unsigned active_grains(const pichnett_state* st)
{
	return st->n_active;
}


//-----------------------------------------------------------------------------
// Grain envelope: attack / sustain / release, after Beads' GrainEnvelope.
//-----------------------------------------------------------------------------

static void env_step(grain* g);

static void env_start(pichnett_state* st, grain* g, float duration, float shape)
{
	const float min_attack = 0.0005f * st->sample_rate;
	const float min_release = 0.010f * st->sample_rate;

	float sustain = 1.0f - 3.0f * shape;
	if (sustain < 0.0f)
		sustain = 0.0f;
	shape = (shape - 0.33333333f) * 1.5f;
	if (shape < 0.0f)
		shape = 0.0f;
	else if (shape < 0.5f)
		shape = shape * shape * shape * 4.0f;
	const float attack = shape;
	const float release = (1.0f - attack) * (1.0f - sustain);

	float attack_len = duration * attack;
	if (attack_len < min_attack * (1.0f + 3.0f * sustain))
		attack_len = min_attack * (1.0f + 3.0f * sustain);
	float sustain_len = duration * sustain;
	if (sustain_len < 2.0f)
		sustain_len = 2.0f;
	float release_len = duration * release;
	if (release_len < min_release)
		release_len = min_release;

	g->stage = 0;
	g->phase = 0.0f;
	g->inc[0] = 1.0f / attack_len;
	g->inc[1] = 1.0f / sustain_len;
	g->inc[2] = 1.0f / release_len;
	g->smooth = (attack < 0.5f) ? 2.0f * attack : 2.0f - 2.0f * attack;
	g->env = 0.0f;
	g->last = 0;
	env_step(g);
}

// The exact curve, as Beads computes it per sample.
static float env_value(const grain* g, unsigned stage, float phase)
{
	if (stage == 1)
		return 1.0f;
	const int attacking = (stage == 0);
	const float t = attacking ? phase : 1.0f - phase;
	const float base = attacking ? t : (t * t) * (t * t);
	return base + (t * t * (3.0f - 2.0f * t) - base) * g->smooth;
}

// Plan the next segment: at most kEnvStride frames, ending early at a stage boundary. The envelope is exact at the
// segment ends and a straight line in between (about a quarter of the per-sample cost).
static void env_step(grain* g)
{
	if (g->last)								// the final release segment has played out
	{
		g->stage = 3;
		g->env = 0.0f;
		g->denv = 0.0f;
		g->env_left = 0x7fffffffu;
		return;
	}
	const float inc = g->inc[g->stage];
	const float to_end = (1.0f - g->phase) / inc;		// frames until this stage ends
	float target;
	unsigned step;
	if (to_end <= (float)kEnvStride)
	{
		step = (unsigned)to_end + 1;
		if (kEnvStride < step)
			step = kEnvStride;
		if (g->stage == 2)
		{
			g->last = 1;
			target = 0.0f;
		}
		else
		{
			g->stage++;
			target = 1.0f;						// attack and sustain both end at full level
		}
		g->phase = 0.0f;
	}
	else
	{
		step = kEnvStride;
		g->phase += (float)step * inc;
		target = env_value(g, g->stage, g->phase);
	}
	g->denv = (target - g->env) / (float)step;
	g->env_left = step;
}


//-----------------------------------------------------------------------------
// Starting a grain. Mirrors Beads' DelayGrain::Start with its head crossing
// rules, but never reads past the audio that has actually been recorded.
//-----------------------------------------------------------------------------

static float grain_duration(float size, float max_frames)
{
	const int reverse = size < 0.3333333f;
	const float clamped = reverse ? size * 3.0f * (2.0f - size * 3.0f) : 1.0f - 1.5f * (size - 0.3333333f);
	float shortness = 1.025f * clamped;
	if (1.0f < shortness)
		shortness = 1.0f;
	return pow2(shortness * -9.0f) * max_frames;		// -108 semitones = -9 octaves
}

// The pad's Y runs 0..1 with 0.5 in the middle. Beads' own curve puts its useful range in the upper half (its middle is
// a 5 ms tick), so the pad is remapped: the bottom quarter is the reversed region (long to short), above it the grains
// grow from 8 ms to the maximum, with the middle at roughly 40 ms.
static float map_size(float size)
{
	if (size < 0.25f)
		return size * (0.3333333f / 0.25f);
	const float t = (size - 0.25f) * (1.0f / 0.75f);
	return 0.3333333f + 0.6666667f * sqrtf(t);
}

static int grain_start(pichnett_state* st, float pos, float size, float shape, float pitch_ratio, float spread)
{
	if (st->filled < kMinAudio)
		return 0;
	const unsigned active = st->n_active;
	if (kNumGrains <= active)
		return 0;

	const float max_delay = (float)st->filled - 2.0f * kSafety - 2.0f;		// room between the safety zones
	const float upper = max_delay + kSafety;
	const int reverse = size < 0.3333333f;
	float duration = grain_duration(size, kMaxGrainSeconds * st->sample_rate);
	const float speed = (reverse ? -1.0f : 1.0f) * pitch_ratio;
	const float consumption = speed - 1.0f;		// how fast the read head approaches (+) or leaves (-) the record head

	if (consumption != 0.0f)
	{
		const float limit = max_delay / (consumption < 0.0f ? -consumption : consumption);
		if (limit < duration)
			duration = limit;
	}
	float delay = pos * max_delay + kSafety;
	if (0.0f < consumption)
	{
		const float lowest = kSafety + duration * consumption;
		if (delay < lowest)
			delay = lowest;
	}
	else if (consumption < 0.0f)
	{
		const float highest = upper + duration * consumption;
		if (highest < delay)
			delay = highest;
	}
	delay = clampf(delay, (float)kSafety, upper);

	// Equal-power gains, 1/sqrt(n) amplitude (Beads: ComputeGrainAmplitudeAndPan / DelayGrain::Start)
	const float amplitude = 1.0f / sqrtf((float)(active + 1));
	float pan = 0.5f + (rnd(st) - 0.5f) * spread;
	grain* g = &st->grains[active];
	if (pan < 0.5f)
	{
		pan *= 2.0f;
		g->gain[0] = amplitude;
		g->gain[2] = 0.0f;
		g->gain[3] = pan * (2.0f - pan) * amplitude;
		g->gain[1] = (1.0f - pan) * (1.0f + pan) * amplitude;
	}
	else
	{
		pan = (1.0f - pan) * 2.0f;
		g->gain[3] = amplitude;
		g->gain[1] = 0.0f;
		g->gain[0] = pan * (2.0f - pan) * amplitude;
		g->gain[2] = (1.0f - pan) * (1.0f + pan) * amplitude;
	}
	for (unsigned k = 0; k < 4; k++)
		g->gain[k] *= kSampleScale;
	g->delay = (int)(delay * 1024.0f);
	g->speed = (int)(speed * 1024.0f);
	env_start(st, g, duration, shape);
	st->n_active = active + 1;
	return 1;
}


//-----------------------------------------------------------------------------
// init / reset
//-----------------------------------------------------------------------------

static void pichnett_reset(void* state)
{
	pichnett_state* st = (pichnett_state*)state;
	st->n_active = 0;
	st->countdown = 0.0f;
	st->mix = -1.0f;			// primed by the first block
	st->was_engaged = 0;
	st->filled = 0;				// the buffer itself is never cleared; nothing is read before it is written
	st->write_index = 0;
}

static void pichnett_init(void* state, const mp_init_info* info)
{
	pichnett_state* st = (pichnett_state*)state;
	st->buffer = (short*)info->buffer;
	st->sample_rate = info->sample_rate;
	st->rng = 0x2545F491u;
	pichnett_reset(state);
	if (info->host != 0  &&  info->host->log != 0)
		info->host->log("pichnett ready");
}

static unsigned pichnett_is_tail_active(void* state)
{
	return 0 < active_grains((const pichnett_state*)state);
}


//-----------------------------------------------------------------------------
// process
//-----------------------------------------------------------------------------

static void pichnett_process(void* state, const mp_fx_block* blk)
{
	pichnett_state* st = (pichnett_state*)state;
	const float* params = blk->params;
	short* const buffer = st->buffer;

	if (buffer == 0)
	{
		for (unsigned i = 0; i < blk->frames; i++)		// no buffer (the host could not give one): pass through
		{
			float l = blk->in_l[i], r = blk->in_r[i];
			blk->out_l[i] = l;
			blk->out_r[i] = r;
		}
		return;
	}

	// A fresh engagement with nothing still ringing starts from silence: the audio in the buffer is from the past.
	if (blk->engaged  &&  !st->was_engaged  &&  active_grains(st) == 0)
	{
		st->filled = 0;
		st->countdown = 0.0f;
	}
	st->was_engaged = blk->engaged;

	const float pos = clampf(params[kParamPos], 0.0f, 1.0f);
	const float size = clampf(params[kParamSize], 0.0f, 1.0f);
	const float shape = clampf(params[kParamShape], 0.0f, 1.0f);
	const float spread = clampf(params[kParamSpread], 0.0f, 1.0f);
	const float pitch_ratio = pow2(clampf(params[kParamPitch], -24.0f, 24.0f) * (1.0f / 12.0f));
	const float interval = st->sample_rate / pow2(clampf(params[kParamDensity], 0.0f, 1.0f) * 7.0f);		// 1 to 128 grains/s
	const float target_mix = clampf(params[kParamMix], 0.0f, 1.0f);
	if (st->mix < 0.0f)
		st->mix = target_mix;
	const float mix_step = (target_mix - st->mix) / (float)blk->frames;

	unsigned w = st->write_index;
	unsigned filled = st->filled;

	for (unsigned i = 0; i < blk->frames; i++)
	{
		const float in_l = blk->in_l[i];
		const float in_r = blk->in_r[i];

		// Record first, so the newest frame is always valid.
		short* rec = buffer + 2 * w;
		rec[0] = to_short(in_l);
		rec[1] = to_short(in_r);
		if (filled < kBufferFrames)
			filled++;
		st->filled = filled;

		// Schedule a grain (only while engaged; grains already playing ring out as a tail).
		st->countdown -= 1.0f;
		if (st->countdown <= 0.0f)
		{
			if (blk->engaged)
			{
				grain_start(st,
							clampf(pos + (rnd(st) - 0.5f) * spread * 0.5f, 0.0f, 1.0f),
							map_size(clampf(size + (rnd(st) - 0.5f) * spread * 0.2f, 0.0f, 1.0f)),
							shape, pitch_ratio, spread);
				st->countdown += interval * (1.0f + (rnd(st) * 2.0f - 1.0f) * spread * 0.9f);
			}
			else
				st->countdown = 0.0f;
		}

		// Play the grains (packed: only the playing ones are visited).
		float cloud_l = 0.0f, cloud_r = 0.0f;
		unsigned n = st->n_active;
		for (unsigned k = 0; k < n; )
		{
			grain* g = &st->grains[k];
			g->delay += 1024 - g->speed;
			const int dl = g->delay;
			if (dl < (2 << 10)  ||  (int)((filled - 2) << 10) < dl)		// would cross a head: stop this grain
			{
				*g = st->grains[--n];
				continue;
			}
			const unsigned di = (unsigned)(dl >> 10);
			const int frac = dl & 1023;
			const unsigned i_new = (di <= w) ? (w - di) : (w + kBufferFrames - di);
			const unsigned i_old = (i_new == 0) ? (kBufferFrames - 1) : (i_new - 1);
			const short* a = buffer + 2 * i_new;
			const short* b = buffer + 2 * i_old;
			// Linear interpolation in integers; the 1/(32768 * 1024) scale is folded into the gains.
			const float s_l = (float)(a[0] * 1024 + (b[0] - a[0]) * frac);
			const float s_r = (float)(a[1] * 1024 + (b[1] - a[1]) * frac);
			g->env += g->denv;
			const float e = g->env;
			cloud_l += (s_l * g->gain[0] + s_r * g->gain[1]) * e;
			cloud_r += (s_l * g->gain[2] + s_r * g->gain[3]) * e;
			if (--g->env_left == 0)
			{
				env_step(g);
				if (3 <= g->stage)					// finished
				{
					*g = st->grains[--n];
					continue;
				}
			}
			k++;
		}
		st->n_active = n;

		const float wet = st->mix;
		blk->out_l[i] = in_l * (1.0f - wet) + cloud_l * (kMakeup * wet);
		blk->out_r[i] = in_r * (1.0f - wet) + cloud_r * (kMakeup * wet);
		st->mix += mix_step;

		if (++w == kBufferFrames)
			w = 0;
	}
	st->write_index = w;
	st->mix = target_mix;
}


//-----------------------------------------------------------------------------
// Descriptor
//-----------------------------------------------------------------------------

const mp_fx_desc mp_pichnett_desc =
{
	MP_ABI_VERSION,
	"com.grandsummoner.pichnett",	// id
	"Pichnett",						// name
	MP_VERSION(1, 0, 0),
	kParamCount,
	k_params,
	kParamPos,						// X-Y pad X
	kParamSize,						// X-Y pad Y
	sizeof(pichnett_state),			// state_bytes
	kBufferFrames * 4,				// buffer_bytes: 16-bit stereo
	pichnett_init,
	pichnett_reset,
	pichnett_process,
	pichnett_is_tail_active,
	MP_FX_CONTEXT_LIVE,				// Live FX only: the buffer is too big for a track insert
	0,								// choices
	"Grand, after E. Gillet",		// creator
	MP_CATEGORY_DELAY_LOOP,
};

MP_FX_ENTRY(mp_pichnett_desc);
