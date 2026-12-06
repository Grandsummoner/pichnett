import struct, subprocess, sys
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.arm_const import *

ELF = 'harness.elf'
nm = dict((l.split()[2], int(l.split()[0], 16)) for l in subprocess.check_output(['arm-none-eabi-nm', ELF]).decode().splitlines() if len(l.split()) == 3)
sym_sizes = {}
for l in subprocess.check_output(['arm-none-eabi-nm', '-S', ELF]).decode().splitlines():
    p = l.split()
    if len(p) == 4: sym_sizes[p[3]] = int(p[1], 16)
main_lo, main_hi = nm['main'] & ~1, (nm['main'] & ~1) + sym_sizes['main']
start_lo, start_hi = nm['_start'] & ~1, (nm['_start'] & ~1) + 8
proc = nm['pichnett_process'] & ~1

def run(params, engaged=1, blocks=200, measure_last=120):
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB); u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M7)
    u.reg_write(UC_ARM_REG_C1_C0_2, 0xf << 20); u.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
    u.mem_map(0x08000000, 0x100000); u.mem_map(0x20000000, 0x100000)
    with open(ELF, 'rb') as f:
        for seg in ELFFile(f).iter_segments():
            if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']:
                u.mem_write(seg['p_paddr'], seg.data())
    for i, v in enumerate(params): u.mem_write(nm['g_params'] + 4 * i, struct.pack('<f', v))
    u.mem_write(nm['g_blocks'], struct.pack('<I', blocks)); u.mem_write(nm['g_engaged'], struct.pack('<I', engaged))
    st = {'n': 0, 'marks': []}
    def hook(uc, addr, size, _):
        if main_lo <= addr < main_hi or start_lo <= addr < start_hi: return
        if addr == proc: st['marks'].append(st['n'])
        st['n'] += 1
    u.hook_add(UC_HOOK_CODE, hook)
    u.reg_write(UC_ARM_REG_SP, 0x200ffff0)
    try: u.emu_start(nm['_start'] | 1, 0, count=400_000_000)
    except UcError: pass
    marks = st['marks'] + [st['n']]
    per_block = [marks[i + 1] - marks[i] for i in range(len(marks) - 1)]
    last = per_block[-measure_last:]
    return len(per_block), sum(last) / len(last) / 128, max(last) / 128, min(last) / 128

SC = [("default (Live FX, pad centred)",          [0.35, 0.5, 0.5, 0.6, 0, 0.3, 0.65], 1),
      ("worst: density max, long grains",           [0.35, 0.9, 1.0, 0.6, 0, 0.3, 1.0], 1),
      ("worst: density max, pitch +24",             [0.35, 0.9, 1.0, 0.6, 24, 0.3, 1.0], 1),
      ("worst: density max, reversed grains",       [0.35, 0.1, 1.0, 0.6, 0, 0.3, 1.0], 1),
      ("worst: density max, short grains",          [0.35, 0.34, 1.0, 0.6, 0, 1.0, 1.0], 1),
      ("idle: not engaged, nothing playing",        [0.35, 0.5, 0.5, 0.6, 0, 0.3, 0.65], 0)]
if __name__ == '__main__':
    print('%-40s %7s %10s %10s %10s' % ('scenario', 'blocks', 'avg i/smp', 'max i/smp', 'min i/smp'))
    for name, p, e in SC:
        n, avg, mx, mn = run(p, e)
        print('%-40s %7d %10.1f %10.1f %10.1f' % (name, n, avg, mx, mn), flush=True)
