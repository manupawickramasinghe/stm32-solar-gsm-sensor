/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file. Pin names come from the .ioc labels.
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f1xx_hal.h"

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);
void MX_USART2_UART_Init(void);

/* USER CODE BEGIN EFP */
extern ADC_HandleTypeDef hadc1;
extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;
/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LED_Pin GPIO_PIN_13
#define LED_GPIO_Port GPIOC
#define WAKE_BTN_Pin GPIO_PIN_0
#define WAKE_BTN_GPIO_Port GPIOA
#define SOIL_ADC_Pin GPIO_PIN_1
#define SOIL_ADC_GPIO_Port GPIOA
#define GSM_TX_Pin GPIO_PIN_2
#define GSM_TX_GPIO_Port GPIOA
#define GSM_RX_Pin GPIO_PIN_3
#define GSM_RX_GPIO_Port GPIOA
#define GAS_ADC_Pin GPIO_PIN_4
#define GAS_ADC_GPIO_Port GPIOA
#define VCAP_ADC_Pin GPIO_PIN_5
#define VCAP_ADC_GPIO_Port GPIOA
#define SOLAR_ADC_Pin GPIO_PIN_6
#define SOLAR_ADC_GPIO_Port GPIOA
#define DS18B20_Pin GPIO_PIN_0
#define DS18B20_GPIO_Port GPIOB
#define DHT11_Pin GPIO_PIN_1
#define DHT11_GPIO_Port GPIOB
#define DIP1_DHT_Pin GPIO_PIN_12
#define DIP1_DHT_GPIO_Port GPIOB
#define DIP2_DS18B20_Pin GPIO_PIN_13
#define DIP2_DS18B20_GPIO_Port GPIOB
#define DIP3_SOIL_Pin GPIO_PIN_14
#define DIP3_SOIL_GPIO_Port GPIOB
#define DIP4_GAS_Pin GPIO_PIN_15
#define DIP4_GAS_GPIO_Port GPIOB
#define DIP5_MQTT_Pin GPIO_PIN_8
#define DIP5_MQTT_GPIO_Port GPIOA
#define SENS_EN_Pin GPIO_PIN_3
#define SENS_EN_GPIO_Port GPIOB
#define GSM_EN_Pin GPIO_PIN_5
#define GSM_EN_GPIO_Port GPIOB
#define PWRKEY_EN_Pin GPIO_PIN_6
#define PWRKEY_EN_GPIO_Port GPIOB
#define GAS_EN_Pin GPIO_PIN_7
#define GAS_EN_GPIO_Port GPIOB
#define EXT5V_OK_Pin GPIO_PIN_8
#define EXT5V_OK_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
