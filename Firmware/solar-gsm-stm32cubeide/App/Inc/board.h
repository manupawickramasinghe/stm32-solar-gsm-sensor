/**
 * board.h - everything that depends on how the board is wired.
 *
 * Pin numbers are the CubeMX user labels in the .ioc (they land in main.h).
 * What a pin *means* (switch polarity, settling time, divider) is here, so a
 * board change touches the .ioc labels and this file, nothing else.
 */
#ifndef BOARD_H
#define BOARD_H

/* ---- Power switches: MCU level that turns each load ON (1 = high) -------
 * In Standby and during reset the MCU pins float, so the board itself has to
 * hold every switch off (pull resistor on the gate or enable). */
#define SENS_EN_ON_LEVEL        1   /* 3.3 V sensor rail: DHT11, DS18B20, soil */
#define GSM_EN_ON_LEVEL         1   /* modem supply                           */
#define HEAT_EN_ON_LEVEL        1   /* 5 V supply of the MQ2 heater           */
#define PWRKEY_ON_LEVEL         1   /* 1 = pin high pulls PWRKEY low          */

/* ---- Settling times after a switch turns on (ms) ------------------------ */
#define SENS_RAIL_SETTLE_MS     5
#define GSM_RAIL_SETTLE_MS      50

/* ---- SIM800L start ------------------------------------------------------ */
/* The bare modem (SIM800C or SIM800L) needs a PWRKEY pulse of at least 1 s. The
 * EVB module starts by itself and ignores it. */
#define GSM_PWRKEY_PULSE_MS     1200

/* ---- Supercapacitor voltage sense --------------------------------------- */
#define VSTORE_ADC_CHANNEL      ADC_CHANNEL_5
#define VSTORE_DIV_NUM          2   /* V(store) = V(pin) * NUM / DEN          */
#define VSTORE_DIV_DEN          1
#define VDDA_MV                 3300

/* ---- Analog sensors ----------------------------------------------------- */
#define SOIL_ADC_CHANNEL        ADC_CHANNEL_1
#define GAS_ADC_CHANNEL         ADC_CHANNEL_4

/* ---- Options fitted on the board ---------------------------------------- */
#define BOARD_HAS_LSE           1   /* 32.768 kHz crystal on PC14/PC15. If it
                                       does not start, the RTC runs from the
                                       internal oscillator instead.           */
#define BOARD_HAS_EXT5V_SENSE   1   /* EXT5V pin is high when outside 5 V is
                                       there. 0 = MQ2 is never used.          */
#endif
