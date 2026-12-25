#include "gsm.h"
#include "app_config.h"
#include "board.h"
#include "port.h"
#include <stdio.h>
#include <string.h>

static uint32_t     t_session, t_registered, t_vcheck;
static gsm_result_t status;

gsm_result_t gsm_status(void) { return status; }
uint32_t gsm_since_registered(void) { return port_ms() - t_registered; }

/* ---- waiting ------------------------------------------------------------ */

/* False once the session has to end. Checked in every wait loop. */
static bool session_ok(void)
{
    if (status != GSM_OK)
        return false;
    uint32_t now = port_ms();
    if (now - t_session > GSM_SESSION_MAX_MS) {
        status = GSM_TIMEOUT;
    } else if (now - t_vcheck >= 500) {
        t_vcheck = now;
        if (port_store_mv() < VSTORE_GSM_ABORT_MV)
            status = GSM_LOW_POWER;
    }
    return status == GSM_OK;
}

static bool pause_ms(uint32_t ms)
{
    uint32_t t0 = port_ms();
    while (port_ms() - t0 < ms) {
        if (!session_ok())
            return false;
        port_idle();
    }
    return true;
}

/* next byte before the deadline, or -1 */
static int getc_until(uint32_t t0, uint32_t timeout)
{
    for (;;) {
        int c = port_gsm_getc();
        if (c >= 0)
            return c;
        if (port_ms() - t0 >= timeout || !session_ok())
            return -1;
        port_idle();
    }
}

/* Throw away input until the line has been quiet. Leftovers of one answer must
 * never be read as the answer to the next command. */
static void drain(uint32_t quiet_ms)
{
    uint32_t t0 = port_ms(), last = t0;
    while (port_ms() - last < quiet_ms && port_ms() - t0 < 3000) {
        if (port_gsm_getc() >= 0)
            last = port_ms();
        else
            port_idle();
    }
}

/* One line without CR/LF; empty lines are skipped. -1 on timeout. */
static int read_line(char *buf, size_t size, uint32_t t0, uint32_t timeout)
{
    size_t n = 0;
    for (;;) {
        int c = getc_until(t0, timeout);
        if (c < 0)
            return -1;
        if (c == '\r')
            continue;
        if (c == '\n') {
            if (n == 0)
                continue;
            buf[n] = 0;
            return (int)n;
        }
        if (n < size - 1)
            buf[n++] = (char)c;
    }
}

