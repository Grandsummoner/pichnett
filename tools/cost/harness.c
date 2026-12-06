// Bare-metal harness for counting instructions of a plugin's process() in an emulator (not part of the plugin).
#include "1010music_plugin.h"

extern const mp_fx_desc mp_pichnett_desc;

#define FRAMES 128
volatile unsigned g_blocks = 0;			// set by the runner
volatile unsigned g_engaged = 1;
volatile float g_params[32];			// set by the runner
static float in_l[FRAMES], in_r[FRAMES], out_l[FRAMES], out_r[FRAMES];
static unsigned char state[1024] __attribute__((aligned(8)));
static unsigned char ring[256 * 1024] __attribute__((aligned(8)));
static mp_transport tr = { 48000.0f, 120.0f, 0, 1 };

__attribute__((section(".harness"), noinline)) int main(void)
{
	unsigned seed = 12345;
	for (int i = 0; i < FRAMES; i++)		// deterministic noise-like input (a different value per block is not needed)
	{
		seed = seed * 1664525u + 1013904223u;
		in_l[i] = ((int)(seed >> 8) - 8388608) * (0.4f / 8388608.0f);
		seed = seed * 1664525u + 1013904223u;
		in_r[i] = ((int)(seed >> 8) - 8388608) * (0.4f / 8388608.0f);
	}
	mp_init_info info = { 48000.0f, ring, sizeof(ring), 0 };
	mp_pichnett_desc.init(state, &info);
	float params[32];
	for (unsigned i = 0; i < mp_pichnett_desc.param_count; i++)
		params[i] = g_params[i];
	mp_fx_block blk = { in_l, in_r, out_l, out_r, FRAMES, params, 0xffffffffu, &tr, g_engaged, 0, 0 };
	for (unsigned b = 0; b < g_blocks; b++)
		mp_pichnett_desc.process(state, &blk);
	for (;;) __asm__ volatile("bkpt #0");
}
