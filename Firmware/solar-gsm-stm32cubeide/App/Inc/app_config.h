/**
 * app_config.h - behaviour you may want to change.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ---- Who gets the reports, and who may send commands --------------------
 * Put your numbers in App/Inc/phone_numbers.h (git-ignored), copied from
 * phone_numbers.example.h, so they never end up in the public repository.
 * They are only the first-boot defaults: NUMSETA/B/C change them by SMS. */
#if defined(__has_include)
#if __has_include("phone_numbers.h")
#include "phone_numbers.h"
#endif
#endif
#ifndef DEFAULT_PHONE_A
#define DEFAULT_PHONE_A     ""
#define DEFAULT_PHONE_B     ""
#define DEFAULT_PHONE_C     ""
#define DEFAULTS_ARE_EMPTY  1
#endif
#ifndef DEFAULT_CUSTOMER_ID
#define DEFAULT_CUSTOMER_ID "00000"
#endif

/* ---- Schedule ----------------------------------------------------------- */
#define READ_PERIOD_S           300     /* one sensor round every 5 minutes   */
#define REPORT_EVERY_READS      12      /* report after 12 rounds = 60 min    */

/* ---- Energy rules, on the supercapacitor voltage (mV) --------------------
 * Sized for two 50 F cells in series: 25 F, about 4.97 V full. The board cuts
 * the 3.3 V supply below about 3.1 V and restores it above about 3.5 V, so
 * everything has to stop well before 3.1 V.                                  */
#define VSTORE_FULL_MV          4200    /* above: report every hour           */
#define VSTORE_GSM_MIN_MV       3800    /* below: radio stays off             */
#define VSTORE_GSM_ABORT_MV     3300    /* a running session is cut here      */
#define VSTORE_READ_LOW_MV      3500    /* below: read every 30 min only      */
#define REPORT_EVERY_READS_LOW  36      /* between GSM_MIN and FULL: 3 hours  */
#define READ_PERIOD_LOW_S       1800

/* ---- GSM session limits ------------------------------------------------- */
#define GSM_BOOT_TIMEOUT_MS     10000   /* module must answer AT              */
#define GSM_REG_TIMEOUT_MS      60000   /* network registration               */
#define GSM_CLOCK_WAIT_MS       5000    /* wait for network time              */
#define GSM_INBOX_SETTLE_MS     10000   /* after registration, before the
                                           inbox is read, so that waiting SMS
                                           have been delivered                */
#define GSM_SESSION_MAX_MS      180000  /* whole session, then power is cut   */
#define GSM_BACKOFF_MAX_READS   72      /* longest wait after failures: 6 h   */
#define GSM_MAX_COMMANDS        5       /* commands handled per session       */

/* ---- MQTT (DIP switch 5) ------------------------------------------------ */
#define MQTT_APN                "Mobitel"
#define MQTT_SERVER             "test.mosquitto.org"
#define MQTT_PORT               1883
#define MQTT_CLIENT_PREFIX      "STM32_Sensor_"
#define MQTT_TOPIC_PREFIX       "zektopic/sensors/stm32/"

/* ---- Sensors ------------------------------------------------------------ */
#define DHT_POWERUP_MS          1100    /* DHT11 needs 1 s after power-on     */
#define DS18B20_CONVERT_MS      750
/* Raw 12-bit readings that count as 0 % and 100 % soil moisture. Measure your
 * own probe in dry air and in water and put the two values here.            */
#define SOIL_RAW_DRY            4095
#define SOIL_RAW_WET            0

/* ---- Debug log on USART1, 115200 baud ------------------------------------
 * Costs energy, so the Release build leaves it out.                         */
#ifndef LOG_ENABLE
#ifdef DEBUG
#define LOG_ENABLE              1
#else
#define LOG_ENABLE              0
#endif
#endif

#endif
