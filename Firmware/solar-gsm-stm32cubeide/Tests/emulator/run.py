#!/usr/bin/env python3
"""Runs the compiled firmware (.elf) through its life on an emulated STM32F103.

    pip install unicorn pyelftools
    make DEBUG=1 PHONES=1 && python3 Tests/emulator/run.py build/Debug-test/solar-gsm-stm32cubeide.elf
"""
import sys
from board import Board
from chip import Chip

ELF, ONLY = sys.argv[1], sys.argv[2:]
results = []


def check(ok, what):
    results.append(ok)
    print(f'    {"ok  " if ok else "FAIL"} {what}')


def sleeps(c, n, limit=400):
    """runs until the board has slept n more times"""
    want = len(c.board.sleeps) + n
    for _ in range(limit * n):
        c.boot()
        if len(c.board.sleeps) >= want: return
    raise RuntimeError('never sleeps')


def common(c):
    check(not c.board.problems, 'no load left on, no unpowered chip driven ' + '; '.join(sorted(set(c.board.problems))))


def normal():
    """an hour of readings, then the report and an SMS command"""
    b = Board(); c = Chip(ELF, b)
    b.modem.inbox = {1: ('+94700000001', 'SETID FARM7'), 3: ('+94799999999', 'NUMSETA +94799999999')}
    sleeps(c, 1); t0 = c.us
    check(b.sleeps == ['standby'], 'cold start ends in Standby')
    sleeps(c, 11)
    check(b.modem.sessions == 0, 'no radio in the first 55 minutes')
    period = (c.us - t0) / 11e6
    check(abs(period - 300) < 1.5, f'one round every {period:.1f} s')
    per = b.on_time['sens'] / 12
    check(1.0 < per < 1.4, f'sensor supply on for {per:.2f} s a round')
    awake = c.stats['awake'] / 1e6
    print(f'         awake {awake:.1f} s of {c.us / 1e6:.0f} s')
    sleeps(c, 1)
    for m in b.modem.sent: print('        ', m)
    check(len(b.modem.sent) == 3 and '60min Avg - DHT H:65.0% T:28.5C; DS18B20 T:27.8C; Soil:49.9%;' in b.modem.sent[0][1], 'report sent to both numbers')
    check(b.modem.sent[-1][1].endswith('ID:FARM7 Customer ID updated to FARM7'), 'owner command answered, stranger ignored')
    check(b.modem.sent[0][1].startswith('2026-12-25 14:2'), 'network time in the report')
    check(b.modem.clean_off == 1 and not b.modem.inbox, 'modem shut down properly, inbox empty')
    check(c.flash_erases == 1, 'one flash erase, for the new ID')
    print(f'         radio supply on for {b.on_time["gsm"]:.1f} s')
    b.modem.inbox = {2: ('+94700000001', 'STATUS')}
    b.press_at = c.us + 60e6
    n = len(b.modem.sent)
    for _ in range(4):
        c.boot()
        if len(b.modem.sent) > n: break
    while b.gsm_t is not None: c.boot()
    check('ID:FARM7 A:+94700000001 B:+94700000002' in b.modem.sent[-1][1], 'button starts a check-in; the new ID survived Standby')
    print('        ', b.modem.sent[-1])
    common(c)


def no_crystals():
    """neither crystal starts: internal oscillators take over"""
    b = Board(); c = Chip(ELF, b, lse=False, hse=False, lsi_hz=47000)
    sleeps(c, 1); t0 = c.us
    sleeps(c, 3)
    p = (c.us - t0) / 3e6
    check(abs(p - 300) < 8, f'one round every {p:.1f} s with a 47 kHz internal oscillator')
    common(c)


def heater():
    """outside 5 V and the MQ2 switched on: Stop mode, heater never off"""
    b = Board(); b.ext5v = 1; b.dips['B', 15] = 1
    c = Chip(ELF, b)
    sleeps(c, 3); c.boot(); c.boot()
    check(b.sleeps[:3] == ['stop'] * 3, 'sleeps in Stop mode')
    check('gas 244' in b.text, 'gas level read once the heater is warm')
    b.ext5v = 0
    sleeps(c, 1)
    check(b.sleeps[-1] == 'standby', 'back to Standby without outside power')
    common(c)


def no_network():
    """no registration: power cut after the limit, next try an hour later"""
    b = Board(); b.modem.registers = False
    c = Chip(ELF, b)
    sleeps(c, 13)
    check(b.modem.sessions == 1 and 60 < b.on_time['gsm'] < 75, f'radio supply cut after {b.on_time["gsm"]:.0f} s')
    sleeps(c, 11)
    check(b.modem.sessions == 1, 'no new try for an hour')
    common(c)


def hang():
    """the program stops responding while the radio is on"""
    b = Board(); c = Chip(ELF, b)
    sleeps(c, 12)
    real = b.pins
    def stuck(chip):                        # freeze once the radio is on
        real(chip)
        if b.gsm_t is not None and not chip.nohang: chip.uc.mem_write(chip.sym['port_idle'] & ~1, b'\xfe\xe7'); chip.nohang, chip.warp = True, 200
    c.nohang = False; b.pins = stuck
    t0, why = c.us, []
    while not why or why[-1] != 'iwdg': why.append(c.boot())
    c.flash[:] = clean(c); c.warp = 1
    check(c.us - t0 < 340e6, 'watchdog resets the chip')
    sleeps(c, 1)
    check(b.modem.sessions == 1 and b.gsm_t is None, 'radio stays off afterwards')
    sleeps(c, 10)
    check(b.modem.sessions == 1, 'and waits an hour')
    b.problems = []


def clean(c):
    f = bytearray(c.flash)
    f[:len(IMAGE)] = IMAGE
    return f


IMAGE = bytes(Chip(ELF, Board()).flash[:0xF800])
for t in (normal, no_crystals, heater, no_network, hang):
    if ONLY and t.__name__ not in ONLY: continue
    print(f'{t.__name__}: {t.__doc__}')
    t()
print(f'{len(results)} checks, {results.count(False)} failed')
sys.exit(results.count(False) != 0)
