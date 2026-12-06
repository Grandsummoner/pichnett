# Pichnett

A granular texture **Live FX** for the 1010music Bento (firmware 1.7.1 with plugin support). It records what you play
into a 1.3 second buffer and plays it back as a cloud of up to four overlapping grains. It is a reduced port of the
delay-granular mode of **Beads by Émilie Gillet (pichenettes)**, used under her MIT license; see `NOTICE.md`.

**Status: built and checked on the desktop and in an emulator. It has not been run on a Bento.**

## Use
Copy `card/Plugins` to the root of the microSD card (merge with an existing `Plugins` folder). On the device it appears
after the built-in effects in the Live FX browser for pad A or B.

| Control | What it does |
|---|---|
| X pad | **Position**: how far back in the recent past the grains are taken from |
| Y pad | **Size**: the bottom quarter plays grains **reversed** (long to short); above it grains grow from 8 ms to 0.6 s, with the middle at about 40 ms |
| (fixed defaults) | Density 0.7 (about 30 grains/s), Shape 0.6, Pitch 0, Random 0.3, Dry/Wet 0.65 |

Only X and Y can move in a Live FX, so the other five parameters stay at their defaults; change the defaults in
`k_params` in the source if you want a different starting texture. Each touch of the pad starts from silence (the
buffer holds nothing from before); grains begin about 20 ms in and the usable history grows to 1.3 s.

## What was reduced compared with Beads
32 grains became 4, Hermite interpolation became linear, the separate randomness controls became one, and the reverb,
diffusion, wavetable, freeze and feedback parts are not included. The grain envelope is evaluated every 16 frames and
ramped in between (at most 0.17 of full scale from the exact curve for very short, steep grains; energy within 1%).
The pad's Y axis uses its own size curve, not Beads' (Beads' middle is a 5 ms tick).

## What was checked (and what was not)
- SDK checks (`mpsdk test`): finite and bounded output, in-place equals out-of-place, reset equals fresh, the tail ends.
- The SDK build's own load check: the plugin imports only `sqrtf` and `expf`; the card file is 5.0 KB.
- `tests/fuzz.c` (AddressSanitizer and UBSan): 120 scenarios on four sample rates, random parameters, engagement
  toggles, block sizes 1 to 300 and resets: no errors, no non-finite output, and **the output is identical whatever the
  buffer held before**, so nothing is read before it is written.
- CPU, in a Cortex-M7 emulator running the real compiled code (`tools/cost`): about **85 instructions per sample at
  rest and at most about 316 with all four grains busy**, against the 500-cycle (5%) budget in the developer guide.
  Instructions are not cycles; the real figure on the device is unmeasured. **If the device turns Pichnett off for
  using too much CPU, lower `kNumGrains` in the source from 4 to 3 (about 250).**
- Level on a test signal: the wet signal is 0.4 to 0.76 of the input RMS across the pad, with peaks up to 1.0 for a
  0.8 peak input. Loud input at extreme settings can exceed full scale (the plugin does not limit).
- **Not done:** any run on a real Bento, any listening test, any measurement of real cycle cost.

## Build and test
Needs the unpacked 1010music plugin SDK, `arm-none-eabi-gcc` and `gcc`:
```
BENTO_PLUGIN_SDK=/path/to/bento-plugin-sdk-1.0.0 scripts/check.sh      # tests, fuzz, warnings, card-ready build into card/
BENTO_PLUGIN_SDK=/path/to/bento-plugin-sdk-1.0.0 tools/cost/measure.sh # emulated CPU cost (pip install unicorn==2.1.4 pyelftools)
```
