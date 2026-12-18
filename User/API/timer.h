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

//extern uint32_t tick;
extern uint32_t led_tick;
extern uint32_t Clear_tick;
extern uint32_t Pump_tick;
extern uint32_t Wifi_tick;
extern uint16_t clean_breath_val;     // ?��??��???
extern uint8_t clean_breath_dir;
extern uint8_t Mcu_time ;
extern uint8_t clean_next_flag;

void APM_MINI_TMR14_Init(uint32_t arr);
void APM_MINI_TMR3_Init(void);
void APM_MINI_TMR6_Init(void);

void Timer_Cali_pump(void);
void TMR3Isr(void);
void TMR14Isr(void);
void TMR6Isr(void);

void TMR14_disable(void);
#ifdef __cplusplus
}
#endif

#endif
