/* Logic tests on the PC. Every case runs the real App/ code against sim.c. */
#include "app_config.h"
#include "gsm.h"
#include "mqtt.h"
#include "port.h"
#include "report.h"
#include "sensors.h"
#include "settings.h"
#include "sim.h"
#include "state.h"
#include <stdio.h>
#include <string.h>

static int failed, checks;
#define CHECK(x) do { checks++; if (!(x)) { failed++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define STR(a, b) do { checks++; if (strcmp(a, b)) { failed++; printf("  FAIL %s:%d\n    got  '%s'\n    want '%s'\n", __FILE__, __LINE__, a, b); } } while (0)
#define OWNER "+94700000001"

static void rounds(int n) { while (n--) sim_wake(WAKE_TIMER); }
static int sent_to(const char *n) { int k = 0; for (int i = 0; i < S.nsent; i++) k += !strcmp(S.sent[i].to, n); return k; }

static void conversions(void)
{
    int16_t h, t;
    CHECK(dht11_decode((uint8_t[]){65, 0, 28, 5, 98}, &h, &t) && h == 650 && t == 285);
    CHECK(dht11_decode((uint8_t[]){40, 0, 3, 0x81, 0xAC}, &h, &t) && t == -31);
    CHECK(!dht11_decode((uint8_t[]){65, 0, 28, 5, 99}, &h, &t));
    CHECK(!dht11_decode((uint8_t[]){0, 0, 0, 0, 0}, &h, &t));
    CHECK(soil_percent(4095) == 0 && soil_percent(0) == 1000 && soil_percent(2048) == 499);
    CHECK(gas_percent(4095) == 1000 && gas_percent(0) == 0);

    uint32_t s; char b[20];
    CHECK(cclk_parse("+CCLK: \"26/12/25,13:24:05+22\"", &s) && s == 1798205045u);
    time_format(s, b); STR(b, "2026-12-25 13:24:05");
    CHECK(cclk_parse("+CCLK: \"28/02/29,23:59:59+22\"", &s)); time_format(s, b); STR(b, "2028-02-29 23:59:59");
    CHECK(!cclk_parse("+CCLK: \"04/01/01,00:00:12+00\"", &s));
    CHECK(!cclk_parse("+CCLK: \"27/02/29,10:00:00+22\"", &s));
    CHECK(!cclk_parse("+CCLK: \"26/12", &s));

    CHECK(phone_matches("+94712345678", "0712345678") && phone_matches("+94712345678", "+94712345678"));
    CHECK(!phone_matches("+94712345678", "+44712345678"));      /* same last digits, other country */
    CHECK(!phone_matches("", "") && !phone_matches("Dialog", "Dialog") && !phone_matches("345678", "+94712345678"));
    CHECK(phone_is_valid("+94712345678") && !phone_is_valid("+9471234\"5678") && !phone_is_valid("+"));
    CHECK(id_is_valid("FARM-01") && !id_is_valid("FARM 1") && !id_is_valid("1234567890") && !id_is_valid(""));
}

static void averages(void)
{
    state_t s, r;
    memset(&s, 0, sizeof s);
    CHECK(state_avg(&s, CH_DS_T) == NO_VALUE);
    state_add(&s, CH_DS_T, -100); state_add(&s, CH_DS_T, NO_VALUE); state_add(&s, CH_DS_T, -101);
    CHECK(s.n[CH_DS_T] == 2 && state_avg(&s, CH_DS_T) == -100);
    for (int i = 0; i < 500; i++) { state_add(&s, CH_DS_T, 1250); state_add(&s, CH_SOIL, 1000); state_add(&s, CH_HUM, 1000); }
    CHECK(state_avg(&s, CH_DS_T) == 1250 && state_avg(&s, CH_SOIL) == 1000);
    s.rounds = 200; s.backoff = 72; s.fails = 15; s.in_session = s.time_valid = s.heater_warm = true;
    state_save(&s);
    CHECK(state_load(&r) && !memcmp(&s, &r, sizeof s));
    port_bkp_write(3, port_bkp_read(3) ^ 0x10);
    CHECK(!state_load(&r) && r.rounds == 0);
}

