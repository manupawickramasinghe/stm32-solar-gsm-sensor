/**
 * port.h - the thin line between the application and the hardware.
 *
 * App/Src/port_stm32.c implements it on the STM32F103. Tests/host/sim.c implements
 * it on a PC, which is how the application logic is tested without a board.
 */
#ifndef PORT_H
#define PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* time */
uint32_t port_ms(void);             /* milliseconds since wake-up            */
void     port_idle(void);           /* CPU sleeps until the next interrupt;
                                       also feeds the watchdog               */
void     port_delay(uint32_t ms);

/* power switches: unpowered loads also get their signal pins parked */
void port_sensor_power(bool on);
void port_gsm_power(bool on);       /* rail, and the UART with it            */
void port_gsm_pwrkey(bool pressed);
void port_heater_power(bool on);
bool port_ext5v_present(void);

/* inputs */
enum { DIP_DHT = 0, DIP_DS18B20, DIP_SOIL, DIP_GAS, DIP_MQTT, DIP_COUNT };
uint8_t  port_dip_read(void);       /* bit n set = switch n closed           */
uint16_t port_soil_raw(void);       /* averaged, 0..4095                     */
uint16_t port_gas_raw(void);
uint16_t port_store_mv(void);       /* supercapacitor voltage                */

/* sensors on one wire each */
bool    port_dht_read(uint8_t data[5]);
bool    port_ow_reset(void);
void    port_ow_write(uint8_t byte);
uint8_t port_ow_read(void);

/* GSM UART */
int  port_gsm_getc(void);           /* -1 when nothing is waiting            */
void port_gsm_write(const void *data, size_t len);

/* RTC: seconds since 1970, local time once the network has set it */
uint32_t port_rtc_get(void);
void     port_rtc_set(uint32_t t);

/* ten 16-bit registers that survive Standby and resets */
#define PORT_BKP_WORDS 10
uint16_t port_bkp_read(int i);
void     port_bkp_write(int i, uint16_t v);

/* two flash pages for the settings */
#define PORT_CFG_PAGES 2
const void *port_cfg_page(int page);
bool        port_cfg_write(int page, const void *data, size_t len); /* erases first */

void port_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
