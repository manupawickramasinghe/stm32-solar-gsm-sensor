/**
 * power.c - deepest sleep the STM32F103 has, with an RTC alarm to end it.
 *
 * Standby (about 3.4 uA with the RTC, ST datasheet) switches the core supply
 * off: RAM is lost, all pins float, and waking up is a reset. Stop mode would
 * keep them but takes about 15 uA and much more when hot.
 *
 * The watchdog can't be stopped once it runs, not even in Standby, and would
 * wake the board every few seconds. Only a reset ends it. So going to sleep is:
 * write the alarm, leave a note in a backup register, reset, and enter Standby
 * in power_early() before the watchdog is started again.
 */
#include "power.h"
#include "app_config.h"
#include "board.h"
#include "main.h"
#include "port.h"
#include "stm32f1xx_ll_iwdg.h"
#include "stm32f1xx_ll_rtc.h"

/* The note shares DR9 with state.c, which only uses the low 6 bits of it. It is
 * written after the state is saved and removed before the state is read. */
#define NOTE_REG            BKP->DR9
#define NOTE_SLEEP          0x8000u
#define NOTE_HEATER         0x4000u
#define NOTE_BUTTON         0x2000u
#define NOTE_MASK           0xE000u

#define AWAKE_MAX_MS        300000u     /* longer than any session may take */

static wake_t wake;
static bool   watchdog_on;

/* ---- RTC registers ------------------------------------------------------ */

static void rtc_wait_write(void)
{
    uint32_t n = 200000;
    while (!LL_RTC_IsActiveFlag_RTOF(RTC) && --n) {}
}

static void rtc_sync(void)
{
    uint32_t n = 200000;                    /* a dead crystal must not hang us */
    LL_RTC_ClearFlag_RS(RTC);
    while (!LL_RTC_IsActiveFlag_RS(RTC) && --n) {}
}

static void rtc_config(void (*set)(RTC_TypeDef *, uint32_t), uint32_t value)
{
    rtc_wait_write();
    LL_RTC_DisableWriteProtection(RTC);
    set(RTC, value);
    LL_RTC_EnableWriteProtection(RTC);
    rtc_wait_write();
}

static void set_prescaler(RTC_TypeDef *r, uint32_t v) { LL_RTC_SetAsynchPrescaler(r, v); }
static void set_counter(RTC_TypeDef *r, uint32_t v)   { LL_RTC_TIME_Set(r, v); }
static void set_alarm(RTC_TypeDef *r, uint32_t v)     { LL_RTC_ALARM_Set(r, v); }

uint32_t port_rtc_get(void)         { return LL_RTC_TIME_Get(RTC); }
void     port_rtc_set(uint32_t t)   { rtc_config(set_counter, t); }

static uint32_t rtc_div(void)
{
    uint32_t hi, lo;
    do {
        hi = RTC->DIVH;
        lo = RTC->DIVL;
    } while (hi != RTC->DIVH);
    return ((hi & 0xFu) << 16) | lo;
}

static void backup_unlock(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_BKP_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
}

/* ---- clock source ------------------------------------------------------- */

static void lsi_on(void)
{
    uint32_t n = 100000;
    __HAL_RCC_LSI_ENABLE();
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_LSIRDY) && --n) {}
}

static bool lse_ready(void)
{
    __HAL_RCC_LSE_CONFIG(RCC_LSE_ON);
    uint32_t t0 = HAL_GetTick();
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_LSERDY)) {
        if (HAL_GetTick() - t0 > 3000)
            return false;
        port_idle();
    }
    return true;
}

/* The internal oscillator can be anywhere from 30 to 60 kHz. Count it for 50 ms
 * against the main crystal and set the prescaler to match. */
static void lsi_calibrate(void)
{
    rtc_config(set_prescaler, 0xFFFFF);
    rtc_sync();
    port_delay(2);
    uint32_t a = rtc_div();
    uint32_t t0 = HAL_GetTick();
    while (HAL_GetTick() - t0 < 50)
        port_idle();
    uint32_t b = rtc_div();
    uint32_t hz = ((a - b) & 0xFFFFFu) * 20u;
    if (hz < 20000 || hz > 80000)
        hz = LSI_VALUE;
    rtc_config(set_prescaler, hz - 1);
}

void power_rtc_start(void)
{
    uint32_t src = RCC->BDCR & RCC_BDCR_RTCSEL;

    if (src == RCC_BDCR_RTCSEL_LSE && !lse_ready())
        src = 0;                            /* the crystal has stopped */
    if (src == RCC_BDCR_RTCSEL_LSI || src == RCC_BDCR_RTCSEL_LSE) {
        rtc_sync();
    } else {
        /* First power-up, or a lost crystal. The clock choice can only be
         * changed by clearing the whole backup domain. */
        __HAL_RCC_BACKUPRESET_FORCE();
        __HAL_RCC_BACKUPRESET_RELEASE();
        if (BOARD_HAS_LSE && lse_ready()) {
            __HAL_RCC_RTC_CONFIG(RCC_RTCCLKSOURCE_LSE);
            src = RCC_BDCR_RTCSEL_LSE;
        } else {
            __HAL_RCC_LSE_CONFIG(RCC_LSE_OFF);
            lsi_on();
            __HAL_RCC_RTC_CONFIG(RCC_RTCCLKSOURCE_LSI);
            src = RCC_BDCR_RTCSEL_LSI;
        }
        __HAL_RCC_RTC_ENABLE();
        rtc_sync();
        rtc_config(set_prescaler, LSE_VALUE - 1);
        rtc_config(set_counter, 0);
    }
    if (src == RCC_BDCR_RTCSEL_LSI)
        lsi_calibrate();
}