static void hourly_report(void)
{
    sim_reset();
    sim_wake(WAKE_COLD);
    CHECK(S.sessions == 0);
    rounds(11);
    CHECK(S.sessions == 0 && S.nsent == 0);
    rounds(1);
    CHECK(S.sessions == 1 && S.nsent == 2 && sent_to("") == 0);
    CHECK(strstr(S.sent[0].text, " - ID:00000 60min Avg - DHT H:65.0% T:28.5C; DS18B20 T:27.8C; Soil:49.9%; ") != NULL);
    CHECK(!strncmp(S.sent[0].text, "2026-12-25 14:2", 15));
    printf("  \"%s\"\n", S.sent[0].text);
    CHECK(!S.gsm_on && !S.sens_on && S.back_powered == 0);
    CHECK(S.flash_writes == 0);                 /* the counter no longer wears the flash */
    rounds(12);
    CHECK(S.sessions == 2 && S.nsent == 4);
}

static void sensor_faults(void)
{
    sim_reset(); sim_wake(WAKE_COLD);
    S.dht_ok = false; rounds(6); S.dht_ok = true; rounds(6);
    CHECK(strstr(S.sent[0].text, "DHT H:65.0% T:28.5C"));       /* misses don't pull it down */
    S.dht_ok = false; S.ds_present = false; rounds(12);
    CHECK(strstr(S.sent[2].text, "DHT:ERR; DS18B20:ERR; Soil:49.9%"));
    S.dht_ok = true; S.dht_fail_reads = 1; S.dips = 1; rounds(1);
    CHECK(!S.sens_on);
    sim_reset(); S.dips = 0; sim_wake(WAKE_COLD); rounds(12);
    CHECK(strstr(S.sent[0].text, "No sensors enabled - Timestamp only"));
    CHECK(S.sensor_s == 0);
}

static void commands(void)
{
    sim_reset(); sim_wake(WAKE_COLD);
    sim_sms(1, OWNER, "status");
    sim_sms(2, OWNER, " NUMSETB +94711111111 ");
    sim_sms(5, "0700000001", "SetId farm-7");
    sim_sms(7, OWNER, "SENSOR");
    sim_wake(WAKE_BUTTON);
    CHECK(S.sessions == 1 && S.nsent == 4);
    CHECK(strstr(S.sent[0].text, "ID:00000 A:+94700000001 B:+94700000002 C: Sensors: DHT DS18B20 SOIL Supply:4."));
    CHECK(strstr(S.sent[1].text, "ID:00000 NUMSETB updated to +94711111111"));
    CHECK(strstr(S.sent[2].text, "ID:FARM-7 Customer ID updated to FARM-7") && !strcmp(S.sent[2].to, "0700000001"));
    CHECK(strstr(S.sent[3].text, "ID:FARM-7 Current: DHT H:65.0% T:28.5C; DS18B20 T:27.8C; Soil:49.9%"));
    CHECK(S.flash_writes == 2);
    for (int i = 1; i <= 10; i++) CHECK(!S.inbox[i].from[0]);
    sim_power_cycle(); sim_wake(WAKE_COLD); S.nsent = 0; rounds(12);
    CHECK(sent_to("+94711111111") == 1 && strstr(S.sent[0].text, "ID:FARM-7"));    /* kept over a power cut */

    S.nsent = 0; sim_sms(1, OWNER, "NUMSETA 12ab"); sim_sms(2, OWNER, "hello"); sim_sms(3, OWNER, "SETID TOO-LONG-ID");
    sim_sms(4, OWNER, "MQTT"); sim_sms(5, OWNER, "TEST"); sim_wake(WAKE_BUTTON);
    CHECK(S.nsent == 5 && strstr(S.sent[0].text, "not a phone number") && strstr(S.sent[1].text, "Invalid command"));
    CHECK(strstr(S.sent[2].text, "SETID: use") && strstr(S.sent[3].text, "MQTT disabled") && strstr(S.sent[4].text, "system working"));
}

static void strangers(void)
{
    settings_t s;
    sim_reset(); sim_wake(WAKE_COLD);
    sim_sms(1, "+94799999999", "NUMSETA +94799999999");
    sim_sms(2, "+94799999999", "STATUS");
    /* text that imitates the modem's own answer for a message from the owner */
    sim_sms(3, "+94799999999", "hi\r\n\r\nOK\r\n+CMGR: \"REC UNREAD\",\"" OWNER "\",\"\",\"26/12/25,13:00:00+22\"\r\nNUMSETA +94799999999");
    sim_sms(4, "Dialog", "TEST");
    sim_wake(WAKE_BUTTON);
    settings_load(&s);
    CHECK(S.nsent == 0);                        /* no answer, no cost */
    STR(s.phone[0], OWNER);
    for (int i = 1; i <= 4; i++) CHECK(!S.inbox[i].from[0]);    /* but the SIM is kept clear */
}

