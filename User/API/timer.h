#ifndef __TIMER_Init_
#define __TIMER_Init_

#ifdef __cplusplus
extern "C" {
#endif

#include "stdio.h"
#include "Board.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_tmr.h"
#include "apm32f0xx_misc.h"
#include "key.h"
#include "Aip33624.h"

extern uint32_t Aip_Tick;
extern uint32_t KEy_Tick;
//extern uint32_t tick;
extern u32 led_tick;
extern uint32_t Clear_tick;
//extern u32 yellow_tick;
extern uint32_t Pump_tick;
extern u32 Wifi_tick;
extern u8 Mcu_time ;

void APM_MINI_TMR14_Init(void);
void APM_MINI_TMR3_Init(void);
void APM_MINI_TMR6_Init(void);

void TMR3Isr(void);
void TMR14Isr(void);
void TMR6Isr(void);

#ifdef __cplusplus
}
#endif

#endif