static bool starts(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static bool is_error(const char *l)
{
    return !strcmp(l, "ERROR") || starts(l, "+CME ERROR") || starts(l, "+CMS ERROR");
}

/* ---- commands ----------------------------------------------------------- */

static void send_cmd(const char *cmd)
{
    drain(20);
    port_log("> %s\n", cmd);
    port_gsm_write(cmd, strlen(cmd));
    port_gsm_write("\r", 1);
}

/* Reads lines until `final` or an error. The line that starts with `want`, if
 * given, is copied to out. */
static bool expect(const char *final, const char *want, char *out, size_t size, uint32_t timeout)
{
    char line[96];
    uint32_t t0 = port_ms();

    if (out)
        out[0] = 0;
    while (read_line(line, sizeof line, t0, timeout) >= 0) {
        port_log("< %s\n", line);
        if (starts(line, final))
            return true;
        if (is_error(line))
            return false;
        if (want && out && starts(line, want)) {
            strncpy(out, line, size - 1);
            out[size - 1] = 0;
        }
    }
    return false;
}

static bool cmd(const char *c, uint32_t timeout)
{
    send_cmd(c);
    return expect("OK", NULL, NULL, 0, timeout);
}

static bool query(const char *c, const char *want, char *out, size_t size, uint32_t timeout)
{
    send_cmd(c);
    return expect("OK", want, out, size, timeout) && out[0];
}

/* waits for the '>' prompt */
static bool prompt(uint32_t timeout)
{
    uint32_t t0 = port_ms();
    int c;
    while ((c = getc_until(t0, timeout)) >= 0) {
        if (c == '>')
            return true;
        if (c == 'E')                       /* ERROR, +CMS ERROR, +CME ERROR */
            return false;
    }
    return false;
}

/* ---- session ------------------------------------------------------------ */

static gsm_result_t fail(gsm_result_t why)
{
    if (status == GSM_OK)
        status = why;
    return status;
}

static gsm_result_t wait_for_network(void)
{
    char l[32];
    uint32_t t0 = port_ms();
    int denied = 0;

    while (port_ms() - t0 < GSM_REG_TIMEOUT_MS) {
        if (query("AT+CREG?", "+CREG:", l, sizeof l, 2000)) {
            const char *comma = strchr(l, ',');
            char st = comma ? comma[1] : '0';
            if (st == '1' || st == '5') {
                t_registered = port_ms();
                return GSM_OK;
            }
            /* 3 = registration denied; it won't change by waiting a minute */
            denied = st == '3' ? denied + 1 : 0;
            if (denied >= 15)
                break;
        }
        if (!pause_ms(1000))
            break;
    }
    return fail(GSM_NO_NETWORK);
}

gsm_result_t gsm_start(void)
{
    char l[48];

    status = GSM_OK;
    t_session = t_vcheck = port_ms();

    port_gsm_power(true);
    pause_ms(GSM_RAIL_SETTLE_MS);
    port_gsm_pwrkey(true);
    pause_ms(GSM_PWRKEY_PULSE_MS);
    port_gsm_pwrkey(false);

    /* The module works out our baud rate from the AT itself. */
    bool alive = false;
    uint32_t t0 = port_ms();
    while (!alive && port_ms() - t0 < GSM_BOOT_TIMEOUT_MS && session_ok())
        alive = cmd("AT", 500);
    if (!alive)
        return fail(GSM_NO_MODULE);
    cmd("ATE0", 1000);

    /* The SIM can need a few seconds after power-on. */
    bool sim = false;
    t0 = port_ms();
    while (!sim && port_ms() - t0 < 10000 && session_ok()) {
        sim = query("AT+CPIN?", "+CPIN:", l, sizeof l, 5000) && strstr(l, "READY");
        if (!sim && (strstr(l, "PIN") || strstr(l, "PUK")) && !strstr(l, "NOT"))
            break;                          /* locked: waiting won't help */
        if (!sim)
            pause_ms(1000);
    }
    if (!sim)
        return fail(GSM_NO_SIM);

    cmd("AT+CNMI=0,0,0,0,0", 1000);         /* no surprise messages in between */
    if (!query("AT+CLTS?", "+CLTS:", l, sizeof l, 1000) || !strchr(l, '1')) {
        cmd("AT+CLTS=1", 1000);             /* set the clock from the network */
        cmd("AT&W", 1000);
    }
    if (!cmd("AT+CMGF=1", 2000))            /* SMS as text */
        return fail(GSM_NO_MODULE);
    cmd("AT+CSCS=\"GSM\"", 1000);
    cmd("AT+CSDH=0", 1000);
    return wait_for_network();
}

/* Always ends with the supply off, whatever state the module is in. */
void gsm_stop(void)
{
    if (status != GSM_LOW_POWER && status != GSM_NO_MODULE) {
        status = GSM_OK;
        t_session = port_ms();
        send_cmd("AT+CPOWD=1");             /* leaves the network properly */
        expect("NORMAL POWER DOWN", NULL, NULL, 0, 3000);
    }
    port_gsm_power(false);
}

/* ---- network time ------------------------------------------------------- */

static bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

/* +CCLK: "26/12/25,13:24:05+22". The module starts at 2004 until the network
 * has given it the time, so years before 2026 are not believed. */
bool cclk_parse(const char *l, uint32_t *t)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    static const char pattern[] = "00/00/00,00:00:00";
    int v[6] = {0};
    const char *p = strchr(l, '"');

    if (!p)
        return false;
    p++;
    for (int i = 0, k = 0; pattern[i]; i++) {
        if (pattern[i] == '0') {
            if (p[i] < '0' || p[i] > '9')
                return false;
            v[k] = v[k] * 10 + (p[i] - '0');
        } else {
            if (p[i] != pattern[i])
                return false;
            k++;
        }
    }
    int y = 2000 + v[0], m = v[1], d = v[2];
    if (y < 2026 || y > 2099 || m < 1 || m > 12 || d < 1 ||
        d > days[m - 1] + (m == 2 && leap(y)) || v[3] > 23 || v[4] > 59 || v[5] > 60)
        return false;

    uint32_t n = 0;
    for (int i = 1970; i < y; i++)
        n += leap(i) ? 366 : 365;
    for (int i = 1; i < m; i++)
        n += days[i - 1] + (uint32_t)(i == 2 && leap(y));
    n += (uint32_t)d - 1;
    *t = n * 86400u + (uint32_t)v[3] * 3600u + (uint32_t)v[4] * 60u + (uint32_t)v[5];
    return true;
}

