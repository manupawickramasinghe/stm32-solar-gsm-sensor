/* sim.h - a pretend board: sensors, SIM800 modem, supercapacitor, RTC, flash. */
#ifndef SIM_H
#define SIM_H
#include "app.h"
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct { char from[24]; char text[400]; } inbox_t;
typedef struct { char to[24]; char text[200]; } sent_t;

extern struct sim {
    /* world */
    double   v;             /* supercapacitor voltage                        */
    double   farad;
    double   solar_w;       /* power reaching the capacitor                  */
    uint8_t  dips;
    bool     ext5v;
    uint16_t soil, gas;
    uint8_t  dht[5];  bool dht_ok;  int dht_fail_reads;
    uint8_t  ds[9];   bool ds_present;
    /* modem behaviour */
    bool     modem_dead, sim_missing, nitz, denied;
    uint32_t reg_ms;        /* time to register, UINT32_MAX = never          */
    double   gsm_w;         /* mean power taken from the capacitor           */
    int      cms_errors;    /* the next n sends fail                         */
    bool     tcp_fail;
    bool     hang_power;    /* the watchdog bites during the next session    */
    inbox_t  inbox[11];     /* slots 1..10                                   */
    /* what happened */
    sent_t   sent[64]; int nsent;
    uint8_t  tcp[600]; size_t ntcp;
    double   gsm_s, sensor_s, awake_s;
    int      sessions, flash_writes, back_powered;
    uint32_t epoch;         /* true local time                               */
    bool     sens_on, gsm_on, heat_on;
} S;

void sim_reset(void);           /* new board, empty flash                     */
void sim_power_cycle(void);     /* supply lost: backup registers and RTC gone */
sleep_plan_t sim_wake(wake_t why);  /* one wake-up plus the sleep after it   */
void sim_sms(int slot, const char *from, const char *text);
#endif
