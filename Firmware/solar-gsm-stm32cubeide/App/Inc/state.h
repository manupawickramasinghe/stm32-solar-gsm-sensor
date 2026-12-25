/**
 * state.h - what the board remembers while it sleeps.
 *
 * Standby loses the RAM. Ten 16-bit backup registers survive, and writing them
 * does not wear anything out, unlike the flash. Everything that changes on each
 * reading lives there.
 */
#ifndef STATE_H
#define STATE_H

#include <stdbool.h>
#include <stdint.h>

/* measured channels, all in tenths (28.5 C = 285, 65.2 % = 652) */
enum { CH_HUM = 0, CH_DHT_T, CH_DS_T, CH_SOIL, CH_GAS, CH_COUNT };
#define NO_VALUE INT16_MIN

typedef struct {
    uint16_t sum[CH_COUNT];     /* each value is stored with an offset of 550 */
    uint8_t  n[CH_COUNT];       /* valid readings in the sum, 0..36           */
    uint8_t  rounds;            /* rounds of 5 min since the last report      */
    uint8_t  backoff;           /* rounds to wait before the radio may start  */
    uint8_t  fails;             /* failed sessions in a row, 0..15            */
    bool     in_session;        /* radio is (or was, before a reset) running  */
    bool     time_valid;        /* the RTC has been set from the network      */
    bool     heater_warm;       /* MQ2 heater was on during the last sleep    */
} state_t;

bool    state_load(state_t *s);         /* false: nothing valid, s is cleared */
void    state_save(const state_t *s);
void    state_add(state_t *s, int ch, int16_t value);
int16_t state_avg(const state_t *s, int ch);        /* NO_VALUE without data  */
void    state_clear_averages(state_t *s);

#endif
