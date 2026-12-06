import struct, subprocess, sys, collections
from run_cost import *
def profile(params, engaged=1, blocks=130, skip=60):
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB); u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M7)
    u.reg_write(UC_ARM_REG_C1_C0_2, 0xf << 20); u.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
    u.mem_map(0x08000000, 0x100000); u.mem_map(0x20000000, 0x100000)
    with open(ELF, 'rb') as f:
        for seg in ELFFile(f).iter_segments():
            if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']: u.mem_write(seg['p_paddr'], seg.data())
    for i, v in enumerate(params): u.mem_write(nm['g_params'] + 4 * i, struct.pack('<f', v))
    u.mem_write(nm['g_blocks'], struct.pack('<I', blocks)); u.mem_write(nm['g_engaged'], struct.pack('<I', engaged))
    hits = collections.Counter(); st = {'blk': 0}
    def hook(uc, addr, size, _):
        if main_lo <= addr < main_hi or start_lo <= addr < start_hi: return
        if addr == proc: st['blk'] += 1
        if st['blk'] > skip: hits[addr] += 1
    u.hook_add(UC_HOOK_CODE, hook); u.reg_write(UC_ARM_REG_SP, 0x200ffff0)
    try: u.emu_start(nm['_start'] | 1, 0, count=400_000_000)
    except UcError: pass
    return hits, blocks - skip
def by_line(hits, nblocks):
    addrs = sorted(hits)
    out = subprocess.check_output(['arm-none-eabi-addr2line', '-e', ELF] + ['%x' % a for a in addrs]).decode().split('\n')
    agg = collections.Counter(); fn = collections.Counter()
    for a, l in zip(addrs, out):
        key = l.split('/')[-1]
        agg[key] += hits[a]
    return agg
src = open('../../plugins/pichnett/pichnett.c').read().split('\n')
for name, p in (("Y at maximum (grains busy)", [0.35, 1.0, 0.5, 0.6, 0, 0.3, 0.65]),):
    hits, nb = profile(p)
    agg = by_line(hits, nb); tot = sum(agg.values())
    print('\n== %s: %.1f instructions/sample over %d blocks' % (name, tot / (nb * 128), nb))
    for k, v in agg.most_common(30):
        ln = int(k.split(':')[1].split()[0]) if k.startswith('pichnett.c:') else 0
        print('%6.1f/smp  %-22s %s' % (v / (nb * 128), k.split(' ')[0], src[ln - 1].strip()[:70] if ln else ''))
