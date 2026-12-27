# Solar GSM sensor board V2.0

One 53 x 55 mm board that replaces the 131 x 73 mm `single-layer-modules` board. 4 layers, parts on both sides, 2.5 mm rounded corners.

> **Not built or tested yet.** Everything here has passed KiCad's rule checks only. Order a small batch first and follow [First power-up](#first-power-up).

| Front | Back |
|---|---|
| ![Front](renders/board-front.png) | ![Back](renders/board-back.png) |

## Module or bare parts: pick one per spot

Both spots take either the ready-made module on top or the bare parts underneath. The signals and pins are the same. Never fit both in one spot.

| Spot | Module on top | Bare parts on the board |
|---|---|---|
| Microcontroller | Blue Pill on pin rows J1 and J2, USB end at the bottom edge | STM32F103C8T6, two crystals, LED, reset button, programming header J10. No USB, no 5 V regulator |
| GSM | SIM800L EVB (the 7-pin 5 V board) on J3. **Close JP1** | SIM800C, nano SIM holder, U.FL antenna socket. **Leave JP1 open** |

- The bare modem is a **SIM800C**, not the SIM800L. It has the same command set, and its edge pads can be soldered by hand; the SIM800L's pads are hidden under the part.
- JP1 sets the modem supply: open is 4.0 V, closed is 4.9 V. **4.9 V destroys a bare SIM800C.** Its limit is 4.4 V.
- Remove the power LED from a Blue Pill before fitting it. It stays on all the time and uses more energy than the sleeping board.
- Solder the modules straight onto their pin rows. The case has no room for tall sockets under a Blue Pill with its boot jumpers, or for the Blue Pill's sideways 4-pin SWD header, so leave that header off.
- Put the SIM card into the EVB first; its slot is on the underside. Trim all pin ends on the back to under 3 mm, because the supercapacitors sit 4 mm below the board.
- EVB pin order, seen from above with the pin row at the bottom: RST, GND, RXD, TXD, VDD, GND, 5V. Compare it with the print on your module before soldering.
- The `Fit for` column in `production/bom.csv` says which parts belong to which choice. Parts with an empty column are always fitted.
- If the EVB does not answer, its TX and RX labels are the other way round: move R27 and R28 (0 ohm) to R29 and R30.

![Modules on top](renders/modules-on-top.png)

## Power

```
panel -> reverse protection -> BQ25570 harvester -> 2 x 50 F supercapacitors in series (4.97 V full)
                                                      |-> BQ25570 buck, 3.3 V -> microcontroller, sensors (switched)
                                                      '-> MOSFET -> TPS631000 buck-boost -> GSM, 4.0 V or 4.9 V
```

**The solar panel must have an open-circuit voltage of 4.6 V or less.** The BQ25570 stops charging when the panel is close to or above the capacitor voltage, and its input limit is 5.1 V. Common 5 V and 6 V panels do not fit. Look for a 1 W panel sold as 3 V to 3.5 V and check its open-circuit voltage on the label.

The harvester takes in at most about 0.3 W, so a panel above 1 W only helps on cloudy days.

| Level on the supercapacitors | What happens |
|---|---|
| 4.97 V | full, charging stops |
| 3.5 V rising | the 3.3 V rail turns on |
| 3.1 V falling | the 3.3 V rail turns off |

Estimates from datasheets, not measurements: about 190 J usable. A night of sleep and 5-minute readings takes about 27 J, and one SMS session 14 to 57 J depending on the signal. So about 10 messages per night in good signal and 2 or 3 in poor signal. The first charge from empty takes about an hour of good sun.

### Everything switches off

Each load has its own P-channel MOSFET. All of them are off until the firmware turns them on, also during reset.

| Load | Switch | Pin, high = on |
|---|---|---|
| DHT11, DS18B20, soil sensor, their pull-ups | Q2 | PB3 |
| GSM supply and the EVB's logic supply | Q3, Q5 | PB5 |
| MQ2 heater, from outside 5 V | Q4 | PB7 |

The MQ2 heater needs up to 0.95 W all the time, far more than this panel and storage can give. It works only with 5 V on J9.

## Connectors

| Ref | What | Pins |
|---|---|---|
| J8 | Solar panel, JST XH | 1 = +, 2 = - |
| J9 | Outside 5 V for the MQ2, JST PH | 1 = 5 V, 2 = GND |
| J4 to J7 | DS18B20, DHT11, soil, MQ2 (marked A to D) | `+` supply, `S` signal, `-` GND |
| J10 | Programming | 1 3V3, 2 BOOT0, 3 SWDIO, 4 TX (PA9), 5 SWCLK, 6 RX (PA10), 7 NRST, 8 GND |
| J12 | GSM antenna, U.FL | bare SIM800C only |
| SW3 | Options | 1 DHT11, 2 DS18B20, 3 soil, 4 MQ2, 5 MQTT. On = enabled |