void time_format(uint32_t t, char out[20])
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    uint32_t d = t / 86400, s = t % 86400;
    int y = 1970, m = 0;
    while (d >= (leap(y) ? 366u : 365u)) {
        d -= leap(y) ? 366u : 365u;
        y++;
    }
    for (;; m++) {
        uint32_t n = days[m] + (uint32_t)(m == 1 && leap(y));
        if (d < n)
            break;
        d -= n;
    }
    snprintf(out, 20, "%04u-%02u-%02u %02u:%02u:%02u", (unsigned)y % 10000u, (unsigned)(m + 1) % 100u,
             (unsigned)(d + 1) % 100u, (unsigned)(s / 3600) % 100u, (unsigned)(s / 60 % 60), (unsigned)(s % 60));
}

bool gsm_network_time(uint32_t *t)
{
    char l[48];
    uint32_t t0 = port_ms();
    do {
        if (query("AT+CCLK?", "+CCLK:", l, sizeof l, 2000) && cclk_parse(l, t))
            return true;
    } while (pause_ms(1000) && port_ms() - t0 < GSM_CLOCK_WAIT_MS);
    return false;
}

/* ---- SMS ---------------------------------------------------------------- */

bool gsm_send_sms(const char *number, const char *text)
{
    char c[40];

    for (int attempt = 0; attempt < 2 && session_ok(); attempt++) {
        snprintf(c, sizeof c, "AT+CMGS=\"%s\"", number);
        send_cmd(c);
        if (!prompt(10000)) {
            port_gsm_write("\x1B", 1);      /* leave text entry, if it is open */
            pause_ms(500);
            continue;
        }
        port_gsm_write(text, strlen(text));
        port_gsm_write("\x1A", 1);
        if (expect("+CMGS:", NULL, NULL, 0, 60000)) {
            expect("OK", NULL, NULL, 0, 2000);
            return true;                    /* never sent twice once accepted */
        }
    }
    return false;
}

int gsm_inbox(int *used)
{
    char l[48];
    int u = 0, total = 0;
    *used = 0;
    if (!query("AT+CPMS=\"SM\",\"SM\",\"SM\"", "+CPMS:", l, sizeof l, 5000) ||
        sscanf(l, "+CPMS: %d,%d", &u, &total) != 2)
        return 0;
    *used = u;
    return total;
}

/* copies the n-th "quoted" field of a line */
static bool quoted(const char *l, int n, char *out, size_t size)
{
    const char *p = l;
    for (;; n--) {
        p = strchr(p, '"');
        const char *e = p ? strchr(p + 1, '"') : NULL;
        if (!e)
            return false;
        if (n == 0) {
            size_t len = (size_t)(e - p - 1);
            if (len >= size)
                return false;
            memcpy(out, p + 1, len);
            out[len] = 0;
            return true;
        }
        p = e + 1;
    }
}

/* The sender decides what is in an SMS, line breaks included, so a message can
 * contain text that looks like module output. Only the first header after our
 * own command is believed, one message is read at a time, and whatever follows
 * its first line is thrown away. */
