/**
 * app.c - what one wake-up does.
 *
 *   read the sensors -> add to the averages -> time for a report, and enough
 *   energy? -> GSM on, send, read commands, GSM off -> sleep
 */
#include "app.h"
#include "app_config.h"
#include "board.h"
#include "gsm.h"
#include "mqtt.h"
#include "port.h"
#include "report.h"
#include "sensors.h"
#include "settings.h"
#include "state.h"
#include <string.h>

static state_t    st;
static settings_t cfg;

/* After failures: 1, 2, 4 hours, then every 6 hours. */
static void session_failed(void)
{
    uint16_t wait = (uint16_t)(REPORT_EVERY_READS << (st.fails < 3 ? st.fails : 3));
    st.backoff = (uint8_t)(wait < GSM_BACKOFF_MAX_READS ? wait : GSM_BACKOFF_MAX_READS);
    if (st.fails < 15)
        st.fails++;
}

static bool any_phone(void)
{
    for (int i = 0; i < PHONE_COUNT; i++)
        if (cfg.phone[i][0])
            return true;
    return false;
}

static void handle_inbox(report_ctx_t *c)
{
    char out[SMS_MAX + 1];
    int handled = 0;

    /* A second look catches messages the network delivered in the meantime. */
    for (int pass = 0; pass < 2; pass++) {
        int used, slots = gsm_inbox(&used), seen = 0;
        for (int i = 1; i <= slots && seen < used && handled < GSM_MAX_COMMANDS; i++) {
            sms_t m;
            int r = gsm_read_sms(i, &m);
            if (r < 0 && gsm_status() != GSM_OK)
                return;
            if (r <= 0)
                continue;
            seen++;
            /* Deleted before it runs: if the power fails half way, a command is
             * lost rather than repeated at every wake-up. */
            if (!gsm_delete_sms(i))
                continue;
            command_t cmd = command_run(c, m.from, m.text, out, sizeof out);
            port_log("SMS %s\n", cmd.reply ? "command" : "ignored");
            if (!cmd.reply)
                continue;
            handled++;
            if (cmd.settings_changed)
                settings_save(&cfg);
            c->pairing = false;
            gsm_send_sms(m.from, out);
            if (cmd.mqtt_test) {
                char json[200];
                report_json_test(c, json, sizeof json);
                mqtt_publish(cfg.id, json);
            }
        }
        if (seen == 0)
            break;
    }
}

/* Returns true when the board got what it wanted from the network. */
static bool session(report_ctx_t *c, bool report_due)
{
    static char stamp[20], text[400];
    uint32_t now;
    bool ok = true;

    if (gsm_start() != GSM_OK)
        return false;

    if (gsm_network_time(&now)) {
        port_rtc_set(now);
        st.time_valid = true;
    }
    if (st.time_valid) {                    /* our own clock bridges a miss */
        time_format(port_rtc_get(), stamp);
        c->stamp = stamp;
    }

    if (report_due) {
        int wanted = 0, sent = 0;
        report_hourly(c, &st, text, SMS_MAX + 1);
        for (int i = 0; i < PHONE_COUNT; i++) {
            if (!cfg.phone[i][0])
                continue;
            wanted++;
            sent += gsm_send_sms(cfg.phone[i], text);
        }
        /* One delivered copy counts. Repeating the round for a single bad number
         * would bill the others twice. */
        ok = sent > 0 || wanted == 0;
        if (ok) {
            if (c->dips & (1 << DIP_MQTT)) {
                report_json(c, &st, text, sizeof text);
                port_log("MQTT %s\n", mqtt_publish(cfg.id, text) ? "ok" : "failed");
            }
            state_clear_averages(&st);
            state_save(&st);
        }
    }

    while (gsm_since_registered() < GSM_INBOX_SETTLE_MS && gsm_status() == GSM_OK)
        port_idle();
    handle_inbox(c);
    return ok;
}

sleep_plan_t app_run(wake_t why)
{
    report_ctx_t c = {.cfg = &cfg};
    bool remembered = state_load(&st);

    port_log("\nwake %d, %s\n", (int)why, remembered ? "state ok" : "fresh start");
    settings_load(&cfg);

    /* Still marked as in a session: the watchdog or a supply dip ended it. That
     * counts as a failure, or a weak supply would reset in circles until empty. */
    if (st.in_session) {
        st.in_session = false;
        session_failed();
    }
    state_save(&st);

    c.dips = port_dip_read();
    const bool ext5v = port_ext5v_present();
    const bool gas = (c.dips & (1 << DIP_GAS)) && ext5v;
    port_heater_power(gas);

    sensors_read(c.dips, gas && st.heater_warm, c.now, &c.store_mv);
    port_log("store %u mV, hum %d t %d ds %d soil %d gas %d\n", c.store_mv,
             c.now[CH_HUM], c.now[CH_DHT_T], c.now[CH_DS_T], c.now[CH_SOIL], c.now[CH_GAS]);

    /* Only timer rounds count, so that 12 rounds really are 60 minutes. */
    const bool low = c.store_mv < VSTORE_READ_LOW_MV;
    if (why == WAKE_TIMER) {
        for (int i = 0; i < CH_COUNT; i++)
            state_add(&st, i, c.now[i]);
        if (st.rounds < 255)
            st.rounds++;
        if (st.backoff)
            st.backoff--;
    }

    const uint8_t every = c.store_mv >= VSTORE_FULL_MV ? REPORT_EVERY_READS : REPORT_EVERY_READS_LOW;
    const bool due = st.rounds >= every && st.backoff == 0;
    const bool asked = why == WAKE_BUTTON;

    c.pairing = asked && !any_phone();

    if ((due || asked) && c.store_mv >= VSTORE_GSM_MIN_MV && (any_phone() || c.pairing)) {
        st.in_session = true;
        state_save(&st);                    /* survives a reset from here on */
        bool ok = session(&c, due);
        gsm_stop();
        st.in_session = false;
        if (ok) {
            st.fails = 0;
            st.backoff = 0;
        } else {
            session_failed();
        }
        port_log("session %s, status %d\n", ok ? "ok" : "failed", (int)gsm_status());
    }

    /* Below the low limit one round stands for six, so the times still add up. */
    if (low && why == WAKE_TIMER)
        st.rounds = (uint8_t)(st.rounds > 250 ? 255 : st.rounds + 5);

    st.heater_warm = gas;
    state_save(&st);
    return (sleep_plan_t){low ? READ_PERIOD_LOW_S : READ_PERIOD_S, gas};
}
