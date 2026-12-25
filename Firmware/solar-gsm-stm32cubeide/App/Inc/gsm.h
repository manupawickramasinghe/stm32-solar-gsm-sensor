/**
 * gsm.h - SIM800L driver.
 *
 * Every call waits for the module's real answer, with a limit, instead of a
 * fixed delay. All calls share one session deadline and stop early when the
 * supercapacitor drops too low, so a bad network can't drain the board.
 */
#ifndef GSM_H
#define GSM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    GSM_OK = 0,
    GSM_NO_MODULE,      /* no answer to AT                      */
    GSM_NO_SIM,         /* SIM missing, locked or not readable  */
    GSM_NO_NETWORK,     /* not registered in time               */
    GSM_LOW_POWER,      /* supercapacitor too low, gave up      */
    GSM_TIMEOUT         /* session deadline                     */
} gsm_result_t;

typedef struct {
    char from[24];
    char text[161];     /* first line only, cut at 160          */
} sms_t;

gsm_result_t gsm_start(void);           /* power on, configure, register     */
void         gsm_stop(void);            /* tidy shutdown, then power off     */
gsm_result_t gsm_status(void);          /* why calls started failing         */
uint32_t     gsm_since_registered(void);

bool gsm_network_time(uint32_t *t);     /* local time, seconds since 1970    */
bool gsm_send_sms(const char *number, const char *text);

/* SMS slots on the SIM: *used messages stored, returns the number of slots */
int  gsm_inbox(int *used);
int  gsm_read_sms(int slot, sms_t *m);  /* 1 read, 0 slot empty, -1 failed   */
bool gsm_delete_sms(int slot);

/* one TCP exchange over GPRS: sends tx, collects the answer until `done`
 * says it is complete */
bool gsm_tcp_exchange(const char *apn, const char *host, int port,
                      const uint8_t *tx, size_t txlen,
                      bool (*done)(const uint8_t *rx, size_t n));

/* time helpers */
bool cclk_parse(const char *line, uint32_t *t);
void time_format(uint32_t t, char out[20]);     /* 2026-12-25 13:24:05 */

#endif
