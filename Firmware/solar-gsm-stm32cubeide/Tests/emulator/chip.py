"""Enough of an STM32F103C8 to run the real firmware file, register by register.

The CPU is Unicorn (QEMU's ARM core). The peripherals below follow ST's reference
manual RM0008 for the parts the firmware uses, and complain when the firmware does
something the chip would ignore or punish. It is a model, not a chip: it proves
the program's logic and register use, not currents or analog behaviour.
"""
import struct
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.arm_const import *

FLASH, RAM, MHZ = 0x08000000, 0x20000000, 8
GPIO = {0x40010800: 'A', 0x40010C00: 'B', 0x40011000: 'C', 0x40011400: 'D'}
SFTRST, PORRST, PINRST, IWDGRST = 1 << 28, 1 << 27, 1 << 26, 1 << 29


class Reset(Exception):
    pass


class Chip:
    def __init__(self, elf, board, lse=True, hse=True, lsi_hz=40000):
        self.board, self.lse_ok, self.hse_ok, self.lsi_hz = board, lse, hse, lsi_hz
        self.us = 0.0                   # absolute time
        self.flash = bytearray(b'\xff' * 65536)
        self.wfi, self.wfe = [], []
        with open(elf, 'rb') as f:
            e = ELFFile(f)
            for s in e.iter_segments():
                if s['p_type'] == 'PT_LOAD' and s['p_filesz']:
                    a = s['p_paddr'] - FLASH
                    self.flash[a:a + s['p_filesz']] = s.data()
            text = e.get_section_by_name('.text')
            self.sym = {s.name: s['st_value'] for s in e.get_section_by_name('.symtab').iter_symbols()}
            code, base = text.data(), text['sh_addr']
            # every WFI/WFE that is really an instruction, found with a linear Thumb-2 sweep per function
            funcs = [(s['st_value'] & ~1, s['st_size']) for s in e.get_section_by_name('.symtab').iter_symbols()
                     if s['st_info']['type'] == 'STT_FUNC' and s['st_size']]
            for a, n in funcs:
                p = a - base
                while 0 <= p < min(a - base + n, len(code)):
                    h = struct.unpack_from('<H', code, p)[0]
                    if h == 0xBF30: self.wfi.append(base + p)
                    if h == 0xBF20: self.wfe.append(base + p)
                    p += 4 if (h >> 11) in (0x1D, 0x1E, 0x1F) else 2
        self.wfi, self.wfe = sorted(set(self.wfi)), sorted(set(self.wfe))
        # backup domain
        self.bkp = [0] * 11
        self.bdcr = 0
        self.rtc = dict(cnt=0, prl=0x7FFF, alr=0xFFFFFFFF, alrf=0, cnf=0, rsf=0, t=0.0)
        self.csr_flags = PORRST | PINRST
        self.sbf = self.wuf = 0
        self.iwdg, self.lsion = None, 0
        self.stats = dict(awake=0.0, standby=0.0, stop=0.0, resets=0, wakes=0)
        self.flash_erases = 0
        self.warp = 1                   # > 1 skips through a hang faster

    # ---- one run from reset to the next reset -----------------------------
    def boot(self):
        """Runs until the chip resets. Returns the reason."""
        uc = self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M3)
        uc.mem_map(FLASH, 65536)
        uc.mem_write(FLASH, bytes(self.flash))
        uc.mem_map(RAM, 20480)
        uc.mem_write(RAM, b'\xA5' * 20480)          # RAM is junk after Standby
        uc.mmio_map(0x40000000, 0x24000, self._rd(0x40000000), None, self._wr(0x40000000), None)
        uc.mmio_map(0x42000000, 0x480000, self._bb_rd, None, self._bb_wr, None)     # bit-band alias
        uc.mmio_map(0xE0000000, 0x10000, self._rd(0xE0000000), None, self._wr(0xE0000000), None)
        self.regs = {}
        self.gpio = {n: dict(crl=0x44444444, crh=0x44444444, odr=0) for n in 'ABCD'}
        self.clk = dict(cr=0x83, cfgr=0, apb1=0, apb2=0)
        self.pwr_cr = 0
        self.ewup = 0
        self.lsion = 0                      # a system reset clears LSION
        self.syst = dict(ctrl=0, load=0, next=None, pend=False)
        self.nvic = 0
        self.uart = {1: dict(cr1=0, brr=0, busy=0.0, rx=None), 2: dict(cr1=0, brr=0, busy=0.0, rx=None)}
        self.adc = dict(cr2=0, sqr3=0, eoc=0)
        self.fl = dict(keys=0, cr=0x80, ar=0)
        self.scr = 0
        self.event = False
        self.t_boot = self.us
        self.cyc0 = self.us
        self.why = None
        self.fault = None
        self.stats['wakes'] += 1
        uc.hook_add(UC_HOOK_BLOCK, self._block)
        for a in self.wfi: uc.hook_add(UC_HOOK_CODE, self._wfi, begin=a, end=a)
        for a in self.wfe: uc.hook_add(UC_HOOK_CODE, self._wfe, begin=a, end=a)
        uc.hook_add(UC_HOOK_MEM_WRITE, self._flash_write, begin=FLASH, end=FLASH + 65535)
        sp, pc = struct.unpack('<II', self.flash[:8])
        uc.reg_write(UC_ARM_REG_SP, sp)
        self.frames = 0
        while self.why is None:
            self.stop_reason = None
            try:
                uc.emu_start(pc | 1, 0xFFFFFFFE)
            except UcError as e:
                if uc.reg_read(UC_ARM_REG_PC) == 0xFFFFFFF8 and self.frames: self.stop_reason = 'eret'      # return from interrupt
                else: raise RuntimeError(f'CPU fault {e} at {uc.reg_read(UC_ARM_REG_PC):#x}, us={self.us:.0f}')
            if self.fault:
                raise RuntimeError(self.fault)
            pc = uc.reg_read(UC_ARM_REG_PC)
            if self.stop_reason == 'eret':
                pc = self._pop()
            elif self.stop_reason == 'sleep':
                pc += 2
            if self.why is None:
                pc = self._irq(pc)
        self.flash = bytearray(uc.mem_read(FLASH, 65536))
        self.stats['awake'] += self.us - self.t_boot - getattr(self, 'slept', 0)
        self.slept = 0
        return self.why

    def _stop(self, r):
        self.stop_reason = r
        self.uc.emu_stop()

    def _reset(self, why, flags):
        self.csr_flags |= flags | PINRST
        self.why = why
        self.stats['resets'] += 1
        if why != 'iwdg':
            self.iwdg = None if why in ('soft', 'standby') else self.iwdg
        self.iwdg = None                    # a reset stops the software watchdog
        self._stop('reset')

    # ---- time and interrupts ----------------------------------------------
    def _advance(self, us):
        self.us += us
        r = self.rtc
        hz = self._rtc_hz()
        if hz:
            step = (r['prl'] + 1) / hz * 1e6
            while self.us - r['t'] >= step:
                r['t'] += step
                r['cnt'] = (r['cnt'] + 1) & 0xFFFFFFFF
                if r['cnt'] == r['alr']: r['alrf'] = 1
        else:
            r['t'] = self.us
        s = self.syst
        if s['next'] is not None and self.us >= s['next']:
            s['next'] += (s['load'] + 1) / MHZ
            if s['next'] <= self.us: s['next'] = self.us + (s['load'] + 1) / MHZ
            s['pend'] = True
        self.board.tick(self)
        if self.uart[2]['rx'] is None and (self.uart[2]['cr1'] & 0x2004) == 0x2004:
            self.uart[2]['rx'] = self.board.uart_rx(self)
        if self.iwdg and self.us - self.iwdg['t'] > self.iwdg['period']():
            self.csr_flags |= IWDGRST
            self._reset('iwdg', IWDGRST)

    def _rtc_hz(self):
        if not self.bdcr & 0x8000: return 0
        sel = self.bdcr >> 8 & 3
        return {1: 32768 if self.lse_ok and self.bdcr & 1 else 0, 2: self.lsi_hz if self.lsion or self.iwdg else 0}.get(sel, 0)

    def _pending(self):
        if self.uart[2]['rx'] is not None and self.uart[2]['cr1'] & 0x20 and self.nvic >> 38 & 1: return 38 + 16
        if self.syst['pend'] and self.syst['ctrl'] & 2: return 15
        return 0

    def _block(self, uc, addr, size, _):
        self._advance(max(size // 2, 1) * 1.25 / MHZ * self.warp)
        if self._pending() and not uc.reg_read(UC_ARM_REG_PRIMASK) and self.stop_reason is None and not self.frames:
            self._stop('irq')

    def _irq(self, pc):
        n = self._pending()
        uc = self.uc
        if not n or self.frames or uc.reg_read(UC_ARM_REG_PRIMASK): return pc
        if n == 15: self.syst['pend'] = False
        sp = uc.reg_read(UC_ARM_REG_SP) - 32
        regs = [uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R12, UC_ARM_REG_LR)]
        uc.mem_write(sp, struct.pack('<8I', *regs, pc, uc.reg_read(UC_ARM_REG_XPSR)))
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, 0xFFFFFFF9)
        self.frames += 1
        return struct.unpack('<I', uc.mem_read(FLASH + 4 * n, 4))[0]

    def _pop(self):
        uc = self.uc
        sp = uc.reg_read(UC_ARM_REG_SP)
        v = struct.unpack('<8I', uc.mem_read(sp, 32))
        for r, x in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R12, UC_ARM_REG_LR), v): uc.reg_write(r, x)
        uc.reg_write(UC_ARM_REG_XPSR, v[7])
        uc.reg_write(UC_ARM_REG_SP, sp + 32)
        self.frames -= 1
        return v[6]

    # ---- sleeping ----------------------------------------------------------
    def _wfi(self, uc, a, s, _):
        if self.scr & 4: return self._deep()
        while not self._pending() and self.why is None:
            t = [x for x in (self.syst['next'], self.board.next_event(self)) if x is not None]
            self._advance(max(min(t) - self.us, 0.05) if t else 1000)
        if self.why is None: self._stop('sleep')

    def _wfe(self, uc, a, s, _):
        if self.event:                      # set by SEV or an earlier event
            self.event = False
            return self._stop('sleep')
        if self.scr & 4: return self._deep()
        self._stop('sleep')

    def _deep(self):
        standby = self.pwr_cr & 2
        if self.syst['pend']:
            raise_ = 'deep sleep entered with a pending SysTick: the chip would not sleep'
            self.fault = raise_
            return self._stop('fault')
        t0 = self.us
        if standby:
            for g in self.gpio.values(): g.update(crl=0x44444444, crh=0x44444444, odr=0)
        self.board.sleeping(self, 'standby' if standby else 'stop')
        limit = self.us + 4e9
        while True:
            self._advance(20000)
            if self.why: return             # watchdog bit during sleep
            if self.rtc['alrf']: break
            if self.board.button(self) and (self.ewup if standby else self.regs.get(0x40010404, 0) & 1): break
            if self.us > limit:
                self.fault = 'sleeps forever: no alarm'
                return self._stop('fault')
        d = self.us - t0
        self.slept = getattr(self, 'slept', 0) + d
        if standby:
            self.stats['standby'] += d
            self.sbf = self.wuf = 1
            self.why = 'standby'
            self.iwdg = None
            self._stop('reset')
        else:
            if not (self.regs.get(0x40010404, 0) >> 17 & 1):
                self.fault = 'Stop mode without the RTC alarm event'
                return self._stop('fault')
            self.stats['stop'] += d
            self.rtc['rsf'] = 0
            self._stop('sleep')

    # ---- registers ----------------------------------------------------------
    def _rd(self, base):
        def f(uc, off, size, _):
            a = base + off
            v = self.read(a & ~3)
            return (v >> (8 * (a & 3))) & ((1 << (8 * size)) - 1)
        return f

    def _wr(self, base):
        def f(uc, off, size, val, _):
            a = base + off
            if size != 4:
                old = self.read(a & ~3); sh = 8 * (a & 3); m = ((1 << 8 * size) - 1) << sh
                val = old & ~m | (val << sh) & m
            self.write(a & ~3, val & 0xFFFFFFFF)
        return f

    def _bb_rd(self, uc, off, size, _):
        a = 0x40000000 + off // 32
        return self.read(a & ~3) >> (off // 4 % 8 + 8 * (a & 3)) & 1

    def _bb_wr(self, uc, off, size, val, _):
        a = 0x40000000 + off // 32
        bit = 1 << (off // 4 % 8 + 8 * (a & 3))
        old = self.read(a & ~3)
        self.write(a & ~3, old | bit if val & 1 else old & ~bit)

    def _need(self, ok, what):
        if not ok and not self.fault:
            self.fault = f'{what}, pc={self.uc.reg_read(UC_ARM_REG_PC):#x}'
            self._stop('fault')
        return ok

    def out(self, port, pin):
        """level the chip drives, or None when it does not drive"""
        g = self.gpio[port]
        c = (g['crl'] if pin < 8 else g['crh']) >> (4 * (pin % 8)) & 15
        if port == 'B' and pin in (3, 4) and not self.regs.get(0x40010004, 0) >> 24 & 7: return None   # still JTAG
        if not c & 3 or c & 8: return None
        lvl = g['odr'] >> pin & 1
        return None if c & 4 and lvl else lvl

    def pull(self, port, pin):
        g = self.gpio[port]
        c = (g['crl'] if pin < 8 else g['crh']) >> (4 * (pin % 8)) & 15
        return (g['odr'] >> pin & 1) if c == 8 else None

    def analog(self, port, pin):
        g = self.gpio[port]
        return (g['crl'] if pin < 8 else g['crh']) >> (4 * (pin % 8)) & 15 == 0

    def read(self, a):
        if a in (0xE0001004,): return int((self.us - self.cyc0) * MHZ) & 0xFFFFFFFF
        if a >= 0xE0000000:
            if a == 0xE000E010: return self.syst['ctrl']
            if a == 0xE000E014: return self.syst['load']
            if a == 0xE000ED10: return self.scr
            if a in (0xE000E100, 0xE000E104): return self.nvic >> (32 if a & 4 else 0) & 0xFFFFFFFF
            return self.regs.get(a, 0)
        p, o = a & ~0x3FF, a & 0x3FF
        if p in GPIO:
            g = self.gpio[GPIO[p]]
            if o == 0: return g['crl']
            if o == 4: return g['crh']
            if o == 12: return g['odr']
            if o == 8:
                v = 0
                for i in range(16):
                    d = self.out(GPIO[p], i)
                    ext = self.board.level(self, GPIO[p], i)
                    lvl = ext if ext is not None and d != 0 else d if d is not None else self.pull(GPIO[p], i)
                    v |= (lvl or 0) << i
                return v
        if p == 0x40021000 and o < 0x30:
            if o == 0:
                c = self.clk['cr']
                return c | (0x20000 if c & 0x10000 and self.hse_ok else 0)
            if o == 4: return self.clk['cfgr'] & ~0xC | (self.clk['cfgr'] & 3) << 2
            if o == 0x18: return self.clk['apb2']
            if o == 0x1C: return self.clk['apb1']
            if o == 0x20: return self.bdcr | (2 if self.bdcr & 1 and self.lse_ok and self.us - self.lse_t > 500e3 else 0)
            if o == 0x24: return self.csr_flags | self.lsion | self.lsion << 1
        if p == 0x40002800:
            r = self.rtc
            if o == 0: return 0
            if o == 4: return 0x20 | r['cnf'] << 4 | r['rsf'] << 3 | r['alrf'] << 1
            if o in (0x10, 0x14):
                hz = self._rtc_hz()
                d = max(r['prl'] - int((self.us - r['t']) * hz / 1e6), 0) if hz else r['prl']
                return d >> 16 if o == 0x10 else d & 0xFFFF
            if o == 0x18: self._need(r['rsf'], 'RTC counter read before synchronisation'); return r['cnt'] >> 16
            if o == 0x1C: return r['cnt'] & 0xFFFF
        if p == 0x40007000: return (self.pwr_cr if o == 0 else self.wuf | self.sbf << 1 | self.ewup << 8)
        if p == 0x40006C00 and 4 <= o <= 0x28: return self.bkp[o // 4]
        if p in (0x40013800, 0x40004400):
            u = self.uart[1 if p == 0x40013800 else 2]
            if o == 0: return (0xC0 if self.us >= u['busy'] else 0) | (0x20 if u['rx'] is not None else 0)
            if o == 4:
                c, u['rx'] = u['rx'] or 0, None
                return c
            if o == 8: return u['brr']
            if o == 12: return u['cr1']
        if p == 0x40012400:
            if o == 0: return self.adc['eoc'] << 1
            if o == 8: return self.adc['cr2']
            if o == 0x34: return self.adc['sqr3']
            if o == 0x4C: self.adc['eoc'] = 0; return self.board.adc(self, self.adc['sqr3'] & 31)
        if p == 0x40022000:
            if o == 0: return 0x30
            if o == 0x0C: return 0x20 if self.fl.get('eop') else 0
            if o == 0x10: return self.fl['cr']
        return self.regs.get(a, 0)

    def write(self, a, v):
        if a >= 0xE0000000:
            if a == 0xE000E010:
                self.syst['ctrl'] = v
                self.syst['next'] = self.us + (self.syst['load'] + 1) / MHZ if v & 1 else None
            elif a == 0xE000E014: self.syst['load'] = v
            elif a == 0xE000ED10: self.scr = v
            elif a == 0xE000ED04 and v & 1 << 25: self.syst['pend'] = False
            elif a == 0xE000ED0C and v & 4: self._reset('soft', SFTRST)
            elif a in (0xE000E100, 0xE000E104): self.nvic |= v << (32 if a & 4 else 0)
            elif a in (0xE000E180, 0xE000E184): self.nvic &= ~(v << (32 if a & 4 else 0))
            elif a == 0xE0001004: self.cyc0 = self.us
            else: self.regs[a] = v
            return
        p, o = a & ~0x3FF, a & 0x3FF
        if p in GPIO:
            n = GPIO[p]
            if not self._need(self.clk['apb2'] >> (2 + 'ABCD'.index(n)) & 1, f'GPIO{n} written without its clock'): return
            g = self.gpio[n]
            if o == 0: g['crl'] = v
            elif o == 4: g['crh'] = v
            elif o == 12: g['odr'] = v & 0xFFFF
            elif o == 16: g['odr'] = (g['odr'] & ~(v >> 16) | v & 0xFFFF) & 0xFFFF
            elif o == 20: g['odr'] &= ~v & 0xFFFF
            return self.board.pins(self)
        if p == 0x40021000 and o < 0x30:
            if o == 0: self.clk['cr'] = v
            elif o == 4: self.clk['cfgr'] = v
            elif o == 0x18: self.clk['apb2'] = v
            elif o == 0x1C: self.clk['apb1'] = v
            elif o == 0x20:
                if not self._need(self.pwr_cr >> 8 & 1, 'backup domain written while locked'): return
                if v & 0x10000:
                    self.bdcr = 0; self.bkp = [0] * 11
                    self.rtc.update(cnt=0, prl=0x7FFF, alr=0xFFFFFFFF, alrf=0, cnf=0, rsf=0)
                else:
                    if self.bdcr & 0x300 and v & 0x300 != self.bdcr & 0x300: v = v & ~0x300 | self.bdcr & 0x300   # locked
                    if v & 1 and not self.bdcr & 1: self.lse_t = self.us
                    if v & 0x8000 and not self.bdcr & 0x8000: self.rtc['t'] = self.us
                    self.bdcr = v & ~2
            elif o == 0x24:
                self.lsion = v & 1
                if v & 1 << 24: self.csr_flags = 0
            return
        if p == 0x40002800:
            if not self._need(self.pwr_cr >> 8 & 1, 'RTC written while locked'): return
            r = self.rtc
            if o == 4:
                r['cnf'] = v >> 4 & 1
                if not v & 8: r['rsf'] = 1      # cleared, and set again by the next RTC clock edge
                if not v & 2: r['alrf'] = 0
                if not self._rtc_hz(): r['rsf'] = 0
                return
            if o == 0: return
            self._need(r['cnf'], 'RTC register written outside configuration mode')
            f = {8: ('prl', 16), 12: ('prl', 0), 0x18: ('cnt', 16), 0x1C: ('cnt', 0), 0x20: ('alr', 16), 0x24: ('alr', 0)}[o]
            r[f[0]] = r[f[0]] & ~(0xFFFF << f[1]) & 0xFFFFFFFF | (v & 0xFFFF) << f[1]
            if f[0] in ('prl', 'cnt'): r['t'] = self.us
            return
        if p == 0x40007000:
            if not self._need(self.clk['apb1'] >> 28 & 1, 'PWR written without its clock'): return
            if o == 0:
                if v & 4: self.wuf = 0
                if v & 8: self.sbf = 0
                self.pwr_cr = v & ~0xC
            else: self.ewup = v >> 8 & 1
            return
        if p == 0x40006C00 and 4 <= o <= 0x28:
            if self._need(self.pwr_cr >> 8 & 1 and self.clk['apb1'] >> 27 & 1, 'backup register written while locked'):
                self.bkp[o // 4] = v & 0xFFFF
            return
        if p == 0x40003000:
            if o == 0:
                if v == 0xCCCC: self.iwdg = dict(t=self.us, pr=0, rl=0xFFF, period=self._iwdg_us)
                if v == 0xAAAA and self.iwdg: self.iwdg['t'] = self.us
            elif self.iwdg: self.iwdg['pr' if o == 4 else 'rl'] = v
            return
        if p in (0x40013800, 0x40004400):
            n = 1 if p == 0x40013800 else 2
            u = self.uart[n]
            if o == 4:
                self._need(self.us >= u['busy'], 'UART byte overwritten')
                u['busy'] = self.us + 10 * u['brr'] / MHZ
                if n == 1: self.board.log(chr(v & 255))
                else: self.board.uart_tx(self, v & 255, MHZ * 1e6 / u['brr'])
            elif o == 8: u['brr'] = v
            elif o == 12: u['cr1'] = v
            return
        if p == 0x40012400:
            if o == 8:
                self.adc['cr2'] = v & ~0xC & ~(1 << 22)
                if v & 1 << 22 and v & 1: self.adc['eoc'] = 1
            elif o == 0x34: self.adc['sqr3'] = v
            elif o != 0: self.regs[a] = v
            return
        if p == 0x40022000:
            f = self.fl
            if o == 4:
                f['keys'] = 1 if v == 0x45670123 else 2 if v == 0xCDEF89AB and f['keys'] == 1 else 0
                if f['keys'] == 2: f['cr'] &= ~0x80
            elif o == 0x14: f['ar'] = v
            elif o == 0x0C: f['eop'] = 0
            elif o == 0x10:
                if f['cr'] & 0x80: return
                f['cr'] = v & ~0x40
                if v & 0x42 == 0x42:
                    page = f['ar'] & ~0x3FF
                    self._need(page >= FLASH + 0xF800, 'erases a program page')
                    self.uc.mem_write(page, b'\xff' * 1024)
                    self.flash_erases += 1
                    f['eop'] = 1
                    self._advance(20000)
            return
        self.regs[a] = v

    def _iwdg_us(self):
        w = self.iwdg
        return (4 << w['pr']) * (w['rl'] + 1) / self.lsi_hz * 1e6

    def _flash_write(self, uc, access, addr, size, value, _):
        old = int.from_bytes(uc.mem_read(addr, size), 'little')
        self._need(self.fl['cr'] & 1 and size == 2 and old == 0xFFFF, f'bad flash write at {addr:#x} (cr={self.fl["cr"]:#x}, was {old:#x})')
        self.fl['eop'] = 1
