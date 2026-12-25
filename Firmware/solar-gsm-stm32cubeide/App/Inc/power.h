/* power.h - boot, sleep and the RTC. Hardware only, no application logic. */
#ifndef POWER_H
#define POWER_H

#include "app.h"

/* First thing in main(), before the clocks are set up. When the last run asked
 * to sleep, this does it and does not return. */
void   power_early(void);
wake_t power_wake_reason(void);
void   power_rtc_start(void);           /* clock source, needs the HSE/tick  */
void   power_sleep(sleep_plan_t plan) __attribute__((noreturn));

void   power_watchdog_start(void);
void   power_watchdog_feed(void);

#endif
