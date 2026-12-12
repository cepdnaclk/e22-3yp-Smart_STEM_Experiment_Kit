/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body (DHT22 + HX711 + BH1750 + HC-SR04 + MPU6050)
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
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define HX711_DT_PORT     GPIOA
#define HX711_DT_PIN      GPIO_PIN_4
#define HX711_SCK_PORT    GPIOA
#define HX711_SCK_PIN     GPIO_PIN_5

#define BH1750_ADDR       (0x23 << 1) // 0x46 when ADDR pin is tied to GND
#define MPU6050_ADDR      (0x68 << 1) // 0xD0 when AD0 pin is tied to GND

#define HCSR04_TRIG_PORT  GPIOB
#define HCSR04_TRIG_PIN   GPIO_PIN_0
#define HCSR04_ECHO_PORT  GPIOB
#define HCSR04_ECHO_PIN   GPIO_PIN_1
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

TIM_HandleTypeDef htim2;

UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
int32_t hx711_offset = 0;
float counts_per_newton = 42800.0f; // Update with (Delta / Known_Force_N) after calibration
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_TIM2_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
void delay_us(uint16_t us) {
    __HAL_TIM_SET_COUNTER(&htim2, 0);
    while (__HAL_TIM_GET_COUNTER(&htim2) < us);
}

/* --- DHT22 Temperature & Humidity Driver (PA1) --- */
void DHT22_SetPinOutput(void) {
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Pin = GPIO_PIN_1;
    GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
}

void DHT22_SetPinInput(void) {
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Pin = GPIO_PIN_1;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
}

uint8_t DHT22_Read(float *temp, float *hum) {
    uint8_t data[5] = {0};
    uint32_t timeout;

    DHT22_SetPinOutput();
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, GPIO_PIN_RESET);
    HAL_Delay(2);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, GPIO_PIN_SET);
    delay_us(30);
    DHT22_SetPinInput();

    timeout = 0;
    while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_SET) {
        if (++timeout > 100) return 0;
        delay_us(1);
    }
    timeout = 0;
    while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_RESET) {
        if (++timeout > 100) return 0;
        delay_us(1);
    }
    timeout = 0;
    while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_SET) {
        if (++timeout > 100) return 0;
        delay_us(1);
    }

    for (int i = 0; i < 40; i++) {
        timeout = 0;
        while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_RESET) {
            if (++timeout > 100) return 0;
            delay_us(1);
        }
        delay_us(40);
        if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_SET) {
            data[i / 8] |= (1 << (7 - (i % 8)));
            timeout = 0;
            while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) == GPIO_PIN_SET) {
                if (++timeout > 100) return 0;
                delay_us(1);
            }
        }
    }

    if ((uint8_t)(data[0] + data[1] + data[2] + data[3]) != data[4]) return 0;

    *hum = ((data[0] << 8) | data[1]) * 0.1f;
    int16_t raw_temp = ((data[2] & 0x7F) << 8) | data[3];
    *temp = (data[2] & 0x80) ? (-raw_temp * 0.1f) : (raw_temp * 0.1f);
    return 1;
}

/* --- HX711 Load Cell Driver (PA4=DT, PA5=SCK) --- */
uint8_t HX711_IsReady(void) {
    return (HAL_GPIO_ReadPin(HX711_DT_PORT, HX711_DT_PIN) == GPIO_PIN_RESET);
}

int32_t HX711_ReadRaw(void) {
    uint32_t timeout = 500000;
    while (!HX711_IsReady()) {
        if (--timeout == 0) return 0x7FFFFFFF;
    }

    uint32_t count = 0;
    __disable_irq();
    for (uint8_t i = 0; i < 24; i++) {
        HAL_GPIO_WritePin(HX711_SCK_PORT, HX711_SCK_PIN, GPIO_PIN_SET);
        delay_us(1);
        count = count << 1;
        HAL_GPIO_WritePin(HX711_SCK_PORT, HX711_SCK_PIN, GPIO_PIN_RESET);
        delay_us(1);
        if (HAL_GPIO_ReadPin(HX711_DT_PORT, HX711_DT_PIN) == GPIO_PIN_SET) {
            count++;
        }
    }
    // 25th pulse selects Channel A, Gain = 128
    HAL_GPIO_WritePin(HX711_SCK_PORT, HX711_SCK_PIN, GPIO_PIN_SET);
    delay_us(1);
    HAL_GPIO_WritePin(HX711_SCK_PORT, HX711_SCK_PIN, GPIO_PIN_RESET);
    delay_us(1);
    __enable_irq();

    if (count & 0x800000) {
        count |= 0xFF000000;
    }
    return (int32_t)count;
}

