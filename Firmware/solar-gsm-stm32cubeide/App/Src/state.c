#include "state.h"
#include "port.h"
#include <string.h>

#define MAGIC   0xA5
#define OFFSET  550     /* -55.0 C, the lowest value any channel can have */
#define N_MAX   36      /* 36 * (1250 + 550) still fits in 16 bits        */

static uint8_t crc8(const uint16_t *w, int count)
{
    uint8_t crc = 0xFF;
    for (int i = 0; i < count; i++) {
        for (int b = 0; b < 2; b++) {
            crc ^= (uint8_t)(w[i] >> (8 * b));
            for (int k = 0; k < 8; k++)
                crc = (uint8_t)((crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1);
        }
    }
    return crc;
}

bool state_load(state_t *s)
{
    uint16_t w[PORT_BKP_WORDS];

    memset(s, 0, sizeof *s);
    for (int i = 0; i < PORT_BKP_WORDS; i++)
        w[i] = port_bkp_read(i);
    if ((w[0] >> 8) != MAGIC || (w[0] & 0xFF) != crc8(&w[1], PORT_BKP_WORDS - 1))
        return false;

    for (int i = 0; i < CH_COUNT; i++)
        s->sum[i] = w[1 + i];
    s->n[0] = w[6] & 0x3F;
    s->n[1] = (w[6] >> 6) & 0x3F;
    s->fails = (uint8_t)(w[6] >> 12);
    s->n[2] = w[7] & 0x3F;
    s->n[3] = (w[7] >> 6) & 0x3F;
    s->in_session  = (w[7] >> 12) & 1;
    s->time_valid  = (w[7] >> 13) & 1;
    s->heater_warm = (w[7] >> 14) & 1;
    s->n[4] = w[8] & 0x3F;
    s->rounds  = (uint8_t)(w[9] & 0xFF);
    s->backoff = (uint8_t)(w[9] >> 8);
    return true;
}

void state_save(const state_t *s)
{
    uint16_t w[PORT_BKP_WORDS];

    for (int i = 0; i < CH_COUNT; i++)
        w[1 + i] = s->sum[i];
    w[6] = (uint16_t)(s->n[0] | (s->n[1] << 6) | (s->fails << 12));
    w[7] = (uint16_t)(s->n[2] | (s->n[3] << 6) | (s->in_session << 12) |
                      (s->time_valid << 13) | (s->heater_warm << 14));
    w[8] = s->n[4];
    w[9] = (uint16_t)(s->rounds | (s->backoff << 8));
    w[0] = (uint16_t)((MAGIC << 8) | crc8(&w[1], PORT_BKP_WORDS - 1));
    for (int i = 0; i < PORT_BKP_WORDS; i++)
        port_bkp_write(i, w[i]);
}

void state_add(state_t *s, int ch, int16_t value)
{
    if (value == NO_VALUE || value < -OFFSET || value > 1250)
        return;                         /* a failed read must not count */
    if (s->n[ch] >= N_MAX) {            /* full: older readings count half */
        s->sum[ch] /= 2;
        s->n[ch] /= 2;
    }
    s->sum[ch] = (uint16_t)(s->sum[ch] + value + OFFSET);
    s->n[ch]++;
}

int16_t state_avg(const state_t *s, int ch)
{
    if (s->n[ch] == 0)
        return NO_VALUE;
    return (int16_t)((s->sum[ch] + s->n[ch] / 2) / s->n[ch] - OFFSET);
}

void state_clear_averages(state_t *s)
{
    memset(s->sum, 0, sizeof s->sum);
    memset(s->n, 0, sizeof s->n);
    s->rounds = 0;
}
