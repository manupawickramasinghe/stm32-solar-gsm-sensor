/**
 * port_stm32.c - port.h on the STM32F103 (sleep and RTC are in power.c).
 */
/* The one-wire timing below needs optimised code, also in the Debug build. */
#pragma GCC optimize("Os")

#include "port.h"
#include "app_config.h"
#include "board.h"
#include "main.h"
#include "port_stm32.h"
#include "power.h"
#include <stdarg.h>
#include <stdio.h>

/* ---- time --------------------------------------------------------------- */

uint32_t port_ms(void) { return HAL_GetTick(); }

void port_idle(void)
{
    power_watchdog_feed();
    __WFI();                                /* SysTick or a UART byte wakes it */
}

void port_delay(uint32_t ms)
{
    uint32_t t0 = HAL_GetTick();
    while (HAL_GetTick() - t0 <= ms)
        port_idle();
}

void port_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;     /* cycle counter */
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static inline uint32_t cycles(void) { return DWT->CYCCNT; }

static inline void delay_us(uint32_t us)
{
    uint32_t t0 = cycles(), n = us * (SystemCoreClock / 1000000u);
    while (cycles() - t0 < n) {}
}

/* ---- pins --------------------------------------------------------------- */

static void pin_mode(GPIO_TypeDef *port, uint32_t pin, uint32_t mode, uint32_t pull)
{
    GPIO_InitTypeDef g = {.Pin = pin, .Mode = mode, .Pull = pull, .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(port, &g);
}

static void pin_switch(GPIO_TypeDef *port, uint32_t pin, bool on, int on_level)
{
    HAL_GPIO_WritePin(port, (uint16_t)pin, (on == (on_level != 0)) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* An unpowered chip can be fed through its signal pins, so those are parked as
 * analog inputs (no drive, no pull) whenever its supply is off. */
void port_sensor_power(bool on)
{
    if (on) {
        pin_switch(SENS_EN_GPIO_Port, SENS_EN_Pin, true, SENS_EN_ON_LEVEL);
        HAL_GPIO_WritePin(GPIOB, DS18B20_Pin | DHT11_Pin, GPIO_PIN_SET);
        pin_mode(GPIOB, DS18B20_Pin | DHT11_Pin, GPIO_MODE_OUTPUT_OD, GPIO_NOPULL);
    } else {
        pin_mode(GPIOB, DS18B20_Pin | DHT11_Pin, GPIO_MODE_ANALOG, GPIO_NOPULL);
        pin_switch(SENS_EN_GPIO_Port, SENS_EN_Pin, false, SENS_EN_ON_LEVEL);
    }
}

void port_heater_power(bool on)
{
    pin_switch(GAS_EN_GPIO_Port, GAS_EN_Pin, on, HEAT_EN_ON_LEVEL);
}

void port_gsm_pwrkey(bool pressed)
{
    pin_switch(PWRKEY_EN_GPIO_Port, PWRKEY_EN_Pin, pressed, PWRKEY_ON_LEVEL);
}

bool port_ext5v_present(void)
{
    return BOARD_HAS_EXT5V_SENSE &&
           HAL_GPIO_ReadPin(EXT5V_OK_GPIO_Port, EXT5V_OK_Pin) == GPIO_PIN_SET;
}

uint8_t port_dip_read(void)
{
    static const struct { GPIO_TypeDef *port; uint16_t pin; } dip[DIP_COUNT] = {
        {DIP1_DHT_GPIO_Port, DIP1_DHT_Pin},
        {DIP2_DS18B20_GPIO_Port, DIP2_DS18B20_Pin},
        {DIP3_SOIL_GPIO_Port, DIP3_SOIL_Pin},
        {DIP4_GAS_GPIO_Port, DIP4_GAS_Pin},
        {DIP5_MQTT_GPIO_Port, DIP5_MQTT_Pin},
    };
    uint8_t v = 0;

    /* Pull-ups only for the moment of reading: a closed switch costs 80 uA. */
    for (int i = 0; i < DIP_COUNT; i++)
        pin_mode(dip[i].port, dip[i].pin, GPIO_MODE_INPUT, GPIO_PULLUP);
    port_delay(1);
    for (int i = 0; i < DIP_COUNT; i++) {
        if (HAL_GPIO_ReadPin(dip[i].port, dip[i].pin) == GPIO_PIN_RESET)
            v |= (uint8_t)(1 << i);
        pin_mode(dip[i].port, dip[i].pin, GPIO_MODE_ANALOG, GPIO_NOPULL);
    }
    return v;
}

/* ---- ADC ---------------------------------------------------------------- */

static uint16_t adc_read(uint32_t channel)
{
    static bool calibrated;
    ADC_ChannelConfTypeDef ch = {
        .Channel = channel, .Rank = ADC_REGULAR_RANK_1, .SamplingTime = ADC_SAMPLETIME_239CYCLES_5};
    uint32_t sum = 0;

    if (!calibrated)
        calibrated = HAL_ADCEx_Calibration_Start(&hadc1) == HAL_OK;
    HAL_ADC_ConfigChannel(&hadc1, &ch);
    for (int i = 0; i < 16; i++) {
        HAL_ADC_Start(&hadc1);
        HAL_ADC_PollForConversion(&hadc1, 10);
        sum += HAL_ADC_GetValue(&hadc1);
    }
    HAL_ADC_Stop(&hadc1);                   /* converter off again */
    return (uint16_t)((sum + 8) / 16);
}

uint16_t port_soil_raw(void) { return adc_read(SOIL_ADC_CHANNEL); }
uint16_t port_gas_raw(void)  { return adc_read(GAS_ADC_CHANNEL); }

uint16_t port_store_mv(void)
{
    return (uint16_t)((uint32_t)adc_read(VSTORE_ADC_CHANNEL) * VDDA_MV / 4095u * VSTORE_DIV_NUM / VSTORE_DIV_DEN);
}

/* ---- DHT11 -------------------------------------------------------------- */

/* waits while the line has `level`; returns how long, or 0 after max us */
static uint32_t dht_pulse(uint32_t level, uint32_t max)
{
    uint32_t t0 = cycles(), n = max * (SystemCoreClock / 1000000u), t;
    do {
        t = cycles() - t0;
        if (t > n)
            return 0;
    } while (((DHT11_GPIO_Port->IDR & DHT11_Pin) != 0) == level);
    return t / (SystemCoreClock / 1000000u) + 1;
}

bool port_dht_read(uint8_t data[5])
{
    bool ok = false;

    for (int i = 0; i < 5; i++)
        data[i] = 0;
    DHT11_GPIO_Port->BRR = DHT11_Pin;
    port_delay(20);                         /* start signal: at least 18 ms low */
    __disable_irq();
    DHT11_GPIO_Port->BSRR = DHT11_Pin;
    if (dht_pulse(1, 100) && dht_pulse(0, 120) && dht_pulse(1, 120)) {
        ok = true;
        for (int i = 0; i < 40 && ok; i++) {
            uint32_t high = 0;
            ok = dht_pulse(0, 90) && (high = dht_pulse(1, 110)) != 0;
            data[i / 8] = (uint8_t)((data[i / 8] << 1) | (high > 48));  /* 27 or 70 us */
        }
    }
    __enable_irq();
    return ok;
}

/* ---- 1-Wire ------------------------------------------------------------- */

#define OW_LOW()        (DS18B20_GPIO_Port->BRR = DS18B20_Pin)
#define OW_RELEASE()    (DS18B20_GPIO_Port->BSRR = DS18B20_Pin)
#define OW_READ()       ((DS18B20_GPIO_Port->IDR & DS18B20_Pin) != 0)

bool port_ow_reset(void)
{
    OW_LOW();
    delay_us(500);
    __disable_irq();
    OW_RELEASE();
    delay_us(70);
    bool present = !OW_READ();
    __enable_irq();
    delay_us(430);
    return present && OW_READ();            /* still low = shorted line */
}

/* One time slot. Times count from the falling edge: the sensor holds its answer
 * for only 15 us, so the pin is sampled at 9 us. */
static bool ow_bit(bool bit)
{
    const uint32_t us = SystemCoreClock / 1000000u;

    __disable_irq();
    uint32_t t0 = cycles();
    OW_LOW();
    while (cycles() - t0 < 2 * us) {}
    if (bit)
        OW_RELEASE();
    while (cycles() - t0 < 9 * us) {}
    bool in = OW_READ();
    while (cycles() - t0 < 65 * us) {}
    OW_RELEASE();
    __enable_irq();
    delay_us(5);
    return in;
}

void port_ow_write(uint8_t byte)
{
    for (int i = 0; i < 8; i++)
        ow_bit((byte >> i) & 1);
}

uint8_t port_ow_read(void)
{
    uint8_t v = 0;
    for (int i = 0; i < 8; i++)
        v |= (uint8_t)(ow_bit(true) << i);
    return v;
}

/* ---- GSM UART ----------------------------------------------------------- */

static volatile uint8_t  rx[512];
static volatile uint16_t rx_head, rx_tail;

void port_gsm_uart_irq(void)
{
    if (USART2->SR & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART2->DR;    /* reading SR then DR clears both */
        uint16_t next = (uint16_t)((rx_head + 1) % sizeof rx);
        if (next != rx_tail) {
            rx[rx_head] = c;
            rx_head = next;
        }
    }
}

void port_gsm_power(bool on)
{
    if (on) {
        pin_switch(GSM_EN_GPIO_Port, GSM_EN_Pin, true, GSM_EN_ON_LEVEL);
        rx_head = rx_tail = 0;
        MX_USART2_UART_Init();
        SET_BIT(USART2->CR1, USART_CR1_RXNEIE);
    } else {
        HAL_UART_DeInit(&huart2);
        pin_mode(GPIOA, GSM_TX_Pin | GSM_RX_Pin, GPIO_MODE_ANALOG, GPIO_NOPULL);
        port_gsm_pwrkey(false);
        pin_switch(GSM_EN_GPIO_Port, GSM_EN_Pin, false, GSM_EN_ON_LEVEL);
    }
}

int port_gsm_getc(void)
{
    if (rx_tail == rx_head)
        return -1;
    int c = rx[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1) % sizeof rx);
    return c;
}

void port_gsm_write(const void *data, size_t len)
{
    HAL_UART_Transmit(&huart2, data, (uint16_t)len, 2000);
}

/* ---- backup registers --------------------------------------------------- */

uint16_t port_bkp_read(int i)              { return (uint16_t)(&BKP->DR1)[i]; }
void     port_bkp_write(int i, uint16_t v) { (&BKP->DR1)[i] = v; }

/* ---- settings in flash: the last two 1 KB pages ------------------------- */

#define CFG_ADDR(page) (0x0800F800u + (uint32_t)(page) * FLASH_PAGE_SIZE)

const void *port_cfg_page(int page) { return (const void *)CFG_ADDR(page); }

bool port_cfg_write(int page, const void *data, size_t len)
{
    FLASH_EraseInitTypeDef e = {
        .TypeErase = FLASH_TYPEERASE_PAGES, .PageAddress = CFG_ADDR(page), .NbPages = 1};
    uint32_t bad;
    const uint32_t *w = data;
    bool ok;

    HAL_FLASH_Unlock();
    ok = HAL_FLASHEx_Erase(&e, &bad) == HAL_OK;
    for (size_t i = 0; ok && i < len / 4; i++)
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, CFG_ADDR(page) + 4 * i, w[i]) == HAL_OK;
    HAL_FLASH_Lock();
    return ok;
}

/* ---- log ---------------------------------------------------------------- */

void port_log(const char *fmt, ...)
{
#if LOG_ENABLE
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof b - 1)
        n = sizeof b - 1;
    HAL_UART_Transmit(&huart1, (uint8_t *)b, (uint16_t)n, 100);
#else
    (void)fmt;
#endif
}
