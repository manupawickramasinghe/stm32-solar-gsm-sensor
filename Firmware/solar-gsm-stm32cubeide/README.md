# Solar GSM sensor firmware (STM32CubeIDE)

Firmware for the STM32F103C8T6 on the solar GSM board. It wakes every 5 minutes, reads the
sensors, goes back to sleep, and sends an averaged SMS report about once an hour. Every load
(sensors, modem, MQ2 heater) is switched off through its MOSFET whenever it isn't in use.

It replaces the Arduino sketch, which is kept in `Firmware/OLD/sms-stm32` for the old board.
**This firmware is for the new board. The old board's pins are different.**

> **State:** compiles, passes its logic tests, and runs in an emulated STM32F103. It has **not run on
> real hardware yet**. The current figures below are datasheet values and estimates, not measurements.

## Build and flash

1. Copy `App/Inc/phone_numbers.example.h` to `App/Inc/phone_numbers.h` and fill in your numbers. Git ignores that file.
2. In STM32CubeIDE: **File > Import > Existing Projects into Workspace**, pick this folder.
3. Choose the **Release** configuration (**Debug** adds a log on PA9, 115200 baud, and uses more energy).
4. Build, then **Run** with an ST-Link on the SWD header.

Without the IDE: `make` (needs `arm-none-eabi-gcc`), then flash `build/Release/solar-gsm-stm32cubeide.bin`
at `0x08000000` with STM32CubeProgrammer, or over the serial bootloader:
`stm32flash -b 115200 -w build/Release/solar-gsm-stm32cubeide.bin -v /dev/ttyUSB0`.

The chip is unreachable for the debugger while it sleeps. If the ST-Link can't connect, use
**Connect under reset**.

### A board without phone numbers

A build without `phone_numbers.h` sends nothing. To pair a phone, text `NUMSETA +94...` to the board's SIM and
press the check-in button. This works only while no number is stored at all.

## SMS commands

| Command | What it does |
|---|---|
| `STATUS` | numbers, enabled sensors, supercapacitor voltage |
| `SENSOR` | the current readings |
| `TEST` | a short answer |
| `NUMSETA`, `NUMSETB`, `NUMSETC` + number | change a recipient, e.g. `NUMSETB +94700000002` |
| `SETID` + name | customer ID, 1 to 9 letters, digits, `-` or `.` |
| `MQTT` | publish a test message (DIP switch 5 on) |

- **Only the stored numbers are obeyed.** Texts from anyone else are deleted without an answer.
- **Answers come at the next check-in**, normally within the hour, because the modem is off in between. Press the
  check-in button to have the board look right away.
- If you replace the last number you can text from, the board stops listening to you. Erasing the whole chip and
  flashing again restores the numbers in `phone_numbers.h`.

Report: `2026-12-25 14:24:19 - ID:FARM7 60min Avg - DHT H:65.0% T:28.5C; DS18B20 T:27.8C; Soil:49.9%;`
A sensor that didn't answer shows `ERR` and no longer pulls the average down.

## How it saves energy

| | |
|---|---|
| Between readings | Standby mode with the RTC running: about 3.4 uA for the chip (datasheet), all switches off |
| Reading round | awake about 1.2 s, all sensors powered together for about 1.1 s |
| Hourly session | modem on for as long as the network needs, then shut down with `AT+CPOWD` and unpowered |

The supercapacitor voltage decides what is affordable (`App/Inc/app_config.h`):

| Voltage | Behaviour |
|---|---|
| 4.2 V and up | report every hour |
| 3.8 to 4.2 V | report every 3 hours |
| below 3.8 V | modem stays off; readings go on and are included in the next report |
| below 3.5 V | one reading every 30 minutes |
| 3.3 V during a session | the session is cut |

When the network fails, the modem is cut after at most 60 s of searching (sooner without a SIM or when refused), and the next
tries come after 1, 2, 4 and then every 6 hours. A watchdog reset or supply dip during a session counts as a failure too, so a
weak supply can't reset in circles. The averages survive all of this in the backup registers.

Simulated 14-hour night from a full 25 F, with estimated loads: 10 reports in good signal, 3 in weak signal.

**MQ2:** its heater needs far more than the panel gives. It runs only while outside 5 V is present, and then stays on
between readings (Stop mode instead of Standby). Otherwise the report says `Gas:OFF`.

## Pins

Labels in the `.ioc`, meaning (polarity, settling, divider) in `App/Inc/board.h`.

| Pin | Use | Pin | Use |
|---|---|---|---|
| PA0 | check-in button, active high | PB3 | sensor supply on |
| PA1 | soil analog | PB5 | modem supply on |
| PA2, PA3 | modem UART TX, RX | PB6 | modem PWRKEY |
| PA4 | MQ2 analog | PB7 | MQ2 heater supply on |
| PA5 | supercapacitor voltage / 2 | PB8 | outside 5 V present |
| PA9, PA10 | debug UART, bootloader | PB12, 13, 14, 15, PA8 | DIP 1 DHT11, 2 DS18B20, 3 soil, 4 MQ2, 5 MQTT |
| PB0, PB1 | DS18B20, DHT11 | PC14, PC15 | 32.768 kHz crystal |

If the 32.768 kHz crystal or the 8 MHz crystal doesn't start, the internal oscillators take over; the time is then a little less exact.

## Source layout

- `Core/`: start-up code in CubeMX style. `Drivers/`: ST's HAL and CMSIS, unchanged (STM32CubeF1 1.8.7).
- `App/`: `app.c` what one wake-up does, `sensors.c`, `gsm.c`, `report.c` texts and commands, `mqtt.c`, `settings.c` flash,
  `state.c` averages, `power.c` sleep and RTC, `port_stm32.c` pins.
- The `.ioc` was written by hand and has not been opened in CubeMX. The RTC is set up in `power.c` on purpose and is
  not enabled there. If you generate code from it, check that the linker script still says `LENGTH = 62K`: the last 2 KB
  of flash hold the settings.

## Tests

- `make test`: the application code on a PC against a pretend board, modem and supercapacitor.
- `make DEBUG=1 PHONES=1 && python3 Tests/emulator/run.py build/Debug-test/solar-gsm-stm32cubeide.elf`: the compiled
  firmware on an emulated STM32F103 (`pip install unicorn pyelftools`). It covers Standby, Stop, RTC, flash, watchdog, sensor timing.

Still to check on a real board: sleep current, modem start-up time, soil calibration (`SOIL_RAW_DRY`, `SOIL_RAW_WET`),
the voltage limits, and whether your network sends the time.

## MQTT

With DIP switch 5 on, each report is also published to `test.mosquitto.org`, topic `zektopic/sensors/stm32/<ID>`, as before.
That server is public: anyone can read what is sent there. Broker and APN are in `app_config.h`.
