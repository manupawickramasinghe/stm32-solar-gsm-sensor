#include "sim.h"
#include "board.h"
#include "port.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sim S;
static uint32_t ms;             /* since wake-up */
static double   rtc;            /* the board's own clock */
static uint16_t bkp[PORT_BKP_WORDS];
static uint8_t  flash[PORT_CFG_PAGES][1024];
static jmp_buf  watchdog;

/* ---- modem --------------------------------------------------------------- */
static struct {
    char     out[4096]; uint32_t when[4096]; int head, tail;
    char     line[512]; int n;
    uint32_t t_on;
    bool     text_mode, tcp_mode, up; size_t tcp_left; int clts;
    char     to[24];
} M;

static void say(uint32_t delay, const char *fmt, ...)
{
    char b[600];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    uint32_t t = ms + delay;
    if (M.head != M.tail && M.when[(M.head + 4095) % 4096] > t)
        t = M.when[(M.head + 4095) % 4096];
    for (int i = 0; i < n; i++) {
        M.out[M.head] = b[i];
        M.when[M.head] = t + (uint32_t)i;       /* 9600 baud: about 1 ms a byte */
        M.head = (M.head + 1) % 4096;
    }
}
static bool registered(void) { return S.reg_ms != UINT32_MAX && ms - M.t_on > S.reg_ms; }

static void stamp(char *b)
{
    extern void time_format(uint32_t, char *);
    char t[20];
    time_format(S.nitz && registered() ? S.epoch : 1072915200u /* 2004-01-01 */, t);
    sprintf(b, "%.2s/%.2s/%.2s,%.8s+22", t + 2, t + 5, t + 8, t + 11);
}

static void at(const char *c)
{
    int i;
    char b[40];
    if (!strcmp(c, "AT") || !strcmp(c, "ATE0") || !strcmp(c, "AT&W")) say(20, "\r\nOK\r\n");
    else if (!strcmp(c, "AT+CPIN?")) say(20, S.sim_missing ? "\r\n+CME ERROR: SIM not inserted\r\n" : "\r\n+CPIN: READY\r\n\r\nOK\r\n");
    else if (!strcmp(c, "AT+CLTS?")) say(20, "\r\n+CLTS: %d\r\n\r\nOK\r\n", M.clts);
    else if (!strcmp(c, "AT+CLTS=1")) { M.clts = 1; say(20, "\r\nOK\r\n"); }
    else if (!strcmp(c, "AT+CREG?")) say(20, "\r\n+CREG: 0,%d\r\n\r\nOK\r\n", S.denied ? 3 : registered() ? 1 : 2);
    else if (!strcmp(c, "AT+CCLK?")) { stamp(b); say(20, "\r\n+CCLK: \"%s\"\r\n\r\nOK\r\n", b); }
    else if (!strncmp(c, "AT+CPMS=", 8)) {
        int used = 0;
        for (i = 1; i <= 10; i++) used += S.inbox[i].from[0] != 0;
        say(100, "\r\n+CPMS: %d,10,%d,10,%d,10\r\n\r\nOK\r\n", used, used, used);
    } else if (sscanf(c, "AT+CMGR=%d", &i) == 1) {
        if (S.inbox[i].from[0]) { stamp(b); say(100, "\r\n+CMGR: \"REC UNREAD\",\"%s\",\"\",\"%s\"\r\n%s\r\n\r\nOK\r\n", S.inbox[i].from, b, S.inbox[i].text); }
        else say(50, "\r\nOK\r\n");
    } else if (sscanf(c, "AT+CMGD=%d", &i) == 1) { S.inbox[i].from[0] = 0; say(100, "\r\nOK\r\n"); }
    else if (sscanf(c, "AT+CMGS=\"%23[^\"]\"", M.to) == 1) {
        if (!registered()) say(100, "\r\n+CMS ERROR: 30\r\n");
        else { say(50, "\r\n> "); M.text_mode = true; M.n = 0; }
    } else if (!strcmp(c, "AT+CPOWD=1")) { say(1000, "\r\nNORMAL POWER DOWN\r\n"); M.up = false; }
    else if (!strcmp(c, "AT+CIPSHUT")) say(300, "\r\nSHUT OK\r\n");
    else if (!strcmp(c, "AT+CIFSR")) say(50, "\r\n10.1.2.3\r\n");
    else if (!strcmp(c, "AT+CIICR")) say(3000, "\r\nOK\r\n");
    else if (!strncmp(c, "AT+CIPSTART=", 12)) { say(50, "\r\nOK\r\n"); say(2000, S.tcp_fail ? "\r\nCONNECT FAIL\r\n" : "\r\nCONNECT OK\r\n"); }
    else if (sscanf(c, "AT+CIPSEND=%d", &i) == 1) { say(50, "\r\n> "); M.tcp_mode = true; M.tcp_left = (size_t)i; S.ntcp = 0; }
    else if (!strncmp(c, "AT+", 3)) say(20, "\r\nOK\r\n");
    else say(20, "\r\nERROR\r\n");
}