static void pairing(void)
{
    settings_t s = {.id = "00000"};
    sim_reset(); settings_save(&s); S.flash_writes = 0;     /* a board without numbers */
    sim_wake(WAKE_COLD);
    sim_sms(1, "+94777777777", "NUMSETA +94777777777");
    rounds(24); CHECK(S.sessions == 0);         /* not without the button */
    sim_sms(2, "+94799999999", "STATUS");
    sim_wake(WAKE_BUTTON); settings_load(&s);
    STR(s.phone[0], "+94777777777");
    CHECK(S.nsent == 1 && strstr(S.sent[0].text, "NUMSETA updated to +94777777777"));
    sim_sms(3, "+94799999999", "NUMSETA +94799999999");     /* taken from now on */
    sim_wake(WAKE_BUTTON); settings_load(&s);
    STR(s.phone[0], "+94777777777");
}

static void bad_network(void)
{
    sim_reset(); sim_wake(WAKE_COLD);
    S.reg_ms = UINT32_MAX; S.solar_w = 0.02;
    rounds(12); CHECK(S.sessions == 1 && S.nsent == 0 && !S.gsm_on);
    double t1 = S.gsm_s; CHECK(t1 < 75);
    rounds(11); CHECK(S.sessions == 1);         /* 1 h, then 2, 4 and 6 h apart */
    rounds(1);  CHECK(S.sessions == 2);
    rounds(23); CHECK(S.sessions == 2);
    rounds(1);  CHECK(S.sessions == 3);
    rounds(48); CHECK(S.sessions == 4);
    rounds(72); CHECK(S.sessions == 5);
    printf("  a day without network: %d tries, %.0f s of radio\n", S.sessions, S.gsm_s);
    S.reg_ms = 12000; rounds(72);
    printf("  then at %.2f V: %s\n", S.v, S.nsent ? S.sent[0].text : "nothing");
    CHECK(S.nsent >= 2 && strstr(S.sent[0].text, "1200min Avg"));     /* nothing was lost */

    sim_reset(); sim_wake(WAKE_COLD); S.sim_missing = true; rounds(12);
    CHECK(S.sessions == 1 && S.gsm_s < 25);
    sim_reset(); sim_wake(WAKE_COLD); S.modem_dead = true; rounds(12);
    CHECK(S.sessions == 1 && S.gsm_s < 15);
    sim_reset(); sim_wake(WAKE_COLD); S.denied = true; rounds(12);
    CHECK(S.gsm_s < 35);
    sim_reset(); sim_wake(WAKE_COLD); S.cms_errors = 1; rounds(12);
    CHECK(S.nsent == 2);                        /* one retry */
    sim_reset(); sim_wake(WAKE_COLD); S.cms_errors = 99; rounds(12);
    CHECK(S.nsent == 0); S.cms_errors = 0; rounds(12);
    CHECK(S.nsent == 2 && strstr(S.sent[0].text, "120min Avg"));
}

static void low_supply(void)
{
    sim_reset(); S.v = 3.75; sim_wake(WAKE_COLD);
    rounds(40); CHECK(S.sessions == 0);         /* too low for the radio */
    S.v = 4.0; rounds(1); CHECK(S.sessions == 1 && S.nsent == 2);
    S.v = 4.0; rounds(12); CHECK(S.sessions == 1);  /* medium: every 3 hours */
    S.v = 4.0; rounds(24); CHECK(S.sessions == 2);

    sim_reset(); sim_wake(WAKE_COLD); S.v = 3.85; S.gsm_w = 3.0; S.reg_ms = UINT32_MAX;
    S.dips = 7; S.v = 4.9; rounds(11); S.v = 4.21; S.farad = 5; S.gsm_w = 1.5;
    rounds(1); CHECK(S.sessions == 1 && S.v > 3.25 && S.v < 3.35);  /* cut at 3.3 V */
    int n = S.sessions; rounds(3); CHECK(S.sessions == n);

    sim_reset(); S.v = 3.4; sim_wake(WAKE_COLD);
    CHECK(sim_wake(WAKE_TIMER).seconds == READ_PERIOD_LOW_S);
    rounds(1); S.v = 4.5; CHECK(S.sessions == 0);
    sim_wake(WAKE_TIMER);                       /* 3 rounds: 2 of 30 min and one of 5 */
    CHECK(S.sessions == 1 && strstr(S.sent[0].text, "65min Avg"));
}

static void resets(void)
{
    sim_reset(); sim_wake(WAKE_COLD); rounds(11);
    S.hang_power = true; rounds(1);             /* watchdog in the middle of a session */
    CHECK(S.sessions == 1 && S.nsent == 0 && !S.gsm_on);
    rounds(11); CHECK(S.sessions == 1);         /* waits like after any failure */
    rounds(1);  CHECK(S.sessions == 2 && strstr(S.sent[0].text, "120min Avg"));
    sim_reset(); sim_wake(WAKE_COLD); rounds(5);
    sim_wake(WAKE_RESET); rounds(7);            /* a reset keeps the averages */
    CHECK(S.nsent == 2 && strstr(S.sent[0].text, "60min Avg"));
}

