#ifndef __DELAY_H_
#define __DELAY_H_

#ifdef __cplusplus
extern "C" {
#endif
	
#include "Board.h"
#include "stdio.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_rcm.h"
#define   delay_ms(X)  delay_us(X*1000)
void delay_us(uint32_t xus);

#ifdef __cplusplus
}
#endif

#endif 

