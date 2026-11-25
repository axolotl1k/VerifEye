/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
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
#include "stm32f7xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LED_PASS_Pin GPIO_PIN_0
#define LED_PASS_GPIO_Port GPIOF
#define LED_BUSY_Pin GPIO_PIN_1
#define LED_BUSY_GPIO_Port GPIOF
#define LED_ALARM_Pin GPIO_PIN_2
#define LED_ALARM_GPIO_Port GPIOF
#define ADC_TRACE_Pin GPIO_PIN_12
#define ADC_TRACE_GPIO_Port GPIOF
#define BTN_TRIG_Pin GPIO_PIN_13
#define BTN_TRIG_GPIO_Port GPIOF
#define BTN_TRIG_EXTI_IRQn EXTI15_10_IRQn
#define BTN_MODE_Pin GPIO_PIN_14
#define BTN_MODE_GPIO_Port GPIOF
#define BTN_MODE_EXTI_IRQn EXTI15_10_IRQn
#define FLASH_CS_Pin GPIO_PIN_12
#define FLASH_CS_GPIO_Port GPIOB
#define LED_WHITE_Pin GPIO_PIN_12
#define LED_WHITE_GPIO_Port GPIOD
#define CAM_RESET_Pin GPIO_PIN_10
#define CAM_RESET_GPIO_Port GPIOC
#define CAM_PWDN_Pin GPIO_PIN_11
#define CAM_PWDN_GPIO_Port GPIOC
#define SERVO_PWM_Pin GPIO_PIN_4
#define SERVO_PWM_GPIO_Port GPIOB
#define MOTOR_EN_Pin GPIO_PIN_2
#define MOTOR_EN_GPIO_Port GPIOG

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
