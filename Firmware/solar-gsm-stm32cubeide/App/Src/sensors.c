#include "sensors.h"
#include "app_config.h"
#include "board.h"
#include "port.h"

bool dht11_decode(const uint8_t d[5], int16_t *hum, int16_t *temp)
{
    if ((uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4])
        return false;
    if (d[0] == 0 && d[2] == 0 && d[4] == 0)
        return false;                       /* data line stuck low */
    if (d[0] > 100)
        return false;
    int16_t t = (int16_t)(d[2] * 10 + (d[3] & 0x0F) % 10);
    *hum = (int16_t)(d[0] * 10 + (d[0] < 100 ? d[1] % 10 : 0));
    *temp = (d[3] & 0x80) ? (int16_t)-t : t;
    return true;
}

static uint8_t ow_crc8(const uint8_t *p, int n)
{
    uint8_t crc = 0;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (uint8_t)((crc & 1) ? (crc >> 1) ^ 0x8C : crc >> 1);
    }
    return crc;
}

bool ds18b20_decode(const uint8_t sp[9], int16_t *temp)
{
    if (ow_crc8(sp, 8) != sp[8] || (sp[4] & 0x1F) != 0x1F)
        return false;                       /* also rejects an all-zero read */
    int16_t raw = (int16_t)(sp[0] | (sp[1] << 8));
    if (raw == 0x0550)
        return false;                       /* 85.0 C = never converted */
    int32_t t = (int32_t)raw * 10;          /* 1/16 degree to tenths, rounded */
    *temp = (int16_t)((t + (t < 0 ? -8 : 8)) / 16);
    return true;
}

int16_t soil_percent(uint16_t raw)
{
    int32_t p = ((int32_t)raw - SOIL_RAW_DRY) * 1000 / (SOIL_RAW_WET - SOIL_RAW_DRY);
    return (int16_t)(p < 0 ? 0 : p > 1000 ? 1000 : p);
}

int16_t gas_percent(uint16_t raw)
{
    return (int16_t)((int32_t)raw * 1000 / 4095);  /* of the sensor's full 5 V swing */
}

static void wait_until(uint32_t t0, uint32_t ms)
{
    while (port_ms() - t0 < ms)
        port_idle();
}

void sensors_read(uint8_t dips, bool gas_ready, int16_t value[CH_COUNT], uint16_t *store_mv)
{
    const bool dht = dips & (1 << DIP_DHT), ds = dips & (1 << DIP_DS18B20);
    const bool soil = dips & (1 << DIP_SOIL), gas = (dips & (1 << DIP_GAS)) && gas_ready;
    bool converting = false;

    for (int i = 0; i < CH_COUNT; i++)
        value[i] = NO_VALUE;

    if (gas)                                /* MQ2 has its own 5 V supply */
        value[CH_GAS] = gas_percent(port_gas_raw());

    *store_mv = port_store_mv();
    if (!dht && !ds && !soil)
        return;

    port_sensor_power(true);
    uint32_t t0 = port_ms();
    wait_until(t0, SENS_RAIL_SETTLE_MS);

    /* Both slow sensors run in the same second. */
    if (ds && port_ow_reset()) {
        port_ow_write(0xCC);                /* skip ROM: one sensor on the bus */
        port_ow_write(0x44);                /* convert */
        converting = true;
    }
    uint32_t t_conv = port_ms();

    if (dht) {
        uint8_t d[5];
        for (int attempt = 0; attempt < 2; attempt++) {
            wait_until(t0, (uint32_t)(attempt + 1) * DHT_POWERUP_MS);
            if (port_dht_read(d) && dht11_decode(d, &value[CH_HUM], &value[CH_DHT_T]))
                break;
        }
    }
    if (converting) {
        uint8_t sp[9];
        wait_until(t_conv, DS18B20_CONVERT_MS);
        if (port_ow_reset()) {
            port_ow_write(0xCC);
            port_ow_write(0xBE);            /* read scratchpad */
            for (int i = 0; i < 9; i++)
                sp[i] = port_ow_read();
            ds18b20_decode(sp, &value[CH_DS_T]);
        }
    }
    if (soil) {
        wait_until(t0, 100);
        value[CH_SOIL] = soil_percent(port_soil_raw());
    }
    port_sensor_power(false);
}