void port_gsm_write(const void *d, size_t len)
{
    const char *p = d;
    ms += (uint32_t)len;
    if (!S.gsm_on) { S.back_powered++; return; }
    if (S.modem_dead || !M.up || ms - M.t_on < 3000) return;
    while (len--) {
        char c = *p++;
        if (M.tcp_mode) {
            S.tcp[S.ntcp++] = (uint8_t)c;
            if (--M.tcp_left == 0) {
                M.tcp_mode = false;
                say(500, "\r\nSEND OK\r\n");
                say(500, "\r\n+IPD,4:"); say(0, "\x20\x02%c%c", 0, 0);
                say(200, "\r\n+IPD,4:"); say(0, "\x40\x02%c\x01", 0);
            }
        } else if (M.text_mode) {
            if (c == 0x1B) M.text_mode = false;
            else if (c == 0x1A) {
                M.text_mode = false;
                M.line[M.n] = 0; M.n = 0;
                if (S.cms_errors > 0) { S.cms_errors--; say(3000, "\r\n+CMS ERROR: 38\r\n"); }
                else {
                    strcpy(S.sent[S.nsent].to, M.to);
                    strcpy(S.sent[S.nsent++].text, M.line);
                    say(3000, "\r\n+CMGS: 7\r\n\r\nOK\r\n");
                }
            } else M.line[M.n++] = c;
        } else if (c == '\r') { M.line[M.n] = 0; M.n = 0; at(M.line); }
        else if (c >= ' ') M.line[M.n++] = c;
    }
}
int port_gsm_getc(void)
{
    if (M.head == M.tail || M.when[M.tail] > ms) return -1;
    int c = (uint8_t)M.out[M.tail];
    M.tail = (M.tail + 1) % 4096;
    return c;
}

/* ---- power and time ------------------------------------------------------ */
static void drain_j(double j)
{
    double e = S.farad * S.v * S.v / 2 - j;
    S.v = e > 0 ? __builtin_sqrt(2 * e / S.farad) : 0;
    if (S.v > 4.97) S.v = 4.97;
}
uint32_t port_ms(void) { return ms; }
void port_idle(void)
{
    static double part;
    ms++;
    rtc += 0.001;
    part += 0.001;
    if (part >= 1) { part -= 1; S.epoch++; }
    double w = 0.012 - S.solar_w;               /* CPU about 3 mA at 3.3 V */
    if (S.sens_on) { w += 0.03; S.sensor_s += 0.001; }
    if (S.gsm_on)  { w += S.gsm_w; S.gsm_s += 0.001; }
    drain_j(w * 0.001);
    S.awake_s += 0.001;
    if (S.hang_power && S.gsm_on && ms - M.t_on > 8000) { S.hang_power = false; longjmp(watchdog, 1); }
}
void port_delay(uint32_t n) { while (n--) port_idle(); }
void port_sensor_power(bool on) { S.sens_on = on; }
void port_heater_power(bool on) { S.heat_on = on; }
void port_gsm_pwrkey(bool p) { (void)p; }
void port_gsm_power(bool on)
{
    if (on && !S.gsm_on) { int clts = M.clts; memset(&M, 0, sizeof M); M.clts = clts; M.t_on = ms; M.up = true; S.sessions++; }
    S.gsm_on = on;
}
bool port_ext5v_present(void) { return S.ext5v; }
uint8_t port_dip_read(void) { return S.dips; }
uint16_t port_soil_raw(void) { return S.sens_on ? S.soil : 0; }
uint16_t port_gas_raw(void) { return S.gas; }
uint16_t port_store_mv(void) { return (uint16_t)(S.v * 1000); }

