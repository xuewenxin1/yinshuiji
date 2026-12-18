#ifndef __KEY_Init_
#define __KEY_Init_

#ifdef __cplusplus
extern "C" {
#endif

#include "stdio.h"
#include "Board.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_eint.h"
#include "apm32f0xx_rcm.h"
#include "apm32f0xx_usart.h"
#include "delay.h"
#include "wifi.h"


enum PUMP_Mode         //出水模式状态
{
	continue_Mode = 0,       //持续模式
	interval_Mode,    			  // 间歇模式
	induction_Mode,          //感应模式
	clear_Mode,    					//清理模式
	Null_Mode,
};


//enum _Mode_state         //出水模式状态
//{
//	_continue_Mode = 0,       //持续模式
//	_induction_Mode   ,       //感应模式
//	_interval_Mode,    			  // 间歇模式
//};



extern uint8_t  SKey_num;    //WiFi重置标志位
extern uint8_t key_mach_flag;
extern uint8_t switch_1_flag;
uint8_t work_mode_sanitize(uint8_t m);   /* 非法则回默认感应 */
void work_mode_apply_restored(void);     /* 上电恢复后同步间歇计数等 */

#define N_KEY       0      //没按
#define S_KEY       1      //短按：切换出水模式
#define F_KEY       5      //连按3次：重置配网
#define L_KEY       10     //长按5s：重置设备
//#define D_KEY       2      //双击
//#define T_KEY       3      //三击
//#define Q_KEY       4      //四击





void Key_Init(void);
uint8_t Key_GetSate(void);
unsigned char key_driver(void);
uint8_t key_read(void);

void Key_Check(void);
void PUMP_MODE_TURN(uint8_t state);
#ifdef __cplusplus
}
#endif

#endif
