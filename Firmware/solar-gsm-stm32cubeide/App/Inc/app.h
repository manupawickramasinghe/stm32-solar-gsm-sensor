#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    WAKE_COLD,      /* power was off, nothing remembered         */
    WAKE_RESET,     /* reset button or programmer                */
    WAKE_WATCHDOG,  /* the watchdog had to step in               */
    WAKE_TIMER,     /* the RTC alarm: a normal reading round     */
    WAKE_BUTTON     /* check-in button                           */
} wake_t;

typedef struct {
    uint32_t seconds;       /* how long to sleep                             */
    bool     keep_heater;   /* outside 5 V is there: MQ2 heater stays on     */
} sleep_plan_t;

/* One complete wake-up: read, decide, maybe talk to the network. Returns how
 * long to sleep. All loads are off again when it returns, except the MQ2 heater
 * if keep_heater is set. */
sleep_plan_t app_run(wake_t why);

#endif
