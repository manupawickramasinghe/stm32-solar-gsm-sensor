#include "report.h"
#include "app_config.h"
#include "port.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Appends; what does not fit is cut, never written past the end. */
static void add(char *out, size_t size, const char *fmt, ...)
{
    size_t n = strlen(out);
    va_list ap;
    va_start(ap, fmt);
    if (n < size)
        vsnprintf(out + n, size - n, fmt, ap);
    va_end(ap);
}

/* 285 -> "28.5" */
static const char *dec(int16_t v, char buf[8])
{
    int a = v < 0 ? -v : v;
    snprintf(buf, 8, "%s%d.%d", v < 0 ? "-" : "", a / 10 % 1000, a % 10);
    return buf;
}

static void begin(const report_ctx_t *c, char *out, size_t size)
{
    out[0] = 0;
    add(out, size, "%s - ID:%s", c->stamp ? c->stamp : "No TS", c->cfg->id);
}

/* the sensor part shared by the report and the SENSOR reply */
static void add_values(const report_ctx_t *c, const int16_t v[CH_COUNT], char *out, size_t size)
{
    char a[8], b[8];

    if (c->dips & (1 << DIP_DHT)) {
        if (v[CH_HUM] == NO_VALUE)
            add(out, size, "DHT:ERR; ");
        else
            add(out, size, "DHT H:%s%% T:%sC; ", dec(v[CH_HUM], a), dec(v[CH_DHT_T], b));
    }
    if (c->dips & (1 << DIP_DS18B20)) {
        if (v[CH_DS_T] == NO_VALUE)
            add(out, size, "DS18B20:ERR; ");
        else
            add(out, size, "DS18B20 T:%sC; ", dec(v[CH_DS_T], a));
    }
    if (c->dips & (1 << DIP_SOIL))
        add(out, size, "Soil:%s%%; ", v[CH_SOIL] == NO_VALUE ? "ERR" : dec(v[CH_SOIL], a));
    if (c->dips & (1 << DIP_GAS)) {
        if (v[CH_GAS] == NO_VALUE)          /* no outside 5 V, or still warming up */
            add(out, size, "Gas:OFF; ");
        else
            add(out, size, "Gas:%s%%; ", dec(v[CH_GAS], a));
    }
}

#define SENSOR_DIPS ((1 << DIP_DHT) | (1 << DIP_DS18B20) | (1 << DIP_SOIL) | (1 << DIP_GAS))

void report_hourly(const report_ctx_t *c, const state_t *s, char *out, size_t size)
{
    int16_t avg[CH_COUNT];

    begin(c, out, size);
    if (!(c->dips & SENSOR_DIPS)) {
        add(out, size, " No sensors enabled - Timestamp only");
        return;
    }
    for (int i = 0; i < CH_COUNT; i++)
        avg[i] = state_avg(s, i);
    add(out, size, " %umin Avg - ", (unsigned)s->rounds * (READ_PERIOD_S / 60));
    add_values(c, avg, out, size);
}

static void json_value(char *out, size_t size, const char *name, int16_t v)
{
    char a[8];
    if (v != NO_VALUE)
        add(out, size, "\"%s\":%s,", name, dec(v, a));
}

void report_json(const report_ctx_t *c, const state_t *s, char *out, size_t size)
{
    static const char *const name[CH_COUNT] = {
        "dht_humidity", "dht_temperature", "ds18b20_temperature", "soil_moisture", "gas_level"};

    out[0] = 0;
    add(out, size, "{\"customer_id\":\"%s\",\"timestamp\":\"%s\",", c->cfg->id,
        c->stamp ? c->stamp : "TS_ERR");
    for (int i = 0; i < CH_COUNT; i++)
        json_value(out, size, name[i], state_avg(s, i));
    add(out, size, "\"reading_count\":%u}", (unsigned)s->rounds);
}

void report_json_test(const report_ctx_t *c, char *out, size_t size)
{
    out[0] = 0;
    add(out, size, "{\"customer_id\":\"%s\",\"test\":\"manual_trigger\",\"timestamp\":\"%s\"}",
        c->cfg->id, c->stamp ? c->stamp : "TS_ERR");
}

