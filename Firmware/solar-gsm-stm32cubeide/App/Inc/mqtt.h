#ifndef MQTT_H
#define MQTT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* CONNECT + PUBLISH (QoS 1) in one block; returns its length, 0 if too big */
size_t mqtt_build(const char *client, const char *topic, const char *payload,
                  uint8_t *out, size_t size);
/* true once both CONNACK (accepted) and PUBACK are in rx */
bool   mqtt_acked(const uint8_t *rx, size_t n);

bool   mqtt_publish(const char *customer_id, const char *json);

#endif
