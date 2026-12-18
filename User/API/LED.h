#ifndef __LED_Init_
#define __LED_Init_

#ifdef __cplusplus
extern "C" {
#endif

#include "apm32f0xx_gpio.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_misc.h"
#include "Board.h"
#include "stdio.h"

extern uint8_t led_is_blink ;
extern uint32_t Timer_Cont;
void LED_Init(void);
void WIFI_LED(uint8_t wifi_work_state);

void WIFI_EN(uint8_t vall);
void LED_Control(uint8_t val);


void LED_Blink(void);

#define PWM_MAX_BRIGHTNESS  1000  // 最大亮度（如果周期是1000）,实际是关闭，因为低电平亮灯



#ifdef __cplusplus
}
#endif

#endif
