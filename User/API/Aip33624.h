#ifndef __AIP33624_H_
#define __AIP33624_H_

#ifdef __cplusplus
extern "C" {
#endif
	
#include "Board.h"
#include "stdio.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_rcm.h"
#include "apm32f0xx_usart.h"
#include "delay.h"

// 直接修改引脚    注意挂载的时钟
#define   AIP_GPIO_CLK      GPIOB 
#define   AIP_GPIO_DIO      GPIOB
#define   AIP_PIN_CLK      	GPIO_PIN_8 
#define   AIP_PIN_DIO      	GPIO_PIN_9

     
#define   AIP_CLK_1    GPIO_SetBit(AIP_GPIO_CLK, AIP_PIN_CLK)
#define   AIP_CLK_0    GPIO_ClearBit(AIP_GPIO_CLK, AIP_PIN_CLK)
#define   AIP_DIO_1    GPIO_SetBit(AIP_GPIO_DIO, AIP_PIN_DIO)
#define   AIP_DIO_0    GPIO_ClearBit(AIP_GPIO_DIO, AIP_PIN_DIO)


void AIP33624_Init(void);
void AIP_GPIO_Init(void);   

void Aip_Start(void);
void Aip_Stop(void);
void Aip33624_Wrirte(u8 data);
void Aip_Write_Cmd(u8 cmd);
void Aip33624_WriteData(u8 address,u8 dat);
void  AIP_Display(u8 addr,u8 DATA);
void AIP_Display_1(u8 addr,u8 DATA,u8 data, u8 dat);
void LED_Water_Wight(u8 Num);
void Yellow_Blink(void);

void Red_Blink(void);

void Count_led_blink(void);
#ifdef __cplusplus
}
#endif

#endif 