int gsm_read_sms(int slot, sms_t *m)
{
    char c[20], l[176];
    uint32_t t0;

    snprintf(c, sizeof c, "AT+CMGR=%d", slot);
    send_cmd(c);
    t0 = port_ms();
    do {
        if (read_line(l, sizeof l, t0, 5000) < 0)
            return -1;
        if (!strcmp(l, "OK"))
            return 0;                       /* empty slot */
        if (is_error(l))
            return -1;
    } while (!starts(l, "+CMGR:"));

    if (!quoted(l, 1, m->from, sizeof m->from))
        m->from[0] = 0;

    /* Text starts right after the header's line end; it may be empty. */
    size_t n = 0;
    for (;;) {
        int ch = getc_until(t0, 5000);
        if (ch < 0)
            return -1;
        if (ch == '\n')
            break;
        if (ch != '\r' && n < sizeof m->text - 1)
            m->text[n++] = (char)ch;
    }
    m->text[n] = 0;
    drain(200);
    return 1;
}

bool gsm_delete_sms(int slot)
{
    char c[20];
    snprintf(c, sizeof c, "AT+CMGD=%d", slot);
    return cmd(c, 5000);
}

/* ---- GPRS --------------------------------------------------------------- */

static bool tcp_open(const char *apn, const char *host, int port)
{
    char c[80], l[32];

    send_cmd("AT+CIPSHUT");
    expect("SHUT OK", NULL, NULL, 0, 10000);
    if (!cmd("AT+CGATT=1", 30000) || !cmd("AT+CIPHEAD=1", 1000))
        return false;
    snprintf(c, sizeof c, "AT+CSTT=\"%s\"", apn);
    if (!cmd(c, 2000) || !cmd("AT+CIICR", 40000))
        return false;
    send_cmd("AT+CIFSR");                   /* answers with the address, no OK */
    if (read_line(l, sizeof l, port_ms(), 3000) < 0 || is_error(l))
        return false;
    snprintf(c, sizeof c, "AT+CIPSTART=\"TCP\",\"%s\",\"%d\"", host, port);
    send_cmd(c);
    uint32_t t0 = port_ms();
    while (read_line(l, sizeof l, t0, 30000) >= 0) {
        if (starts(l, "CONNECT OK"))
            return true;
        if (starts(l, "CONNECT FAIL") || is_error(l))
            return false;
    }
    return false;
}

/* Collects "+IPD,<n>:<n bytes>" blocks. */
static bool tcp_receive(bool (*done)(const uint8_t *, size_t), uint32_t timeout)
{
    static const char tag[] = "+IPD,";
    uint8_t rx[32];
    size_t have = 0, matched = 0;
    uint32_t t0 = port_ms();
    int c;

    while ((c = getc_until(t0, timeout)) >= 0) {
        matched = c == tag[matched] ? matched + 1 : c == tag[0] ? 1 : 0;
        if (matched < sizeof tag - 1)
            continue;
        matched = 0;
        int len = 0;
        while ((c = getc_until(t0, timeout)) >= '0' && c <= '9' && len < 2000)
            len = len * 10 + (c - '0');
        if (c != ':')
            continue;
        while (len-- > 0) {
            if ((c = getc_until(t0, timeout)) < 0)
                return false;
            if (have < sizeof rx)
                rx[have++] = (uint8_t)c;
        }
        if (done(rx, have))
            return true;
    }
    return false;
}

bool gsm_tcp_exchange(const char *apn, const char *host, int port,
                      const uint8_t *tx, size_t txlen,
                      bool (*done)(const uint8_t *rx, size_t n))
{
    char c[24];
    bool ok = false;

    if (tcp_open(apn, host, port)) {
        snprintf(c, sizeof c, "AT+CIPSEND=%u", (unsigned)txlen);
        send_cmd(c);
        if (prompt(5000)) {
            port_gsm_write(tx, txlen);
            ok = expect("SEND OK", NULL, NULL, 0, 15000) && tcp_receive(done, 15000);
        }
    }
    send_cmd("AT+CIPSHUT");
    expect("SHUT OK", NULL, NULL, 0, 5000);
    return ok;
}
