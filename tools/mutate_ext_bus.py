"""Mutation tests: break ext_bus.pio on purpose and confirm the simulator notices.
Run from the tools/ folder:  python3 mutate_ext_bus.py"""
import sys, re
sys.argv = ['x', '125000000']
import piosim, test_ext_bus as test_all
src = open('ext_bus.pio').read()

def trial(name, pio=None, div=None, forcen=None, mode='mixed'):
    piosim.PIOFILE = 'ext_bus.pio'
    if pio is not None:
        assert pio != src, name + ': mutation did not change the program'
        open('mut.pio', 'w').write(pio); piosim.PIOFILE = 'mut.pio'
    piosim.SM1_DIV = div; piosim.FORCE_N = forcen
    try:
        hw, r = test_all.report(name, 900, mode)
        kinds = sorted({v[1].split(' (')[0][:40] for v in hw.viol})[:3]
        print(f"{name:42s} mism={r['mism']:3d} rderr={r['rderr']:3d} viol={r['viol']:5d} {kinds}")
    except AssertionError as e:
        print(f'{name:42s} ASSEMBLER: {e}')
    piosim.SM1_DIV = None; piosim.FORCE_N = None

trial('baseline (expect all zeros)')
trial('sample too late (N=45)', forcen=45)
trial('sample too early (N=1)', forcen=1)
trial('SM1 clock 3x slower (addr overrun)', div=6.0)
trial('release AD only AFTER /OE low',
      pio=re.sub(r"do_read:\n.*?read_wait:", "do_read:\n    out y, 6\n    wait 1 gpio PHI2_GPIO\n    set pins, 0b000\n    out pindirs, 8\nread_wait:", src, flags=re.S))
trial('R/W flips with /OE at same time',
      pio=re.sub(r"(    set pins, 0b100[^\n]*\n)(    mov osr, ~null   side 1[^\n]*\n)", r"    mov osr, ~null   side 1\n    set pins, 0b100\n", src, count=1))
trial('idle cycles skip PHI2 alignment',
      pio=re.sub(r"no_request:\n    wait 1 gpio PHI2_GPIO[^\n]*\n    jmp cycle_end", "no_request:\n    jmp cycle_end", src))
