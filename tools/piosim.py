#!/usr/bin/env python3
"""Mini PIO assembler + cycle simulator + external-bus hardware model.
Checks ext_bus.pio against 573 / 4245 / 6502-peripheral timing rules."""
import re, random, sys

SYS_HZ = int(sys.argv[1]) if len(sys.argv) > 1 else 125_000_000
TICK_NS = 1e9 / SYS_HZ
PHI2_HZ = 1_022_727
SAMPLE_NS = 380
PIOFILE = 'ext_bus.pio'
SM1_DIV = None
FORCE_N = None

# ---------------------------------------------------------------- assembler
def assemble(src, prog):
    lines, labels, sideset, opt = [], {}, 0, False
    wrap_t = wrap = None
    defs = {}
    in_prog = False
    for raw in src.splitlines():
        l = raw.split(';')[0].strip()
        if not l: continue
        if l.startswith('.program'):
            in_prog = (l.split()[1] == prog); lines_n = 0
            continue
        if not in_prog: continue
        if l.startswith('.side_set'):
            p = l.split(); sideset = int(p[1]); opt = 'opt' in p; continue
        if l.startswith('.define'):
            t = l.split(); defs[t[-2]] = t[-1]; continue
        if l.startswith('.wrap_target'): wrap_t = len(lines); continue
        if l.startswith('.wrap'): wrap = len(lines) - 1; continue
        m = re.match(r'(?:public\s+)?(\w+):\s*(.*)', l)
        if m:
            labels[m.group(1)] = len(lines); l = m.group(2).strip()
            if not l: continue
        lines.append(l)
    RESERVED = {'next','prev','rel','pin','pins','pindirs','gpio','irq','x','y','null','status','isr','osr',
                'pc','exec','block','noblock','iffull','ifempty','clear','wait','set','side','side_set','opt',
                'public','wrap','jmp','in','out','push','pull','mov','nop','rev','not'}
    for nm in labels:
        assert nm not in RESERVED, f"label '{nm}' is a pioasm reserved word"
    maxdelay = (1 << (5 - sideset - (1 if opt else 0))) - 1
    ins = []
    for l in lines:
        side = None; delay = 0
        m = re.search(r'\[(\d+)\]', l)
        if m: delay = int(m.group(1)); l = l.replace(m.group(0), '')
        m = re.search(r'\bside\s+(\S+)', l)
        if m: side = int(m.group(1), 0); l = l.replace(m.group(0), '')
        assert delay <= maxdelay, f"delay {delay} too large in '{l}' (max {maxdelay})"
        assert side is not None or opt or sideset == 0 or True
        if sideset and not opt: assert side is not None, f"missing side in '{l}'"
        l = [defs.get(t, t) for t in l.replace(',', ' ').split()]
        ins.append(dict(op=l[0], a=l[1:], side=side, delay=delay, txt=' '.join(l)))
    if wrap is None: wrap = len(ins) - 1
    if wrap_t is None: wrap_t = 0
    return dict(ins=ins, labels=labels, wrap=wrap, wrap_t=wrap_t, sideset=sideset, opt=opt)