/* ---- commands ----------------------------------------------------------- */

static void status_reply(const report_ctx_t *c, char *out, size_t size)
{
    static const char *const name[DIP_COUNT] = {" DHT", " DS18B20", " SOIL", " GAS", " MQTT"};

    add(out, size, " A:%s B:%s C:%s Sensors:", c->cfg->phone[0], c->cfg->phone[1], c->cfg->phone[2]);
    for (int i = 0; i < DIP_COUNT; i++)
        if (c->dips & (1 << i))
            add(out, size, "%s", name[i]);
    if (!(c->dips & ((1 << DIP_COUNT) - 1)))
        add(out, size, " NONE");
    add(out, size, " Supply:%u.%02uV", c->store_mv / 1000u, c->store_mv % 1000u / 10u);
}

command_t command_run(report_ctx_t *c, const char *from, const char *text, char *out, size_t size)
{
    command_t r = {false, false, false};
    char cmd[32], *arg;
    size_t n = 0;
    bool known = false;

    out[0] = 0;
    for (int i = 0; i < PHONE_COUNT; i++)
        known |= phone_matches(from, c->cfg->phone[i]);
    if (!known && !c->pairing)
        return r;

    /* trimmed, upper case */
    while (*text == ' ' || *text == '\t')
        text++;
    for (; n < sizeof cmd - 1 && text[n]; n++)
        cmd[n] = (char)(text[n] >= 'a' && text[n] <= 'z' ? text[n] - 32 : text[n]);
    bool too_long = text[n] != 0;
    while (n > 0 && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t'))
        n--;
    cmd[n] = 0;
    if (n == 0)
        return r;                           /* empty message, as before: no answer */

    if (!known && strncmp(cmd, "NUMSETA ", 8))
        return r;                           /* pairing allows nothing else */
    r.reply = true;
    arg = strchr(cmd, ' ');
    if (arg) {
        *arg++ = 0;
        while (*arg == ' ')
            arg++;
    }

    if (too_long) {
        begin(c, out, size);
        add(out, size, " Invalid command");
    } else if (arg && strlen(cmd) == 7 && !strncmp(cmd, "NUMSET", 6) && cmd[6] >= 'A' && cmd[6] <= 'C') {
        begin(c, out, size);
        if (phone_is_valid(arg)) {
            memset(c->cfg->phone[cmd[6] - 'A'], 0, PHONE_LEN);
            strcpy(c->cfg->phone[cmd[6] - 'A'], arg);   /* at most 16 characters */
            r.settings_changed = true;
            add(out, size, " %s updated to %s", cmd, arg);
        } else {
            add(out, size, " %s: not a phone number", cmd);
        }
    } else if (arg && !strcmp(cmd, "SETID")) {
        if (id_is_valid(arg)) {
            memset(c->cfg->id, 0, ID_LEN);
            strcpy(c->cfg->id, arg);
            r.settings_changed = true;
            begin(c, out, size);
            add(out, size, " Customer ID updated to %s", arg);
        } else {
            begin(c, out, size);
            add(out, size, " SETID: use 1 to 9 letters, digits, - or .");
        }
    } else if (!arg && !strcmp(cmd, "STATUS")) {
        begin(c, out, size);
        status_reply(c, out, size);
    } else if (!arg && !strcmp(cmd, "TEST")) {
        begin(c, out, size);
        add(out, size, " Test response - system working");
    } else if (!arg && !strcmp(cmd, "SENSOR")) {
        begin(c, out, size);
        add(out, size, " Current: ");
        if (c->dips & SENSOR_DIPS)
            add_values(c, c->now, out, size);
        else
            add(out, size, "No sensors enabled");
    } else if (!arg && !strcmp(cmd, "MQTT")) {
        begin(c, out, size);
        r.mqtt_test = c->dips & (1 << DIP_MQTT);
        add(out, size, "%s", r.mqtt_test ? " MQTT test publish initiated" : " MQTT disabled - check DIP switch");
    } else {
        begin(c, out, size);
        add(out, size, " Invalid command");
    }
    return r;
}