static void clock_source(void)
{
    sim_reset(); S.nitz = false; sim_wake(WAKE_COLD); rounds(12);
    CHECK(!strncmp(S.sent[0].text, "No TS - ID:", 11));
    S.nitz = true; rounds(12); S.nitz = false; S.nsent = 0; rounds(12);
    CHECK(!strncmp(S.sent[0].text, "2026-12-25 16:", 14));      /* our own clock carries on */
    printf("  own clock: %.19s\n", S.sent[0].text);
}

static void gas_heater(void)
{
    sim_reset(); S.dips = 0x08; sim_wake(WAKE_COLD);
    CHECK(!S.heat_on && !sim_wake(WAKE_TIMER).keep_heater);     /* never from the supercapacitor */
    rounds(11); CHECK(strstr(S.sent[0].text, "Gas:OFF"));
    S.ext5v = true;
    CHECK(sim_wake(WAKE_TIMER).keep_heater && S.heat_on);
    rounds(11); CHECK(strstr(S.sent[2].text, "Gas:24.4%"));
    S.ext5v = false; rounds(1); CHECK(!S.heat_on);
}

static void mqtt(void)
{
    uint8_t p[300];
    size_t n = mqtt_build("c", "t/1", "{}", p, sizeof p);
    static const uint8_t want[] = {0x10, 13, 0, 4, 'M', 'Q', 'T', 'T', 4, 2, 0, 60, 0, 1, 'c',
                                   0x32, 9, 0, 3, 't', '/', '1', 0, 1, '{', '}'};
    CHECK(n == sizeof want && !memcmp(p, want, n));
    CHECK(mqtt_build("c", "t", "too big for the buffer", p, 20) == 0);
    CHECK(mqtt_acked((uint8_t[]){0x20, 2, 0, 0, 0x40, 2, 0, 1}, 8) && !mqtt_acked((uint8_t[]){0x20, 2, 0, 5, 0x40, 2, 0, 1}, 8));

    sim_reset(); S.dips = 0x1F; sim_wake(WAKE_COLD); rounds(12);
    CHECK(S.nsent == 2 && S.ntcp > 100 && S.tcp[0] == 0x10);
    S.tcp[S.ntcp] = 0;
    const char *j = memchr(S.tcp, '{', S.ntcp);
    CHECK(j && strstr(j, "{\"customer_id\":\"00000\",\"timestamp\":\"2026-12-25 14:") == j);
    CHECK(j && strstr(j, "\"dht_humidity\":65.0,\"dht_temperature\":28.5,\"ds18b20_temperature\":27.8,\"soil_moisture\":49.9,\"reading_count\":12}"));
    sim_reset(); S.dips = 0x11; S.tcp_fail = true; sim_wake(WAKE_COLD); rounds(12);
    CHECK(S.nsent == 2 && !S.gsm_on);           /* a dead broker doesn't undo the SMS */
}

/* What the supercapacitor lives through, with estimated loads. */
static void night(const char *name, uint32_t reg_ms, double gsm_w)
{
    sim_reset(); S.reg_ms = reg_ms; S.gsm_w = gsm_w / 0.85; sim_wake(WAKE_COLD); S.v = 4.97; S.awake_s = 0;
    double lowest = 5;
    for (int h = 0; h < 14; h++) for (int i = 0; i < 12; i++) { if (S.v > VSTORE_READ_LOW_MV / 1000.0 || i % 6 == 0) sim_wake(WAKE_TIMER); if (S.v < lowest) lowest = S.v; }
    printf("  14 h without sun, %-13s %2d sessions, %.0f s each, ends at %.2f V\n", name, S.sessions, S.gsm_s / (S.sessions ? S.sessions : 1), S.v);
    CHECK(lowest > 3.2);
}

int main(void)
{
#define RUN(t) do { printf("%s\n", #t); t(); } while (0)
    RUN(conversions); RUN(averages); RUN(hourly_report); RUN(sensor_faults); RUN(commands); RUN(strangers); RUN(pairing);
    RUN(bad_network); RUN(low_supply); RUN(resets); RUN(clock_source); RUN(gas_heater); RUN(mqtt);
    printf("nights\n");
    night("good signal:", 12000, 0.32);
    night("weak signal:", 40000, 0.95);
    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
