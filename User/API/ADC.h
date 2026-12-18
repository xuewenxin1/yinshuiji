#ifndef __ADC_Init_
#define __ADC_Init_

#ifdef __cplusplus
extern "C" {
#endif


#include "apm32f0xx_gpio.h"
#include "apm32f0xx_adc.h"
#include "apm32f0xx_misc.h"
#include "Board.h"
#include "stdio.h"
#include "math.h"
#include "mcu_api.h"
#include "protocol.h"
#include "apm32f0xx_dma.h" 





/* save adc data*/
#define ADC_CH_SIZE         2
#define ADC_DR_ADDR         ((uint32_t)ADC_BASE + 0x40)

/* 1=打印 PA0 缺泵检测电压，量完改 0；不影响净水 PA7 / 其它逻辑 */
#ifndef DBG_PUMP_ADC_PRINT
#define DBG_PUMP_ADC_PRINT  0
#endif

extern uint16_t adcData[ADC_CH_SIZE];

void ADC_Init(void);
//void ADC_Isr(void);
void DMA_Init(void);
void ADC_MultiChannelPolling(void);

float ADC_Cali_Water(void);
/* PA0 / adcData[0]：水泵在位检测电压（仅读，不含净水 +0.3） */
float ADC_Pump_Sense_V(void);
void ADC_Pump_Sense_Debug_Poll(void); /* 临时打印，量完阈值后可关 DBG_PUMP_ADC_PRINT */
/* 同一次采样：先锁 raw 再算 V，避免 DMA 刷新导致 raw/V 不一致 */
void ADC_Pump_Sense_Read(uint16_t *raw_out, float *v_out);
#ifdef __cplusplus
}
#endif

#endif
