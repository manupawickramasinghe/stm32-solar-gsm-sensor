"""The board around the chip: switches, DHT11, DS18B20, dividers and a SIM800."""
import datetime as dt


class Board:
    def __init__(self):
        self.dips = {('B', 12): 1, ('B', 13): 1, ('B', 14): 1, ('B', 15): 0, ('A', 8): 0}    # 1 = closed
        self.vstore, self.soil, self.gas, self.ext5v = 4.8, 0x800, 1000, 0
        self.press_at = None
        self.text = ''
        self.sens_t = self.gsm_t = self.key_t = None    # since when each switch is on
        self.on_time = dict(sens=0.0, gsm=0.0, heat=0.0)
        self.heat_t = None
        self.dht_low = self.dht_wave = None
        self.ow_fall, self.ow_state, self.ow_low_until, self.ow_presence = None, 'idle', 0, None
        self.ow_bits, self.ow_out, self.convert_t = [], [], None
        self.sp = [0xBD, 0x01, 0x4B, 0x46, 0x7F, 0xFF, 0x0C, 0x10]      # 27.8 C
        crc = 0
        for b in self.sp:
            crc ^= b
            for _ in range(8): crc = crc >> 1 ^ 0x8C if crc & 1 else crc >> 1
        self.sp.append(crc)
        self.modem = Modem(self)
        self.clock0 = dt.datetime(2026, 12, 25, 13, 24, 5)
        self.problems = []
        self.sleeps = []

    def now(self, c): return self.clock0 + dt.timedelta(microseconds=c.us)
    def log(self, ch): self.text += ch

    # ---- switches: off unless the pin drives high (gate pull-downs) --------
    def pins(self, c):
        for name, pin in (('sens', 3), ('gsm', 5), ('heat', 7)):
            on = c.out('B', pin) == 1
            t = getattr(self, name + '_t')
            if on and t is None:
                setattr(self, name + '_t', c.us)
                if name == 'gsm': self.modem.power(c.us)
            elif not on and t is not None:
                self.on_time[name] += (c.us - t) / 1e6
                setattr(self, name + '_t', None)
                if name == 'gsm': self.modem.off(c.us)
        key = c.out('B', 6) == 1
        if key and self.key_t is None: self.key_t = c.us
        if not key and self.key_t is not None:
            if self.gsm_t is not None and c.us - self.key_t >= 1e6: self.modem.start(c.us)
            self.key_t = None
        # signal pins into an unpowered chip
        if self.sens_t is None and (c.out('B', 0) == 1 or c.out('B', 1) == 1): self.problems.append('drives an unpowered sensor')
        self._dht_pin(c)
        self._ow_pin(c)

    def sleeping(self, c, mode):
        self.pins(c)
        self.sleeps.append(mode)
        if self.sens_t is not None or self.gsm_t is not None: self.problems.append('sleeps with a load on')
        if (self.heat_t is not None) != (mode == 'stop'): self.problems.append(f'{mode} with heater {self.heat_t is not None}')

    def button(self, c): return self.press_at is not None and self.press_at <= c.us < self.press_at + 300e3
    def tick(self, c): pass

    def next_event(self, c): return self.modem.next()
    def uart_rx(self, c): return self.modem.pop(c.us)
    def uart_tx(self, c, b, baud):
        if abs(baud - 9600) > 200: self.problems.append(f'baud {baud}')
        self.modem.rx(c, b)

    def adc(self, c, ch):
        pin = {1: 1, 4: 4, 5: 5}.get(ch)
        if pin is None or not c.analog('A', pin): self.problems.append(f'ADC channel {ch} not analog')
        if ch == 5: return int(self.vstore / 2 / 3.3 * 4095)
        if ch == 1: return self.soil if self.sens_t is not None else 0
        return self.gas if self.heat_t is not None else 0

    def level(self, c, port, pin):
        if (port, pin) in self.dips: return 0 if self.dips[port, pin] else None
        if (port, pin) == ('A', 0): return int(self.button(c))
        if (port, pin) == ('B', 8): return self.ext5v
        if self.sens_t is None: return 0 if (port, pin) in (('B', 0), ('B', 1)) else None
        if (port, pin) == ('B', 1): return self._dht_level(c.us)
        if (port, pin) == ('B', 0):
            low = c.us < self.ow_low_until or (self.ow_presence and self.ow_presence[0] <= c.us < self.ow_presence[1])
            return 0 if low else 1
        return None

    # ---- DHT11 ---------------------------------------------------------------
    def _dht_pin(self, c):
        d = c.out('B', 1)
        if d == 0 and self.dht_low is None: self.dht_low = c.us
        elif d != 0 and self.dht_low is not None:
            if self.sens_t is not None and c.us - self.dht_low >= 18000 and c.us - self.sens_t > 1e6:
                t, w = c.us + 30, []
                bits = ''.join(f'{b:08b}' for b in (65, 0, 28, 5, 98))
                for lo, hi in [(80, 80)] + [(50, 70 if b == '1' else 27) for b in bits] + [(50, 1)]:
                    w.append((t, t + lo)); t += lo + hi
                self.dht_wave = w
            self.dht_low = None

    def _dht_level(self, t):
        return 0 if any(a <= t < b for a, b in self.dht_wave or ()) else 1

    # ---- DS18B20 -------------------------------------------------------------
    def _ow_pin(self, c):
        d = c.out('B', 0)
        if d == 0 and self.ow_fall is None:
            self.ow_fall = c.us
            if self.ow_state == 'send' and self.ow_out and self.sens_t is not None:
                if self.ow_out.pop(0) == 0: self.ow_low_until = c.us + 15      # guaranteed no longer
        elif d != 0 and self.ow_fall is not None:
            low, self.ow_fall = c.us - self.ow_fall, None
            if self.sens_t is None: return
            if low > 400:
                self.ow_presence, self.ow_state, self.ow_bits = (c.us + 30, c.us + 150), 'recv', []
            elif self.ow_state == 'recv':
                if 15 < low < 60: self.problems.append(f'1-Wire slot {low:.0f} us')
                self.ow_bits.append(0 if low > 15 else 1)
                if len(self.ow_bits) == 16:
                    b = [sum(self.ow_bits[i * 8 + k] << k for k in range(8)) for i in (0, 1)]
                    if b == [0xCC, 0x44]: self.convert_t = c.us
                    if b == [0xCC, 0xBE]:
                        good = self.convert_t is not None and c.us - self.convert_t >= 750e3
                        self.ow_out = [v >> k & 1 for v in (self.sp if good else [0x50, 5] + self.sp[2:]) for k in range(8)]
                        self.ow_state = 'send'


