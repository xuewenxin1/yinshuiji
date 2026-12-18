#ifndef __AIP33624_H_
#define __AIP33624_H_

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

#ifndef LED_STRIP_DRV_VER
#define LED_STRIP_DRV_VER  2  /* v2：Init/ON/OFF 恢复 GRID 0x50；点灯仍 0x54。v1 互斥/满刷保留 */
#endif

// 直接修改引脚    注意挂载的时钟
#define   AIP_GPIO_CLK      GPIOB 
#define   AIP_GPIO_DIO      GPIOB
#define   AIP_PIN_CLK      	GPIO_PIN_8 
#define   AIP_PIN_DIO      	GPIO_PIN_9

     
#define   AIP_CLK_1    GPIO_SetBit(AIP_GPIO_CLK, AIP_PIN_CLK)
#define   AIP_CLK_0    GPIO_ClearBit(AIP_GPIO_CLK, AIP_PIN_CLK)
#define   AIP_DIO_1    GPIO_SetBit(AIP_GPIO_DIO, AIP_PIN_DIO)
#define   AIP_DIO_0    GPIO_ClearBit(AIP_GPIO_DIO, AIP_PIN_DIO)


extern uint8_t LED_STATE;
enum RGB_led        
{
		guzhang = 0,
		LED_num,
		normal           //正常     
	                 
};
 



struct night_mode
{
	uint8_t night_state;   //   夜间模式状态
	uint8_t led_mode;     //    灯光模式
	uint8_t start_hour;
	uint8_t start_min;
	uint8_t end_hour;
	uint8_t end_min;
};


extern struct night_mode Night_Mode[1];




extern uint8_t	yellow_red ;
extern		uint8_t	yellow_green ;
extern		uint8_t	yellow_blue ;
extern	uint8_t	blue_red ;
extern		uint8_t	blue_green ;
extern	uint8_t	blue_blue ;
extern	uint8_t 	LED_weakened ;
extern uint8_t pwm_counter;   
extern uint16_t Start_min ;
extern uint16_t End_min ;
extern uint8_t need_led_flag;
extern uint8_t night_change_flag;

/* 灯带唯一显示源：红 / 清洗呼吸 / 水位黄蓝 互斥 */
enum {
	LED_SHOW_OFF = 0,
	LED_SHOW_WATER,
	LED_SHOW_CLEAN,
	LED_SHOW_ALARM_RED
};
extern volatile uint8_t led_show_mode;
void led_show_set(uint8_t mode);
uint8_t led_show_get(void);
void led_show_enter_ambient(void); /* 非报警/非清洗：按当前夜间设定进水位或关灯 */
void led_cali_enter_off(void);     /* 满载采完后关灯带，提示搬走水桶采空载 */
void led_strip_service(void);      /* 任务里写红/清洗；TMR14 只算呼吸 */

#define LED_STRIP_CMD_NONE       0u
#define LED_STRIP_CMD_RED        1u
#define LED_STRIP_CMD_CLEAN      2u
#define LED_STRIP_CMD_CLEAN_OFF  3u
extern volatile uint8_t g_led_strip_cmd;

//void Yellow_Blink_1(void);
void AIP33624_Init(void);        //初始化   显示开
void AIP33624_OFF(void);                    //显示关
void AIP33624_ON(void);                     //显示开（OFF 之后恢复水位/红灯前须调用）
void AIP_GPIO_Init(void);       //引脚初始化

void Aip_Start(void);
void Aip_Stop(void);
void Aip33624_Wrirte(uint8_t data);
void Aip_Write_Cmd(uint8_t cmd);


void Aip33624_WriteData(uint8_t address,uint8_t dat);
void  AIP_Display(uint8_t addr,uint8_t DATA);
void AIP_Display_1(uint8_t addr,uint8_t DATA,uint8_t data, uint8_t dat);


void LED_Water_Wight(uint8_t Num);

/* 关机三击重置成功提示：全条紫色亮 ms 毫秒后熄灭 */
void LED_Hint_Purple_Ms(uint16_t ms);

void Yellow_Blink(void);

void apply_daytime_mode(void);
void apply_night_off_mode(void);
void night_led_enter_off(void); /* 全灭：清色值 + SHOW_OFF + 芯片关显示 */
uint8_t is_in_night_time(void);


void Red_Blink(void);

void Count_led_blink(void);
uint8_t is_in_night_time(void);



void RGB_LED_state(void);


void LED_switch(void);      	//夜间模式切换
void LED_ALL_Weakened(void);    //减弱灯光
void report_night_Raw(void);    //上报RAW型数据


#ifdef __cplusplus
}
#endif

#endif 


