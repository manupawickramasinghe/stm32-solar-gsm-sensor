# stm32-solar-gsm-sensor
Firmware and hardware guide for an open-source, solar-powered agricultural sensor system based on the STM32 "Blue Pill" and a SIM800L GSM module.

This project is designed for remote environmental monitoring. It periodically reads data from multiple sensors based on DIP switch configuration, aggregates the data, and sends a summary report via SMS to a predefined list of phone numbers. It is optimized for low-power operation, making it suitable for solar or battery-powered deployments.

## Compact Board (V2.0)
[`Hardware/solar-gsm-board`](Hardware/solar-gsm-board) holds the current board: 53 x 55 mm, 4 layers, with a printed case, gerbers and 3D files. **It has not been built or tested yet.**

- Solder a Blue Pill on top, or fit the bare STM32F103C8T6 parts in the same spot. The same goes for the GSM side: a SIM800L EVB module on top, or a bare SIM800C underneath.
- A BQ25570 harvests from a small solar panel into two 50 F supercapacitors. No battery. The panel's open-circuit voltage must be 4.6 V or less, so 5 V and 6 V panels do not fit.
- MOSFETs cut the power to the sensors, the GSM side and the MQ2 heater whenever they are not in use.

Its [README](Hardware/solar-gsm-board/README.md) has the build choices, jumpers, connectors, pin map and first power-up steps. `Hardware/single-layer-modules` is the earlier 131 x 73 mm board; its pins are different.

## Features
- **Multi-Sensor Support with DIP Switch Selection**: 
  - DHT11 temperature and humidity sensor
  - DS18B20 waterproof temperature sensor
  - FC-28 soil moisture sensor
  - MQ2 gas sensor
  - 5-position DIP switch for enabling/disabling individual sensors and MQTT

- **GSM Connectivity**: Uses a SIM800L module to connect to the cellular network for sending and receiving SMS messages.

- **Periodic Data Reporting**: The device wakes up every 5 minutes to take sensor readings from enabled sensors only.

- **Dynamic SMS Content**: SMS reports include only data from sensors that are enabled via DIP switches. If no sensors are enabled, only timestamp is sent.

- **Averaged Data SMS**: After a set number of readings (e.g., 12 readings over 60 minutes), it calculates the average sensor values and sends a consolidated report via SMS.

- **Multi-Recipient SMS**: Sends the report to a configurable list of multiple phone numbers.

- **Network Timestamp**: Fetches the current date and time from the cellular network and includes it in every SMS report for accurate logging.

- **Deep Sleep**: Between readings the STM32 is in Standby mode and every sensor and the modem are switched off. Averages and counter survive in the backup registers.

- **Remote Control via SMS**: Comprehensive SMS command system for remote configuration and monitoring.

## Hardware Requirements
- **Microcontroller**: STM32F103C8T6 "Blue Pill" board.

- **GSM Module**: SIM800L module (ensure it comes with a spring antenna and a valid 2G SIM card).

- **DIP Switch**: 5-position DIP switch for sensors and MQTT.

- **Sensors**:
  - DHT11 Temperature and Humidity Sensor (Pin: PB1)
  - DS18B20 Waterproof Temperature Sensor (Pin: PB0) with 4.7kΩ pull-up resistor
  - FC-28 Soil Moisture Sensor (Analog Pin: PA1)
  - MQ2 Gas Sensor (Analog Pin: PA4)

- **Pin Assignments for DIP Switches**:
  - DIP Switch 1 (DHT11): PB12
  - DIP Switch 2 (DS18B20): PB13
  - DIP Switch 3 (Soil Moisture): PB14
  - DIP Switch 4 (MQ2 Gas): PB15
  - DIP Switch 5 (MQTT): PA8

- **Programmer**: FTDI FT232RL USB-to-Serial adapter for flashing the firmware.

- **Power Supply**:
  - A stable power source for the SIM800L is critical. A 3.7V LiPo battery or a dedicated buck converter capable of supplying at least 2A peak current is highly recommended. Powering the SIM800L directly from the Blue Pill's 3.3V pin will cause instability.

## Firmware
The firmware is an STM32CubeIDE project in [`Firmware/solar-gsm-stm32cubeide`](Firmware/solar-gsm-stm32cubeide). Its README has the build and flashing steps, the energy rules, the pin list and the tests. In short:

1. Copy `App/Inc/phone_numbers.example.h` to `App/Inc/phone_numbers.h` and enter your phone numbers. Git ignores that file.
2. Import the folder in STM32CubeIDE, choose the **Release** configuration and build.
3. Flash it with an ST-Link, or over the serial bootloader on PA9 and PA10 with BOOT0 high.

The earlier Arduino sketches are in `Firmware/OLD`. The last one, `sms-stm32`, belongs to the old `single-layer-modules` board, whose pins are different.

## DIP Switch Configuration
A 5-position DIP switch turns sensors and MQTT on or off:

- **DIP Switch 1 (PB12)**: DHT11 temperature and humidity sensor
- **DIP Switch 2 (PB13)**: DS18B20 waterproof temperature sensor
- **DIP Switch 3 (PB14)**: FC-28 soil moisture sensor
- **DIP Switch 4 (PB15)**: MQ2 gas sensor, needs outside 5 V
- **DIP Switch 5 (PA8)**: MQTT publishing to test.mosquitto.org

A closed switch (to ground) means on. The switches are read at every wake-up, so a change counts from the next reading.

## SMS Commands
Text these to the board's SIM card. Only the stored phone numbers are obeyed; texts from anyone else are deleted without an answer. The modem is off between reports, so answers come at the next check-in, normally within the hour, or right away after a press of the check-in button.

### Configuration Commands
- **`NUMSETA +94700000001`**, **`NUMSETB ...`**, **`NUMSETC ...`**: set phone number A, B or C
- **`SETID FARM01`**: set the customer ID (1 to 9 letters, digits, `-` or `.`)

### Status Commands
- **`STATUS`**: configuration, enabled sensors and supercapacitor voltage
- **`TEST`**: simple connectivity test
- **`SENSOR`**: current sensor readings
- **`MQTT`**: test MQTT publishing (if enabled)

### Example SMS Responses
- **STATUS**: `2026-12-25 14:24:19 - ID:FARM01 A:+94700000001 B:+94700000002 C: Sensors: DHT DS18B20 SOIL Supply:4.79V`
- **SENSOR**: `2026-12-25 14:24:19 - ID:FARM01 Current: DHT H:65.2% T:28.4C; DS18B20 T:27.8C; Soil:45.3%; `

## MQTT Integration
When the MQTT DIP switch is enabled (DIP Switch 5), the system will:

1. **Automatic Publishing**: After sending SMS data, automatically publish sensor data to MQTT
2. **MQTT Broker**: Uses test.mosquitto.org on port 1883 (public test broker)
3. **Topic Structure**: `zektopic/sensors/stm32/{customer_id}`
4. **Data Format**: JSON payload with sensor readings and metadata
5. **Manual Testing**: Use `MQTT` SMS command to test publishing

### MQTT Data Example
```json
{
  "customer_id": "FARM01",
  "timestamp": "2025-08-03 14:30:15",
  "dht_humidity": 65.2,
  "dht_temperature": 28.4,
  "ds18b20_temperature": 27.8,
  "soil_moisture": 45.3,
  "gas_level": 12.1,
  "reading_count": 12
}
```

Phone numbers and customer ID are saved in flash and persist across power cycles.
