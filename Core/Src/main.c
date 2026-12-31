/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "adc.h"
#include "dma.h"
#include "i2c.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "oled.h"
#include "font.h"
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
	//测量数据
	typedef struct {
		uint16_t water;    // PA0: Water Sensor 水位
		uint16_t current;  // PA1: ACS712 电流 (Raw ADC)
		uint16_t gas;      // PB1: MQ-2 气体
	}Sensor_Data;
	//处理后的物理量
	typedef struct {
		float water_cm;    // 水位深度估算
		float current_a;   // 电流大小估算
		float gas_adc;  // 气体原始ADC值
	} Physical_Data;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
	#define WATER_TH    1800    // 水位阈值(3cm)
	#define CURRENT_TH  5.0f    // 电流阈值(不接电路4A)
	#define GAS_TH      2500    // 气体阈值(200为大气基础值)
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
	void Data_deal();
	void Display_All(void);
	void Alarm_Check(void);
	void Bluetooth_Send(char*);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
	Sensor_Data sensor = {0}; //存储原始ADC数据
	Physical_Data sensor_phy = {0}; // 存储换算后的物理量

	uint16_t values[3] = {0};//DMA 接收缓冲区

	//警告状态
	uint8_t alarm_flag = 0;

	char buf[64] = "";

	//数据处理
	void Data_deal(){
		//水位(Water Sensor)

		float div = values[0]*1.0f/650;
		sensor.water = values[0];
		sensor_phy.water_cm = div;

		//电流处理 (ACS712)
		float v_adc = (float)values[1] * 3.3f / 4095;   // ADC转电压
		float v_offset = 3.3f/2;                         // 零点电压
		float current = (v_adc - v_offset) / 0.185f;    // 换算电流(A)

		sensor.current = values[1];
		sensor_phy.current_a = current  ;

		//气体处理 (MQ-2)

		float Vol = values[2]*5.0f/4096;
		float RS = (5-Vol)/(Vol*0.5);
		float R0=6.64;
		float ppm = pow((11.5428f)*R0/RS, 0.6549f);

		sensor.gas = values[2];
		sensor_phy.gas_adc = ppm;

	}

	  /* 显示：OLED + USB串口 + 蓝牙 */
	void Display_All(void)
	{
		OLED_NewFrame();

		sprintf(buf, "水位:%.1fcm", sensor_phy.water_cm);
		OLED_PrintString(0, 0, buf, &font16x16, OLED_COLOR_NORMAL);

		sprintf(buf, "电流:%.2fA", sensor_phy.current_a);
		OLED_PrintString(0, 16, buf, &font16x16, OLED_COLOR_NORMAL);

		sprintf(buf, "气体:%.2fppm", sensor_phy.gas_adc);
		OLED_PrintString(0, 32, buf, &font16x16, OLED_COLOR_NORMAL);

		if(alarm_flag) sprintf(buf, "alarm:%d", alarm_flag);
		else sprintf(buf, "系统正常");
		OLED_PrintString(0, 48, buf, &font16x16, OLED_COLOR_NORMAL);

		OLED_ShowFrame();

		// 串口 + 蓝牙输出，分行发送
		sprintf(buf, "water:%.1fcm\r\n", sensor_phy.water_cm);
		HAL_UART_Transmit(&huart2, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
		Bluetooth_Send(buf);

		sprintf(buf, "electric:%.2fA\r\n", sensor_phy.current_a);
		HAL_UART_Transmit(&huart2, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
		Bluetooth_Send(buf);

		sprintf(buf, "gas:%.2fppm\r\n", sensor_phy.gas_adc);
		HAL_UART_Transmit(&huart2, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
		Bluetooth_Send(buf);

		if(alarm_flag) {
			sprintf(buf, "alarm:%d\r\n", alarm_flag);
			HAL_UART_Transmit(&huart2, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
			Bluetooth_Send(buf);
		} else {
			sprintf(buf, "normal\r\n");
			HAL_UART_Transmit(&huart2, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
			Bluetooth_Send(buf);
		}
	}
		  /* 报警控制：红灯PB0 + 蜂鸣器PB9(PWM) */
	void Alarm_Check(void)
	{
		alarm_flag = 0;

		 //水位报警
		if(sensor.water > WATER_TH) alarm_flag |= 0x01;

		 //电流报警
		if(fabs(sensor_phy.current_a) > CURRENT_TH) {
			alarm_flag |= 0x02;
		}

		// 气体报警
		if(sensor.gas > 100 && sensor.gas > GAS_TH) {
			alarm_flag |= 0x04;
		}

		// 控制红灯+蜂鸣器
		if(alarm_flag) {
			HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET);  // 红灯
			HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_4);            // 蜂鸣器
		} else {
			HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET);// 灯灭
			HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_4);             // 停蜂鸣器
		}
	}

	void Bluetooth_Send(char *buf)
	{
		if(buf == NULL || strlen(buf) == 0) return;

		// 增加延时分段发送，保证模块能接收
		for(uint16_t i=0;i<strlen(buf);i++){
			HAL_UART_Transmit(&huart3, (uint8_t*)&buf[i], 1, 10); // 1字节发送
		}
		HAL_Delay(10); // 稍微延时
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

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_I2C1_Init();
  MX_TIM4_Init();
  MX_USART2_UART_Init();
  MX_USART3_UART_Init();
  /* USER CODE BEGIN 2 */
  HAL_ADCEx_Calibration_Start(&hadc1);
  HAL_ADC_Start_DMA(&hadc1,(uint32_t*)values,sizeof(values)/sizeof(uint16_t));

  OLED_Init();

  HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_4);  // 关闭蜂鸣器
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET); // 关闭红灯
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
{
	  Data_deal();
	  //Alarm_Check();      // 报警判断
	  Display_All();      // 显示+打印

	  HAL_Delay(1000);
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
