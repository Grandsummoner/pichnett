#!/bin/sh
# Count the instructions the real compiled plugin executes per audio sample, in a Cortex-M7 emulator.
# Needs: arm-none-eabi-gcc, pip install unicorn==2.1.4 pyelftools, and BENTO_PLUGIN_SDK (for the header).
set -e
SDK="${BENTO_PLUGIN_SDK:?set BENTO_PLUGIN_SDK to the unpacked bento-plugin-sdk folder}"
cd "$(dirname "$0")"
FLAGS="-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O2 -g -std=gnu99 -ffunction-sections -fdata-sections -fno-common -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables"
arm-none-eabi-gcc $FLAGS -I "$SDK/include" -c ../../plugins/pichnett/pichnett.c -o pich.o
arm-none-eabi-gcc $FLAGS -I "$SDK/include" -c harness.c -o harness.o
arm-none-eabi-gcc $FLAGS -c start.S -o start.o
arm-none-eabi-gcc -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -nostartfiles --specs=nosys.specs -Wl,--gc-sections -T link.ld start.o harness.o pich.o -lm -lc -lgcc -o harness.elf 2>/dev/null
python3 grid2.py
python3 env_check.py