# ---------------------------------------------------------------- SM
class SM:
    def __init__(s, prog, div, **cfg):
        s.p = prog; s.div256 = int(round(div * 256)); s.acc = 0
        s.pc = prog['labels'].get(cfg.get('start'), 0) if cfg.get('start') else 0
        s.x = s.y = 0; s.osr = 0; s.isr = 0
        s.tx = []; s.rx = []
        s.delay = 0; s.first = True
        s.cfg = cfg
        s.dirs = 0; s.lev = 0          # pad drive for this SM
        s.executed = 0; s.in_times = []
    def pins_write(s, base, count, val, dirs=False):
        for i in range(count):
            b = 1 << (base + i)
            tgt = 'dirs' if dirs else 'lev'
            cur = getattr(s, tgt)
            cur = (cur | b) if (val >> i) & 1 else (cur & ~b)
            setattr(s, tgt, cur)
    def tick(s, pins_sync, now):
        s.acc += 256
        if s.acc < s.div256: return
        s.acc -= s.div256
        if s.delay: s.delay -= 1; return
        ins = s.p['ins'][s.pc]; op = ins['op']; a = ins['a']; c = s.cfg
        # side-set (first cycle of the instruction)
        if s.first and ins['side'] is not None and s.p['sideset']:
            nb = s.p['sideset']
            s.pins_write(c['side_base'], nb, ins['side'])
            s.dirs |= 0  # directions are set by C init
        s.first = False
        jump = None
        stall = False
        if op == 'nop': pass
        elif op == 'set':
            dst, v = a[0], int(a[1], 0)
            if dst == 'pins': s.pins_write(c['set_base'], c['set_count'], v)
            elif dst == 'x': s.x = v
            elif dst == 'y': s.y = v
        elif op == 'mov':
            dst, src = a[0], a[1]
            v = {'~null': 0xFFFFFFFF, 'null': 0}[src]
            if dst == 'osr': s.osr = v
            else: raise Exception('mov ' + dst)
        elif op == 'out':
            dst, n = a[0], int(a[1])
            v = s.osr & ((1 << n) - 1); s.osr >>= n
            if dst == 'pins': s.pins_write(c['out_base'], c['out_count'], v)
            elif dst == 'pindirs': s.pins_write(c['out_base'], c['out_count'], v, dirs=True)
            elif dst == 'y': s.y = v
            elif dst == 'x': s.x = v
            elif dst == 'null': pass
            else: raise Exception('out ' + dst)
        elif op == 'pull':
            noblock = 'noblock' in a
            if s.tx: s.osr = s.tx.pop(0)
            elif noblock: s.osr = s.x
            else: stall = True
        elif op == 'push':
            if len(s.rx) < 4: s.rx.append(s.isr); s.isr = 0
            else: stall = True
        elif op == 'in':
            n = int(a[1]); v = (pins_sync >> c['in_base']) & ((1 << n) - 1)
            s.in_times.append(now)
            s.isr = ((s.isr << n) | v) & 0xFFFFFFFF
        elif op == 'wait':
            pol, kind, n = int(a[0]), a[1], int(a[2])
            assert kind == 'gpio'
            if ((pins_sync >> n) & 1) != pol: stall = True
        elif op == 'jmp':
            cond = a[0] if len(a) == 2 else None
            tgt = s.p['labels'][a[-1]]
            if cond is None: jump = tgt
            elif cond == '!y':
                if s.y == 0: jump = tgt
            elif cond == 'y--':
                if s.y != 0: jump = tgt
                s.y = (s.y - 1) & 0xFFFFFFFF
            else: raise Exception(cond)
        else: raise Exception(op)
        if stall: return
        s.executed += 1
        s.delay = ins['delay']; s.first = True
        if jump is not None: s.pc = jump
        elif s.pc == s.p['wrap']: s.pc = s.p['wrap_t']
        else: s.pc += 1