/* ---- sleeping ----------------------------------------------------------- */

static void enter_standby(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    /* A button that is still held would wake the board again at once. */
    if (HAL_GPIO_ReadPin(WAKE_BTN_GPIO_Port, WAKE_BTN_Pin) == GPIO_PIN_RESET)
        HAL_PWR_EnableWakeUpPin(PWR_WAKEUP_PIN1);
    else
        HAL_PWR_DisableWakeUpPin(PWR_WAKEUP_PIN1);
    __HAL_PWR_CLEAR_FLAG(PWR_FLAG_WU);
    HAL_PWR_EnterSTANDBYMode();
}

/* With outside 5 V the MQ2 heater stays on between readings, so the pin has to
 * keep its level: Stop instead of Standby. Waking up still ends in a reset, so
 * both ways continue the same. */
static void sleep_with_heater(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    g.Mode = GPIO_MODE_ANALOG;
    g.Pin = GPIO_PIN_All & ~(WAKE_BTN_Pin | GPIO_PIN_13 | GPIO_PIN_14);     /* SWD stays */
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = GPIO_PIN_All & ~GAS_EN_Pin;
    HAL_GPIO_Init(GPIOB, &g);
    port_heater_power(true);
    g.Pin = GAS_EN_Pin;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GAS_EN_GPIO_Port, &g);
    g.Pin = WAKE_BTN_Pin;
    g.Mode = GPIO_MODE_EVT_RISING;
    HAL_GPIO_Init(WAKE_BTN_GPIO_Port, &g);

    EXTI->RTSR |= EXTI_RTSR_TR17;           /* line 17 is the RTC alarm */
    EXTI->EMR |= EXTI_EMR_MR17;
    HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFE);
}

void power_early(void)
{
    backup_unlock();
    const uint32_t csr = RCC->CSR, note = NOTE_REG;
    NOTE_REG = note & ~NOTE_MASK;

    /* Every reset switches the internal oscillator off, and an RTC that runs
     * from it stops with it: it must be on again before going to sleep. */
    if ((RCC->BDCR & RCC_BDCR_RTCSEL) == RCC_BDCR_RTCSEL_LSI)
        lsi_on();

    if (note & NOTE_SLEEP) {
        SysTick->CTRL = 0;                  /* a pending tick would keep us awake */
        SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
        __HAL_RCC_CLEAR_RESET_FLAGS();
        rtc_sync();
        if (LL_RTC_IsActiveFlag_ALR(RTC) == 0) {
            if (note & NOTE_HEATER) {
                sleep_with_heater();
                rtc_sync();
                if (!LL_RTC_IsActiveFlag_ALR(RTC))
                    NOTE_REG |= NOTE_BUTTON;
            } else {
                enter_standby();            /* waking up is a reset */
            }
        }
        NVIC_SystemReset();
    }

    if (RCC->BDCR & RCC_BDCR_RTCEN)
        rtc_sync();
    if (csr & RCC_CSR_IWDGRSTF)
        wake = WAKE_WATCHDOG;
    else if ((RCC->BDCR & RCC_BDCR_RTCEN) == 0)
        wake = WAKE_COLD;
    else if (LL_RTC_IsActiveFlag_ALR(RTC))
        wake = WAKE_TIMER;
    else if ((note & NOTE_BUTTON) || __HAL_PWR_GET_FLAG(PWR_FLAG_SB))
        wake = WAKE_BUTTON;
    else
        wake = (csr & RCC_CSR_PORRSTF) ? WAKE_COLD : WAKE_RESET;

    LL_RTC_ClearFlag_ALR(RTC);
    __HAL_RCC_CLEAR_RESET_FLAGS();
    __HAL_PWR_CLEAR_FLAG(PWR_FLAG_SB);
    __HAL_PWR_CLEAR_FLAG(PWR_FLAG_WU);
}

wake_t power_wake_reason(void) { return wake; }

void power_sleep(sleep_plan_t plan)
{
    /* Counted from the last alarm, not from now, so rounds stay 5 minutes apart
     * however long this one took. HAL_GetTick() started with the wake-up. */
    uint32_t awake = (HAL_GetTick() + 500) / 1000;
    uint32_t left = awake + 5 < plan.seconds ? plan.seconds - awake : 5;

    rtc_config(set_alarm, port_rtc_get() + left);
    rtc_wait_write();
    LL_RTC_ClearFlag_ALR(RTC);
    rtc_wait_write();
    NOTE_REG |= NOTE_SLEEP | (plan.keep_heater ? NOTE_HEATER : 0u);
    NVIC_SystemReset();
    for (;;) {}
}

/* ---- watchdog ----------------------------------------------------------- */

void power_watchdog_start(void)
{
    LL_IWDG_Enable(IWDG);
    LL_IWDG_EnableWriteAccess(IWDG);
    LL_IWDG_SetPrescaler(IWDG, LL_IWDG_PRESCALER_256);
    LL_IWDG_SetReloadCounter(IWDG, 1250);   /* 8 s, 5 to 11 s with LSI spread */
    LL_IWDG_ReloadCounter(IWDG);
    watchdog_on = true;
}

void power_watchdog_feed(void)
{
    if (watchdog_on && HAL_GetTick() < AWAKE_MAX_MS)
        LL_IWDG_ReloadCounter(IWDG);
}
