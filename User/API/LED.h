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



void LED_Init(void);
void WIFI_LED(u8 wifi_work_state);

void WIFI_EN(u8 vall);
void LED_Control(u8 val);


void LED_Blink(void);





#ifdef __cplusplus
}
#endif

#endif