void HX711_Tare(uint8_t samples) {
    HX711_ReadRaw(); // Discard unstable first reading after power-up
    int64_t sum = 0;
    uint8_t valid = 0;
    for (uint8_t i = 0; i < samples; i++) {
        int32_t val = HX711_ReadRaw();
        if (val != 0x7FFFFFFF) {
            sum += val;
            valid++;
        }
        HAL_Delay(100);
    }
    if (valid > 0) {
        hx711_offset = (int32_t)(sum / valid);
    }
}

int32_t HX711_GetDelta(uint8_t samples) {
    int64_t sum = 0;
    uint8_t valid = 0;
    for (uint8_t i = 0; i < samples; i++) {
        int32_t val = HX711_ReadRaw();
        if (val != 0x7FFFFFFF) {
            sum += val;
            valid++;
        }
    }
    if (valid == 0) return 0;
    return (int32_t)(sum / valid) - hx711_offset;
}

/* --- BH1750 Light Sensor Driver (I2C1: PB6=SCL, PB7=SDA) --- */
uint8_t BH1750_Init(void) {
    uint8_t power_on = 0x01;
    uint8_t cont_high_res = 0x10;
    if (HAL_I2C_Master_Transmit(&hi2c1, BH1750_ADDR, &power_on, 1, 100) != HAL_OK) return 0;
    HAL_Delay(10);
    if (HAL_I2C_Master_Transmit(&hi2c1, BH1750_ADDR, &cont_high_res, 1, 100) != HAL_OK) return 0;
    HAL_Delay(180);
    return 1;
}

float BH1750_ReadLux(void) {
    uint8_t buf[2] = {0};
    if (HAL_I2C_Master_Receive(&hi2c1, BH1750_ADDR, buf, 2, 100) != HAL_OK) {
        return -1.0f;
    }
    uint16_t raw = ((uint16_t)buf[0] << 8) | buf[1];
    return (float)raw / 1.2f;
}

/* --- HC-SR04 Ultrasonic Distance Driver (PB0=Trig, PB1=Echo) --- */
float HCSR04_ReadDistanceCm(void) {
    // 1. Send 10 us HIGH trigger pulse
    HAL_GPIO_WritePin(HCSR04_TRIG_PORT, HCSR04_TRIG_PIN, GPIO_PIN_RESET);
    delay_us(2);
    HAL_GPIO_WritePin(HCSR04_TRIG_PORT, HCSR04_TRIG_PIN, GPIO_PIN_SET);
    delay_us(10);
    HAL_GPIO_WritePin(HCSR04_TRIG_PORT, HCSR04_TRIG_PIN, GPIO_PIN_RESET);

    // 2. Wait for Echo pin to go HIGH (timeout ~30 ms)
    uint32_t wait_start = __HAL_TIM_GET_COUNTER(&htim2);
    while (HAL_GPIO_ReadPin(HCSR04_ECHO_PORT, HCSR04_ECHO_PIN) == GPIO_PIN_RESET) {
        if ((uint32_t)(__HAL_TIM_GET_COUNTER(&htim2) - wait_start) > 30000) {
            return -1.0f;
        }
    }

    // 3. Measure Echo HIGH duration in microseconds
    uint32_t echo_start = __HAL_TIM_GET_COUNTER(&htim2);
    while (HAL_GPIO_ReadPin(HCSR04_ECHO_PORT, HCSR04_ECHO_PIN) == GPIO_PIN_SET) {
        if ((uint32_t)(__HAL_TIM_GET_COUNTER(&htim2) - echo_start) > 30000) {
            return -1.0f;
        }
    }
    uint32_t pulse_us = (uint32_t)(__HAL_TIM_GET_COUNTER(&htim2) - echo_start);

    // Speed of sound = 0.0343 cm/us (divide by 2 for round-trip)
    return ((float)pulse_us * 0.0343f) / 2.0f;
}