/* ---- sensors -------------------------------------------------------------- */
bool port_dht_read(uint8_t d[5])
{
    if (!S.sens_on || !S.dht_ok) return false;
    if (S.dht_fail_reads > 0) { S.dht_fail_reads--; return false; }
    memcpy(d, S.dht, 5);
    return true;
}
static int ow_pos; static uint32_t ow_t; static bool ow_conv;
bool port_ow_reset(void) { ow_pos = 0; return S.sens_on && S.ds_present; }
void port_ow_write(uint8_t b) { if (b == 0x44) { ow_t = ms; ow_conv = true; } if (b == 0xBE && !(ow_conv && ms - ow_t >= 750)) ow_pos = 100; }
uint8_t port_ow_read(void) { return ow_pos < 9 ? S.ds[ow_pos++] : 0xFF; }

/* ---- memory ---------------------------------------------------------------- */
uint32_t port_rtc_get(void) { return (uint32_t)rtc; }
void port_rtc_set(uint32_t t) { rtc = t; }
uint16_t port_bkp_read(int i) { return bkp[i]; }
void port_bkp_write(int i, uint16_t v) { bkp[i] = v; }
const void *port_cfg_page(int p) { return flash[p]; }
bool port_cfg_write(int p, const void *d, size_t n) { memset(flash[p], 0xFF, 1024); memcpy(flash[p], d, n); S.flash_writes++; return true; }
void port_log(const char *f, ...) { if (getenv("SIM_LOG")) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); } }

/* ---- control ---------------------------------------------------------------- */
void sim_reset(void)
{
    memset(&S, 0, sizeof S);
    memset(&M, 0, sizeof M);
    memset(flash, 0xFF, sizeof flash);
    S.farad = 25; S.v = 4.9; S.dips = 0x07;
    memcpy(S.dht, (uint8_t[]){65, 0, 28, 5, 98}, 5); S.dht_ok = true;
    memcpy(S.ds, (uint8_t[]){0xBD, 0x01, 0x4B, 0x46, 0x7F, 0xFF, 0x0C, 0x10, 0}, 9);  /* 27.8 C */
    uint8_t crc = 0;
    for (int i = 0; i < 8; i++) { crc ^= S.ds[i]; for (int k = 0; k < 8; k++) crc = (uint8_t)(crc & 1 ? (crc >> 1) ^ 0x8C : crc >> 1); }
    S.ds[8] = crc; S.ds_present = true;
    S.soil = 2048; S.gas = 1000;
    S.nitz = true; S.reg_ms = 12000; S.gsm_w = 0.32 / 0.85;
    S.epoch = 1798205045u;      /* 2026-12-25 13:24:05 */
    sim_power_cycle();
}
void sim_power_cycle(void) { memset(bkp, 0, sizeof bkp); rtc = 0; }
void sim_sms(int slot, const char *from, const char *text) { strcpy(S.inbox[slot].from, from); strcpy(S.inbox[slot].text, text); }

sleep_plan_t sim_wake(wake_t reason)
{
    ms = 0;
    volatile wake_t why = reason;
    if (setjmp(watchdog)) { S.gsm_on = S.sens_on = false; ms = 0; why = WAKE_WATCHDOG; }
    sleep_plan_t p = app_run(why);
    double left = p.seconds - ms / 1000.0;
    if (left < 5) left = 5;
    rtc += left;
    S.epoch += (uint32_t)(left + 0.5);
    drain_j((0.0002 - S.solar_w) * left);
    return p;
}
