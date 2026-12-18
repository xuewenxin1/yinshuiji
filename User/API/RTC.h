#ifndef __RTC_Init_
#define __RTC_Init_

#ifdef __cplusplus
extern "C" {
#endif

#include "Board.h"
#include "stdio.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_rtc.h"
#include "apm32f0xx_pmu.h"
#include "usart.h"

void RTC_Init(void);
//void RTC_EintConfig(void);
void RTC_Cali(uint8_t time[]);
/* 写校时后读回 times 次，年月日均与 time[] 一致返回 1，否则 0 */
uint8_t RTC_Cali_Readback_OK(uint8_t time[], uint8_t times);
void RTC_Isr(void);

#ifdef __cplusplus
}
#endif

#endif