# ---------------------------------------------------------------- hardware
class Hw:
    """74AHCT573 x2, 74LVC4245A, and a 6502-style 64K peripheral gated by
    (PHI2 high AND /OE low)."""
    def __init__(s):
        s.lo = s.hi = 0
        s.mem = {}
        s.viol = []
        s.phi2 = 0; s.t_rise = 0; s.t_fall = 0
        s.last = {}                     # last change time of signals
        s.prev = {}
        s.trans = []                    # observed cycles (rw, addr, data)
        s.sel_cycle = None
        s.dbus = None
        s.period = []; s.high = []
        s.stats = {'rw_setup': 1e9, 'addr_setup': 1e9, 'oe_hold': 1e9, 'rw_hold': 1e9,
                   'data_hold': 1e9, 'ale_pulse': 1e9, 'ale_hold': 1e9, 'ale_setup': 1e9,
                   'read_valid_before_fall': 1e9, 'data_setup_w': 1e9}
        s.rises = []; s.ad_last_change = 0; s.ale_fall = {'lo': -1e9, 'hi': -1e9}
        s.ale_rise = {'lo': -1e9, 'hi': -1e9}
        s.ad_prev = None
        s.t_data_driven = None
        s.oe_fall_t = None
    def memrd(s, a): return s.mem.get(a, (a * 7 + (a >> 8) * 13 + 0x5A) & 0xFF)
    def v(s, msg, now): s.viol.append((round(now), msg))

    def step(s, now, sms, ad_pico):
        """ad_pico: (value, driven_mask) from the Pico side. returns pad levels
        for the external-driven AD lines (and ad value seen)."""
        pad = sms['pad']                # dict pin -> level (pico-driven), others float
        g = lambda p: (pad >> p) & 1
        ale_lo, ale_hi, oe, rw, phi2 = g(10), g(11), g(12), g(13), g(14)
        ad_val, ad_mask = ad_pico
        # ---- AD pad as seen by everyone
        driven_by_pico = ad_mask == 0xFF
        enabled = (oe == 0)
        a2b = enabled and rw == 1
        b2a = enabled and rw == 0
        # contention: pico drives while 4245 drives toward it
        if a2b and ad_mask:
            s.v(f'CONTENTION: pico drives AD (mask {ad_mask:02x}) while 4245 A->B', now)
        # --- 5V data bus
        dbus = None
        if b2a:
            dbus = ad_val if driven_by_pico else None
            if not driven_by_pico: s.v('write with AD not driven by pico', now)
        sel = phi2 and enabled
        # peripheral drives on reads, 'access time' 200 ns after phi2 rise (and OE low)
        if sel and rw == 1:
            addr = (s.hi << 8) | s.lo
            if s.sel_t0 is None: s.sel_t0 = now
            if now - s.sel_t0 >= 200: dbus = s.memrd(addr)
        else:
            s.sel_t0 = None
        # AD value presented to Pico
        ad_seen = ad_val if driven_by_pico else (dbus if a2b and dbus is not None else s.ad_float)
        if not ad_mask and a2b and dbus is None: ad_seen = s.ad_float
        s.ad_float = ad_seen
        # ---- 573 latches (transparent while LE high)
        ad_for_latch = ad_val if driven_by_pico else ad_seen
        if ale_lo: s.lo = ad_for_latch
        if ale_hi: s.hi = ad_for_latch
        # ---- timing/rule checks on edges
        P = s.prev
        def ch(name, val): return name in P and P[name] != val
        t = now
        if ch('ale_lo', ale_lo):
            if ale_lo: s.ale_rise['lo'] = t
            else:
                s.ale_fall['lo'] = t
                s.stats['ale_pulse'] = min(s.stats['ale_pulse'], t - s.ale_rise['lo'])
                s.stats['ale_setup'] = min(s.stats['ale_setup'], t - s.ad_last_change)
            if phi2: s.v('ALE_LO changed while PHI2 high', now)
        if ch('ale_hi', ale_hi):
            if ale_hi: s.ale_rise['hi'] = t
            else:
                s.ale_fall['hi'] = t
                s.stats['ale_pulse'] = min(s.stats['ale_pulse'], t - s.ale_rise['hi'])
                s.stats['ale_setup'] = min(s.stats['ale_setup'], t - s.ad_last_change)
            if phi2: s.v('ALE_HI changed while PHI2 high', now)
        if ale_lo and ale_hi: s.v('both ALE high together', now)
        # AD data change vs ALE hold
        if s.ad_prev is not None and ad_for_latch != s.ad_prev and ad_mask:
            s.ad_last_change = t
            for k in ('lo', 'hi'):
                if k == 'lo' and ale_lo or k == 'hi' and ale_hi: continue
                dt = t - s.ale_fall[k]
                if dt < 1e8: s.stats['ale_hold'] = min(s.stats['ale_hold'], dt)
        s.ad_prev = ad_for_latch
        if ch('rw', rw):
            if phi2: s.v('R/W changed while PHI2 high', now)
            s.stats['rw_hold'] = min(s.stats['rw_hold'], t - s.t_fall) if not phi2 else s.stats['rw_hold']
            if enabled: s.v('R/W changed while 4245 enabled (DIR glitch)', now)
            s.rw_t = t
        if ch('oe', oe):
            if oe == 0:
                if not phi2: s.v('/OE low while PHI2 low', now)
                s.oe_fall_t = t
            else:
                s.stats['oe_hold'] = min(s.stats['oe_hold'], t - s.t_fall)
                if phi2: s.v('/OE rose while PHI2 high', now)
                s.stats['data_hold'] = min(s.stats['data_hold'], t - s.t_fall)
        if ch('phi2', phi2):
            if phi2:
                s.period.append(t - s.t_rise) if s.t_rise else None
                s.t_rise = t; s.rises.append(t)
                # setups before rise
                s.stats['addr_setup'] = min(s.stats['addr_setup'], t - max(s.ale_fall['lo'], s.ale_fall['hi']))
                s.stats['rw_setup'] = min(s.stats['rw_setup'], t - getattr(s, 'rw_t', -1e9)) if hasattr(s, 'rw_t') else s.stats['rw_setup']
                if ale_lo or ale_hi: s.v('ALE high at PHI2 rise', now)
                if enabled: s.v('/OE already low at PHI2 rise (ok only if before)', now) if False else None
            else:
                s.high.append(t - s.t_rise)
                s.t_fall = t
                # peripheral samples at fall
                if s.sel_prev:
                    rwv = rw; addr = (s.hi << 8) | s.lo
                    if rwv == 0:
                        d = s.dbus_prev
                        if d is None: s.v('write cycle: data bus undriven at fall', now); d = 0
                        s.mem[addr] = d
                        s.trans.append(('W', addr, d))
                        s.stats['data_setup_w'] = min(s.stats['data_setup_w'], t - s.t_rise)
                    else:
                        d = s.dbus_prev
                        if d is None: s.v('read cycle: data bus undriven at fall', now); d = 0
                        s.trans.append(('R', addr, d))
                        s.stats['read_valid_before_fall'] = min(s.stats['read_valid_before_fall'],
                                                               t - (s.sel_t0 + 200 if s.sel_t0 is not None else t))
        # address stability while selected
        if sel:
            addr = (s.hi << 8) | s.lo
            if s.sel_addr is None: s.sel_addr = (addr, rw)
            elif s.sel_addr != (addr, rw): s.v('address/RW changed during selected cycle', now)
        else: s.sel_addr = None
        s.sel_prev = sel; s.dbus_prev = dbus if dbus is not None else s.dbus_prev_keep(dbus)
        P.update(ale_lo=ale_lo, ale_hi=ale_hi, oe=oe, rw=rw, phi2=phi2)
        return ad_seen
    sel_t0 = None; sel_addr = None; sel_prev = False; dbus_prev = None; ad_float = 0
    def dbus_prev_keep(s, d): return None

