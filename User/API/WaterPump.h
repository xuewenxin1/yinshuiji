#ifndef __WATERPUMP_Init_
#define __WATERPUMP_Init_

#ifdef __cplusplus
extern "C" {
#endif

#include "apm32f0xx_gpio.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_syscfg.h"
#include "Board.h"
#include "stdio.h"
#include "mcu_api.h"	

#define   OUT1_PUMP    GPIO_ReadInputBit(GPIOB,GPIO_PIN_2)
#define   OUT2_PUMP    GPIO_ReadInputBit(GPIOB,GPIO_PIN_1)
#define   OUT3_PUMP    GPIO_ReadInputBit(GPIOB,GPIO_PIN_12)
#define INTERVAL_WORK_DURATION    60      // 工作时间：60秒（1分钟）
#define INTERVAL_STOP_DURATION    300     // 停止时间：300秒（5分钟）
#define  scheduled_clean_time_max 30 * 60 
#define  silence_time 5 * 60
#define  clean_module_time  30 *60
//#define   DRINK_HALL     (!GPIO_ReadInputBit(GPIOA,GPIO_PIN_4))	  //滤芯
//#define   FILTER_HALL    (!GPIO_ReadInputBit(GPIOA,GPIO_PIN_5))    //感应
	
extern uint8_t pump_stop_flag;	
extern	uint8_t HALL_flag;
extern uint8_t is_red_led_flag;	
extern uint8_t current_alarm_status;
/* 内部故障位：可同时置位；上报时按位各报一次（不发组合值） */
#define ALARM_BIT_LOW_WATER   0x04u   /* 缺水：App 提醒；本机全黄；持续12h后映射App 0x10 */
#define ALARM_BIT_PUMP        0x10u   /* 内部缺泵位。12h低水超时仍按此值上报 */
#define ALARM_BIT_FILTER      0x80u   /* 滤芯异常：App + 红呼吸 */
/* 缺泵上报 no_pump（故障枚举第9项）。与 12h 低水超时的 0x10 分开。 */
#define ALARM_FAULT_NO_PUMP   0x100ul
#define ALARM_BITS_NEED_RED   (ALARM_BIT_FILTER | ALARM_BIT_PUMP)
void alarm_dp_report(uint8_t alarm); /* 无故障报 0；有则分别上报各故障码 */
uint8_t alarm_need_red_led(uint8_t alarm); /* 非0=需红呼吸；普通缺水不红，持续12h后红 */
extern	uint8_t  _Mode;
extern	uint8_t filter_time;
extern uint8_t Pure_time;
extern uint8_t Clear_time_report;
//extern uint8_t  warn_Time ;
extern uint8_t Drink_pump;
extern uint16_t report_time;
extern uint8_t  LED_NUM_VALL;
extern uint8_t  LED_NUM_VALL_flag;

typedef enum {
    WATERPUR_IDLE = 0,       // 未工作
    WATERPUR_WORKING,        // 在工作（通电阶段）
    WATERPUR_SILENCING,      // 工作后静置
    WATERPUR_COMPLETED       // 完成
} WaterPur_Status_t;
	
enum pump_state         //水泵状态
{
		pump_right = 0,       //水泵正常工作
		pump_shortwater,     //水泵缺水
		pump_Stall          // 水泵堵转
};
 
//enum _pump_mode         //水泵工作模式
//{
////		_pump_NULL,              
//		_pump_induction ,       //水泵连续
//		_pump_interval ,         //间歇
////		_pump_clear             //清洗
//};
 

void HALL_Fault(void);
void Save_Current_LED_Mode(void);
void Restore_LED_State(void);
void clean_exit_restore_led(void); /* 清洗成功/失败/取消：停刷灯、IDLE、重置饮水稳定后再统计 */

void timer_day_report(void);
/* 耗材：独立 Flash；上电 load；校时/主循环日结；重置回 30 */
void consumable_flash_load(void);
void consumable_rtc_synced(void);
void consumable_on_reset(void);

void Check_Pump_Water_state(void);
void HALL_Cheek(void);
void Waterpump_Init(void);
uint8_t PUMP_Read(void);

void PUMP_WATERPUR(uint8_t vall);
void PUMP_POWER(uint8_t vall);  // POWER


//void PUMP_MOTOR(uint8_t vall);  //水泵开关
//void PUMP_UV(uint8_t vall);   //UV灯开关
//void PUMP_2GEAR(uint8_t vall);    //2档开关
//void PUMP_3GEAR(uint8_t vall);    //3档开关

void PUMP_continuity(void);   //持续出水模式
void Record_Mode(void);   //记录上次工作模式
void Pump_clear();
//void PUMP_stop(void);
void Cheak_PUMP(void);
void PUMP_OFF(void);   //水泵关
//void PUPM_interval(uint8_t on_time,uint8_t stop_time);   //间歇模式
void PUMP_Waterpur(void);
void pump_key_mode(void);
void Key_ON_OFF_Mode(void);
void Induction_water(void);
void Interval_mode(void);
void Interval_water(void);
void Clean_Breathing(void);


extern uint8_t clean_state;
extern uint32_t interval_tick;      // 间歇模式计时器
extern uint8_t interval_state;
uint8_t DRINK_HALL(void);
extern uint8_t Waterpur_flag;

void Pump_Logic(void);      /* 称重门禁 / 清洗优先 / 出水模式（故障检测在 alarm_poll） */
void ADC_Cali_Water_pur(void);  //净水模块检测电压
void LED_Rearm_From_Alarm_State(void); /* 校准结束/重置：滤芯/泵/低水超时红闪；普通缺水全黄 */
void alarm_power_on_check(void); /* 上电先报无故障并亮水位灯，再交给周期检测 */
void alarm_status_notify(void); /* 故障边沿上报；校准/清洗中不切灯 */
/* 滤芯/缺水：约 1s 一轮，连续 3 次确认报警与恢复；并同步泵 0x10 位 */
void alarm_poll(void);
/* 泵 0x10：仅缺泵；V<0.18连续5次；V>0.25连续5次恢复；关泵清计数 */
void pump_absent_detect_poll(void);
uint8_t pump_absent_get(void);
#ifdef __cplusplus
}
#endif

#endif