Power the soil sensor from its header only: it now runs on 3.3 V, because the microcontroller's analog pins are not 5 V tolerant.

## Pin map

| Pin | Use | Pin | Use |
|---|---|---|---|
| PA0 | wake button, high when pressed | PB0 | DS18B20 |
| PA1 | soil sensor | PB1 | DHT11 |
| PA2, PA3 | GSM UART TX, RX | PB3 | sensor power |
| PA4 | MQ2 output x 0.667 | PB5 | GSM power |
| PA5 | supercapacitor voltage / 2 | PB6 | SIM800C power key |
| PA6 | panel voltage / 2 | PB7 | MQ2 heater power |
| PA9, PA10 | debug UART, serial bootloader | PB8 | outside 5 V present |
| PA8 | option switch 5 | PB12 to PB15 | option switches 1 to 4 |
| PA13, PA14 | SWD | PC13 | status LED, active low |

## Files

| Path | Content |
|---|---|
| `solar-gsm-sensor.kicad_pro`, `.kicad_sch`, `.kicad_pcb` | KiCad 10 project |
| `lib/`, `3dmodels/` | symbols, footprints and 3D models used by the project |
| `production/solar-gsm-sensor-gerbers.zip` | gerbers and drill files, ready to upload |
| `production/bom.csv`, `positions-*.csv` | parts list and placement |
| `production/schematic.pdf`, `assembly-*.pdf` | for reading and hand assembly |
| `production/erc-report.txt`, `drc-report.txt` | KiCad rule check results |
| `3d/solar-gsm-sensor.step` | board as a 3D model |
| `enclosure/` | printed case: STL, STEP, the FreeCAD project and the script |

Order the board as 4 layers, 1.6 mm. Smallest track 0.2 mm, smallest gap 0.15 mm, smallest hole 0.3 mm.

## Case

| Open | Cut through, with modules on top |
|---|---|
| ![Open case](renders/case-open.png) | ![Section](renders/case-section.png) |

About 59 x 75 mm without the mounting ears and 46 mm high. The supercapacitors lie in a cradle under the board. The board goes in tilted, sensor-header edge last, and clicks under two hooks. No screws go through the board.

- Print both parts as they are in the STL files, without supports, 0.2 mm layers. PETG or ASA for outdoor use; PLA softens in the sun.
- Lid: hook the two tongues in first, then two M3 x 8 self-tapping screws.
- **Printed the first lid already?** Its rim has two square corners that catch on the base. Round them off with a file, about 2 mm radius, or print the new lid. The base has not changed.
- Cables: two PG7 glands, and one 6.5 mm hole for an SMA antenna socket with a U.FL lead. Two more gland holes lower down are closed by a thin skin; cut them out if you need them. A gland nut wider than about 17 mm over its corners hits a lid post, so hold the nut still and turn the gland itself.
- The case keeps off rain from above but is not sealed. Mount it with the glands facing down and in the shade: heat shortens the life of the supercapacitors.

### Lid corners, fixed

![Corner of the lid rim before and now](renders/case-lid-corner.png)

### FreeCAD

[`enclosure/freecad/solar-gsm-sensor-case.FCStd`](enclosure/freecad/solar-gsm-sensor-case.FCStd) holds the case with the board inside. Double-click **Case lid** to change the corner radius. The rest is a plain solid, which you can cut and add to. `enclosure/case.py` gives the same shape.

![The case in FreeCAD](renders/case-freecad.png)

Checked in FreeCAD 1.1.3: every part is one closed solid, no part of the case touches the board, the glands and the antenna socket fit their holes, and the lid now goes down without touching the base. FreeCAD and CadQuery use the same geometry engine, so this does not replace a test print. Nothing has been printed yet.

## First power-up

1. Fit everything except the supercapacitors, the modem and the Blue Pill or STM32. Check for shorts between `VCAP` (TP2) and GND.
2. Feed `VCAP` with 4.0 V from a bench supply limited to 100 mA. Check 3.3 V on J10 pin 1.
3. Pull PB5 (J1) up to 3.3 V and measure `VGSM` (TP4): 4.0 V with JP1 open, 4.9 V with JP1 closed. **Do this before fitting a modem.**
4. Close JP1 now if you use the EVB; the supercapacitors cover it later.
5. Fit the supercapacitors last. Both must be empty and from the same batch. Watch the polarity: `+` is marked on the back.

A full stack holds about 300 J and can deliver many amps. Never short it. F1 (4 A) protects the board, not the capacitor leads.

## Before you order

- The footprints come from KiCad's library and datasheets. Compare the nano SIM holder, the DIP switch and the supercapacitors with the parts you actually buy.
- The Blue Pill rows are 15.24 mm apart here. The old board had 15.66 mm.
- The EVB pin order comes from published wiring pictures and the 3D model in this repo, not from a module in hand.
- The antenna track is meant to be 50 ohm on a standard 4-layer stack-up but has not been measured.
