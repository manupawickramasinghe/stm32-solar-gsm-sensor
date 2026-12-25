/* report.h - every text the board sends. Same wording as the Arduino version. */
#ifndef REPORT_H
#define REPORT_H

#include "settings.h"
#include "state.h"
#include <stddef.h>

#define SMS_MAX 160

typedef struct {
    settings_t *cfg;
    uint8_t     dips;
    int16_t     now[CH_COUNT];  /* the reading just taken        */
    uint16_t    store_mv;
    bool        pairing;        /* no number stored yet, and the button was
                                   pressed: accept NUMSETA from anyone      */
    const char *stamp;          /* "2026-12-25 13:24:05" or NULL */
} report_ctx_t;

void report_hourly(const report_ctx_t *c, const state_t *s, char *out, size_t size);
void report_json(const report_ctx_t *c, const state_t *s, char *out, size_t size);
void report_json_test(const report_ctx_t *c, char *out, size_t size);

typedef struct {
    bool reply;             /* out holds an answer for the sender */
    bool settings_changed;  /* save them                          */
    bool mqtt_test;         /* publish a test message             */
} command_t;

/* Runs one SMS command. Senders that are not one of the three stored numbers get
 * no answer and change nothing, except while pairing. */
command_t command_run(report_ctx_t *c, const char *from, const char *text, char *out, size_t size);

#endif