def run(duration_us, traffic, verbose=False, seed=1):
    random.seed(seed)
    phi2p = assemble(open(PIOFILE).read(), 'ext_phi2')
    busp = assemble(open(PIOFILE).read(), 'ext_bus')
    n_ins = len(phi2p['ins']) + len(busp['ins'])
    assert n_ins <= 32, f'{n_ins} instructions'
    s0 = SM(phi2p, SYS_HZ / (16 * PHI2_HZ), side_base=14, side_count=1)
    s1 = SM(busp, SM1_DIV or SYS_HZ / 62.5e6, out_base=2, out_count=8, in_base=2, set_base=10,
            set_count=3, side_base=13, start='bus_start')
    # C-side init
    s0.dirs = 1 << 14
    s1.dirs = (0xFF << 2) | (7 << 10) | (1 << 13)
    s1.lev = (1 << 12) | (1 << 13)          # /OE=1, R/W=1
    s1.x = 0
    sample_n = max(0, min(63, int((SAMPLE_NS - 20) / (1e9 / 62.5e6)) - 2))
    if FORCE_N is not None: sample_n = FORCE_N
    hw = Hw()
    hist = [0, 0, 0]
    ticks = int(duration_us * 1000 / TICK_NS)
    # CPU model
    ops = traffic; opi = 0; next_t = 2000.0; waiting_read = None
    expected = []      # (rw, addr, data) in order
    ref = {}
    errors = []
    reads_done = 0
    cpu_log = []
    for tk in range(ticks):
        now = tk * TICK_NS
        # pad composition
        dirs = s0.dirs | s1.dirs
        lev = (s0.lev & s0.dirs) | (s1.lev & s1.dirs)
        pad = lev & dirs
        # undriven control pins float low (not used)
        ad_val = (pad >> 2) & 0xFF; ad_mask = (dirs >> 2) & 0xFF
        sms = {'pad': pad | ((~dirs) & (1 << 14) and 0)}
        ad_seen = hw.step(now, sms, (ad_val, ad_mask))
        # pins as seen by PIO: AD from 4245/pico, controls from pad
        full = pad & ~(0xFF << 2) | (ad_seen << 2)
        hist = [full] + hist[:2]
        sync = hist[2]
        s0.tick(sync, now); s1.tick(sync, now)
        # ---- CPU
        if waiting_read is not None:
            if s1.rx:
                v = s1.rx.pop(0) & 0xFF
                exp = waiting_read
                if v != exp: errors.append((round(now), f'read mismatch got {v:02x} exp {exp:02x}'))
                reads_done += 1; waiting_read = None
                next_t = now + ops[opi - 1][3]
        elif opi < len(ops) and now >= next_t and len(s1.tx) < 4:
            kind, addr, data, gap = ops[opi]; opi += 1
            if kind == 'W':
                word = 1 | 2 | ((addr & 0xFF) << 2) | ((addr >> 8) << 10) | (data << 18)
                s1.tx.append(word); ref[addr] = data
                expected.append(('W', addr, data)); next_t = now + gap
            else:
                word = 1 | ((addr & 0xFF) << 2) | ((addr >> 8) << 10) | (sample_n << 26)
                s1.tx.append(word)
                exp = ref.get(addr, (addr * 7 + (addr >> 8) * 13 + 0x5A) & 0xFF)
                expected.append(('R', addr, exp)); waiting_read = exp
    hw.s1 = s1
    return hw, expected, errors, reads_done, opi, sample_n

