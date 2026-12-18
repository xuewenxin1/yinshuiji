#ifndef __HX710C_H_
#define __HX710C_H_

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

#define CALI_MIN_ADC_SPAN         192000.0f
#define CALI_REMOVE_DELTA         128000.0f

/* 测试日志走 USART2 9600；量产全部改 0。 */
#ifndef TEST_LOG
#define TEST_LOG         0
#endif
#ifndef DBG_LIVE_WT_PRINT
#define DBG_LIVE_WT_PRINT  0   /* 关：省大量字串 */
#endif
#define DBG_PCT_PRINT    0
#define DBG_CALI_PRINT   0
#ifndef DBG_DRINK_PRINT
#define DBG_DRINK_PRINT  0   /* 采样/HB 关 */
#endif
#define DBG_EVT_PRINT    0
#ifndef DBG_DAY_PRINT
#define DBG_DAY_PRINT    0
#endif
#define DBG_MAIN_PRINT   0
/*
 * 饮水调试（测 V9；量产改 0）：
 *  5s 差值 d / 静稳 st / 设备稳定 R / drink·change 累加 / ADC·库存
 *  结算 ok·drop·flush / 清除 CLR / 超时 TO
 */
#ifndef DBG_DRINK_EVT
#define DBG_DRINK_EVT    0   /* 1217：关，省 Flash；量饮水再改 1 */
#endif

/*
 * 饮水算法版本（只改这一处）：
 *   8 = V8：2s×20 点窗；sip≤8；change≥200；30s 超时；滤芯即时清 drink
 *   9 = V9：5s 采样(2 点)；sip≤5；change≥50；5min 超时；仅上报时查滤芯
 */
#ifndef DRINK_ALG_VER
#define DRINK_ALG_VER  9
#endif

enum _Cali
{
	_Cali_start = 0,
	_Cali_Check,
	__Cali_cali,
	_Cali_Null
};

#define HX710_GPIO_CLK      GPIOB
#define HX710_GPIO_DIO      GPIOB
#define HX710_PIN_CLK       GPIO_PIN_10
#define HX710_PIN_DIO       GPIO_PIN_11
#define HX710_CLK_1         GPIO_SetBit(HX710_GPIO_CLK, HX710_PIN_CLK)
#define HX710_CLK_0         GPIO_ClearBit(HX710_GPIO_CLK, HX710_PIN_CLK)
#define HX710_DIO           GPIO_ReadInputBit(HX710_GPIO_DIO, HX710_PIN_DIO)

#ifndef HX710A_DOUT_TIMEOUT_US
#define HX710A_DOUT_TIMEOUT_US            500000UL
#endif

extern float K_Weight;
extern float B_Weight;
extern float Current_Water_weight;
extern float water_total_weight_g;
extern float Init_val;
extern float Not_weight;
extern uint8_t current_percent;
uint8_t percent_dp_value(void); /* App：<5%→5；其余向上取整到 5/10/…/100 */
extern uint8_t Calc_flag;
extern uint8_t Write_flag;
extern uint8_t cal_update_percent_flag;
extern uint16_t water_precent_report_couts;
extern uint8_t g_weight_calibration_ready;
extern volatile uint32_t g_hx_dout_to_cnt; /* HX710 DOUT 等待超时累计，给 [HB] 用 */
void HX710C_Init(void);
unsigned long HX710C_Read(void);
float Read_Weight(void);
float Get_Weight(void);
void drink_detection_reset(void);
void Calc_flash(void);
void Read_B_K_Cali(void);
void Write_K_B_clac(void);
void Weight_flash_Save(uint32_t user_data, float K_data);
void weight_factory_reset_cali(void);
void weight_pct_tare_set_default(void);
uint8_t weight_default_span_active(void);
void weight_default_span_sync(void);
void weight_default_span_clear(void);
uint8_t uart_cali_is_active(void);
void cali_uart_status(void);
uint8_t cali_uart_enter(void);
uint8_t cali_uart_full(void);
uint8_t cali_uart_empty(void);
uint8_t cali_uart_commit(void);
uint8_t cali_uart_abort(void);
void cali_on_app_ack(void);
void cali_mark_start(void);
void Weight_Calibration_GateClear(void);
uint8_t Weight_calibration(uint8_t cal);
uint8_t LED_Weight_Check(void);
void new_drink_detection(void);
void alarm_recovery_weight(void);
void check_device_stable(void);
void reset_device_stable(void);
/* 蒸发：满 1h 置位；主循环正常则扣并清位（离位/清洗/校准则等待） */
void evap_second_tick(void);
void evap_inventory_poll(void);
/* 滤芯霍尔缺失时调用：V8 清 drink 累加；V9 空操作(仅上报时查滤芯) */
void drink_on_filter_absent(void);

#ifdef __cplusplus
}
#endif

#endif