class Modem:
    def __init__(self, board):
        self.board, self.on, self.up_at = board, False, None
        self.reg_s, self.registers, self.mute = 9, True, False
        self.inbox, self.sent, self.sessions = {}, [], 0
        self.q, self.line, self.mode, self.to = [], '', 'cmd', ''
        self.clean_off = 0

    def power(self, t): self.on, self.up_at, self.q, self.line, self.mode, self.sessions = True, None, [], '', 'cmd', self.sessions + 1
    def off(self, t): self.on, self.q = False, []
    def start(self, t): self.up_at = t + 2e6
    def next(self): return self.q[0][0] if self.q else None
    def pop(self, t): return self.q.pop(0)[1] if self.q and self.q[0][0] <= t else None

    def say(self, t, s, ms=20):
        t = max(t + ms * 1000, self.q[-1][0] if self.q else 0)
        for ch in s.encode('latin1'):
            t += 1042
            self.q.append((t, ch))

    def ok(self, t, body='', ms=20): self.say(t, (f'\r\n{body}\r\n' if body else '') + '\r\nOK\r\n', ms)

    def rx(self, c, b):
        t = c.us
        if not self.on:
            self.board.problems.append('talks to an unpowered modem')
            return
        if self.up_at is None or t < self.up_at or self.mute: return
        if self.mode == 'sms':
            if b == 0x1A:
                self.sent.append((self.to, self.line)); self.line, self.mode = '', 'cmd'
                self.ok(t, '+CMGS: 1', 2500)
            else: self.line += chr(b)
            return
        if b != 13:
            self.line += chr(b)
            return
        s, self.line = self.line, ''
        reg = self.registers and t - self.up_at > self.reg_s * 1e6
        now = self.board.now(c).strftime('%y/%m/%d,%H:%M:%S+22') if reg else '04/01/01,00:00:09+00'
        if s == 'AT+CPIN?': self.ok(t, '+CPIN: READY')
        elif s == 'AT+CREG?': self.ok(t, f'+CREG: 0,{1 if reg else 2}')
        elif s == 'AT+CCLK?': self.ok(t, f'+CCLK: "{now}"')
        elif s == 'AT+CLTS?': self.ok(t, '+CLTS: 1')
        elif s.startswith('AT+CPMS'): n = len(self.inbox); self.ok(t, f'+CPMS: {n},15,{n},15,{n},15')
        elif s.startswith('AT+CMGR='):
            m = self.inbox.get(int(s[8:]))
            self.ok(t, f'+CMGR: "REC UNREAD","{m[0]}","","{now}"\r\n{m[1]}' if m else '')
        elif s.startswith('AT+CMGD='): self.inbox.pop(int(s[8:]), None); self.ok(t)
        elif s.startswith('AT+CMGS='): self.to, self.mode = s.split('"')[1], 'sms'; self.say(t, '\r\n> ')
        elif s == 'AT+CPOWD=1': self.say(t, '\r\nNORMAL POWER DOWN\r\n', 800); self.clean_off += 1
        else: self.ok(t)