if __name__ == '__main__':
    dur = float(sys.argv[2]) if len(sys.argv) > 2 else 3000
    random.seed(7)
    def traf(n, gapmax, addrs):
        o = []
        for _ in range(n):
            a = random.choice(addrs)
            if random.random() < 0.5: o.append(('W', a, random.randrange(256), random.choice([0, 0, 500, gapmax * random.random()])))
            else: o.append(('R', a, 0, random.choice([0, 0, 300, gapmax * random.random()])))
        return o
    addrs = [0xC200, 0xC2FF, 0xCFFF, 0xD100, 0xD1AA, 0xDFFF, 0xD155, 0xC300, 0xD2A5, 0xCA00, 0xC2FE, 0xD1FF]
    ops = traf(int(dur / 3), 4000, addrs)
    hw, exp, errs, nread, nops, sn = run(dur, ops)
    # compare observed bus cycles against what the CPU asked for (only completed ones)
    obs = hw.trans
    n = min(len(obs), len(exp))
    mism = [(i, obs[i], exp[i]) for i in range(n) if obs[i] != exp[i]]
    print(f'sys={SYS_HZ/1e6:.0f}MHz sample_n={sn} ops issued={nops} bus cycles observed={len(obs)} reads checked={nread}')
    print('order/data mismatches vs CPU request stream:', len(mism), mism[:3])
    print('read-return mismatches:', errs[:3], len(errs))
    import statistics as st
    if hw.period:
        pm = st.mean(hw.period); print(f'PHI2 period mean {pm:.1f} ns ({1e9/pm/1e6:.5f} MHz)  min {min(hw.period):.0f} max {max(hw.period):.0f}  high mean {st.mean(hw.high):.0f} min {min(hw.high):.0f}')
    print('violations:', len(hw.viol)); [print('  ', v) for v in hw.viol[:8]]
    for k, v in hw.stats.items(): print(f'  {k:24s} {v:8.1f} ns')