/* --- MPU-6050 6-Axis IMU Driver (Shared I2C1: PB6=SCL, PB7=SDA) --- */
uint8_t MPU6050_Init(void) {
    uint8_t who_am_i = 0;
    if (HAL_I2C_Mem_Read(&hi2c1, MPU6050_ADDR, 0x75, 1, &who_am_i, 1, 100) != HAL_OK) {
        return 0;
    }
    if (who_am_i != 0x68) return 0;

    uint8_t wake = 0x00; // Clear sleep bit in PWR_MGMT_1 (0x6B)
    if (HAL_I2C_Mem_Write(&hi2c1, MPU6050_ADDR, 0x6B, 1, &wake, 1, 100) != HAL_OK) {
        return 0;
    }
    return 1;
}

uint8_t MPU6050_ReadAccel(float *ax, float *ay, float *az) {
    uint8_t buf[6] = {0};
    if (HAL_I2C_Mem_Read(&hi2c1, MPU6050_ADDR, 0x3B, 1, buf, 6, 100) != HAL_OK) {
        return 0;
    }
    int16_t raw_ax = (int16_t)((buf[0] << 8) | buf[1]);
    int16_t raw_ay = (int16_t)((buf[2] << 8) | buf[3]);
    int16_t raw_az = (int16_t)((buf[4] << 8) | buf[5]);

    *ax = (float)raw_ax / 16384.0f;
    *ay = (float)raw_ay / 16384.0f;
    *az = (float)raw_az / 16384.0f;
    return 1;
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART2_UART_Init();
  MX_USART1_UART_Init();
  MX_TIM2_Init();
  /* USER CODE BEGIN 2 */
  HAL_TIM_Base_Start(&htim2);
  HAL_Delay(500);

  HX711_Tare(10);
  uint8_t bh_ok = BH1750_Init();
  uint8_t mpu_ok = MPU6050_Init();

  char start_msg[128];
  int sn = snprintf(start_msg, sizeof(start_msg),
                    "STM32 Ready | HX711 Offset: %ld | BH1750: %s | MPU6050: %s\r\n",
                    hx711_offset, bh_ok ? "OK" : "ERR", mpu_ok ? "OK" : "ERR");
  HAL_UART_Transmit(&huart1, (uint8_t*)start_msg, sn, 100);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    float temperature = 0.0f, humidity = 0.0f;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    char tx_msg[200];

    uint8_t dht_ok = DHT22_Read(&temperature, &humidity);
    int32_t delta = HX711_GetDelta(5);
    float force_n = (float)delta / counts_per_newton;
    float lux = BH1750_ReadLux();
    float dist_cm = HCSR04_ReadDistanceCm();
    uint8_t acc_ok = MPU6050_ReadAccel(&ax, &ay, &az);

    if (dht_ok) {
        int len = snprintf(tx_msg, sizeof(tx_msg),
                           "Temp: %.1f C | Hum: %.1f %% | Force: %.2f N | Light: %.1f lx | Dist: %.1f cm | Acc: %.2f,%.2f,%.2f g%s\r\n",
                           temperature, humidity, force_n, lux, dist_cm, ax, ay, az, acc_ok ? "" : " (ERR)");
        HAL_UART_Transmit(&huart1, (uint8_t*)tx_msg, len, 100);
    } else {
        int len = snprintf(tx_msg, sizeof(tx_msg),
                           "DHT22: ERR | Force: %.2f N | Light: %.1f lx | Dist: %.1f cm | Acc: %.2f,%.2f,%.2f g%s\r\n",
                           force_n, lux, dist_cm, ax, ay, az, acc_ok ? "" : " (ERR)");
        HAL_UART_Transmit(&huart1, (uint8_t*)tx_msg, len, 100);
    }

    HAL_Delay(2000);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{
  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 83;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 4294967295;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /* Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1|GPIO_PIN_5, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET);

  /* PA1 = DHT22 Data, PA5 = HX711 SCK */
  GPIO_InitStruct.Pin = GPIO_PIN_1|GPIO_PIN_5;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* PA4 = HX711 DT */
  GPIO_InitStruct.Pin = GPIO_PIN_4;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* PB0 = HC-SR04 Trig */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* PB1 = HC-SR04 Echo */
  GPIO_InitStruct.Pin = GPIO_PIN_1;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
}
#endif /* USE_FULL_ASSERT */
