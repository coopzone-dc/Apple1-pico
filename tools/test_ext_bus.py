import sys, random, statistics as st
sys.argv = ['x', sys.argv[1] if len(sys.argv) > 1 else '125000000']
import piosim
def traffic(n, mode, seed=3):
    random.seed(seed)
    addrs = [0xC200,0xC2FF,0xCFFF,0xD100,0xD1AA,0xDFFF,0xD155,0xC300,0xD2A5,0xCA00,0xC2FE,0xD1FF,0xC2AA]
    o = []
    for _ in range(n):
        a = random.choice(addrs); k = random.choice('WR')
        gap = {'burst': 0, 'mixed': random.choice([0,0,300,2500*random.random()]), 'slow': 3000}[mode]
        o.append((k, a, random.randrange(256) if k=='W' else 0, gap))
    return o
def report(name, dur, mode, mutate=None):
    hw, exp, errs, nread, nops, sn = piosim.run(dur, traffic(int(dur/2), mode))
    obs = hw.trans; n = min(len(obs), len(exp))
    mism = sum(1 for i in range(n) if obs[i] != exp[i])
    return hw, dict(name=name, cycles=len(obs), mism=mism, rderr=len(errs), viol=len(hw.viol), sn=sn)
for mode in ('burst', 'mixed', 'slow'):
    hw, r = report(mode, 1500 if mode != 'slow' else 1200, mode)
    print(r)
    for k in ('rw_setup','addr_setup','oe_hold','data_hold','ale_pulse','ale_hold','ale_setup','data_setup_w'):
        print(f'   {k:14s} {hw.stats[k]:7.1f} ns', end='')
    print()
print('PHI2 period: mean %.1f ns  min %.0f max %.0f  | high min %.0f max %.0f' % (st.mean(hw.period), min(hw.period), max(hw.period), min(hw.high), max(hw.high)))
