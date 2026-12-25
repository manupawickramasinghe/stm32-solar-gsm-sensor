#ifndef SENSORS_H
#define SENSORS_H

#include "state.h"
#include <stdint.h>

/* Powers the sensor rail, reads the sensors whose DIP switch is on, powers it
 * off again. Channels that are off or failed come back as NO_VALUE. Also takes
 * the supercapacitor voltage. */
void sensors_read(uint8_t dips, bool gas_ready, int16_t value[CH_COUNT], uint16_t *store_mv);

/* pure conversions, tested on the PC */
bool    dht11_decode(const uint8_t d[5], int16_t *hum, int16_t *temp);
bool    ds18b20_decode(const uint8_t sp[9], int16_t *temp);
int16_t soil_percent(uint16_t raw);
int16_t gas_percent(uint16_t raw);

#endif
