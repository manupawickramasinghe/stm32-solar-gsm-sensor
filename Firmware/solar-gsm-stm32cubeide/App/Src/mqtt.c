/* Just enough MQTT 3.1.1 to publish one message and know that it arrived. */
#include "mqtt.h"
#include "app_config.h"
#include "gsm.h"
#include <stdio.h>
#include <string.h>

static size_t put_str(uint8_t *p, const char *s)
{
    size_t n = strlen(s);
    p[0] = (uint8_t)(n >> 8);
    p[1] = (uint8_t)n;
    memcpy(p + 2, s, n);
    return n + 2;
}

static size_t put_len(uint8_t *p, size_t len)
{
    size_t i = 0;
    do {
        p[i] = (uint8_t)(len % 128);
        len /= 128;
        if (len)
            p[i] |= 0x80;
        i++;
    } while (len);
    return i;
}

size_t mqtt_build(const char *client, const char *topic, const char *payload,
                  uint8_t *out, size_t size)
{
    size_t lc = 10 + 2 + strlen(client);
    size_t lp = 2 + strlen(topic) + 2 + strlen(payload);
    uint8_t *p = out;

    if (lc + lp + 8 > size)
        return 0;
    *p++ = 0x10;                                    /* CONNECT */
    p += put_len(p, lc);
    p += put_str(p, "MQTT");
    *p++ = 4;                                       /* version 3.1.1 */
    *p++ = 0x02;                                    /* clean session */
    *p++ = 0;
    *p++ = 60;                                      /* keep-alive, s */
    p += put_str(p, client);

    *p++ = 0x32;                                    /* PUBLISH, QoS 1 */
    p += put_len(p, lp);
    p += put_str(p, topic);
    *p++ = 0;
    *p++ = 1;                                       /* packet id */
    memcpy(p, payload, strlen(payload));
    p += strlen(payload);
    return (size_t)(p - out);
}

bool mqtt_acked(const uint8_t *rx, size_t n)
{
    static const uint8_t puback[] = {0x40, 0x02, 0x00, 0x01};
    return n >= 8 && rx[0] == 0x20 && rx[1] == 0x02 && rx[3] == 0x00 &&
           memcmp(rx + 4, puback, sizeof puback) == 0;
}

bool mqtt_publish(const char *customer_id, const char *json)
{
    static uint8_t pkt[420];
    char client[32], topic[48];

    snprintf(client, sizeof client, MQTT_CLIENT_PREFIX "%s", customer_id);
    snprintf(topic, sizeof topic, MQTT_TOPIC_PREFIX "%s", customer_id);
    size_t n = mqtt_build(client, topic, json, pkt, sizeof pkt);
    return n && gsm_tcp_exchange(MQTT_APN, MQTT_SERVER, MQTT_PORT, pkt, n, mqtt_acked);
}
