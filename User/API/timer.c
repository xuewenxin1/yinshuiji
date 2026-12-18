#include "timer.h"
#include "mcu_api.h"
#include "WaterPump.h"
#include "HX710C.h"
#include "RTC.h"


uint32_t Wifi_tick = 0;
uint32_t led_tick=0;
uint32_t Pump_tick = 0;
uint32_t Clear_tick = 0;   //清洗模式


void TMR3_PWM_Init(void)
{
    TMR_TimeBase_T  timeBaseConfig;
    TMR_OCConfig_T  occonfig;
    GPIO_Config_T   gpioconfig;
    
    /* Enable Clock */
    RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOB);
    RCM_EnableAPB2PeriphClock(RCM_APB2_PERIPH_SYSCFG);
    RCM_EnableAPB1PeriphClock(RCM_APB1_PERIPH_TMR3);  // TMR3在APB1上
    
    /* 配置PB5为TMR3_CH2复用功能 */
    GPIO_ConfigPinAF(GPIOB, GPIO_PIN_SOURCE_5, GPIO_AF_PIN1); // PB5对应TMR3_CH2
    gpioconfig.mode  = GPIO_MODE_AF;
    gpioconfig.outtype = GPIO_OUT_TYPE_PP;
    gpioconfig.pin   = GPIO_PIN_5;
    gpioconfig.pupd  = GPIO_PUPD_NO;
    gpioconfig.speed = GPIO_SPEED_50MHz;
    GPIO_Config(GPIOB, &gpioconfig);
    
    /* TMR3时基配置 - 频率约1KHz的PWM */
    timeBaseConfig.clockDivision =  TMR_CKD_DIV1;

    timeBaseConfig.div = 96 - 1;        // 48MHz/96 = 500KHz
    timeBaseConfig.period = 1000 - 1;   // 500KHz/1000 = 500Hz
    timeBaseConfig.repetitionCounter =  0;
    TMR_ConfigTimeBase(TMR3, &timeBaseConfig);
    
    /* PWM1模式配置 - CH2 */
    occonfig.OC_Mode =  TMR_OC_MODE_PWM1;
    occonfig.OC_Idlestate  = TMR_OCIDLESTATE_RESET;
    occonfig.OC_NIdlestate = TMR_OCNIDLESTATE_RESET;
    occonfig.OC_OutputNState =  TMR_OUTPUT_NSTATE_DISABLE;
    occonfig.OC_OutputState  =  TMR_OUTPUT_STATE_ENABLE;
    occonfig.OC_Polarity  = TMR_OC_POLARITY_HIGH;  // 高电平有效
    occonfig.OC_NPolarity = TMR_OC_NPOLARITY_HIGH;
    occonfig.Pulse = 0;  // 初始为100%亮度
    TMR_OC2Config(TMR3, &occonfig);
    
    /* 启用PWM输出 */
    TMR_EnablePWMOutputs(TMR3);
    TMR_Enable(TMR3);
}


void APM_MINI_TMR14_Init(uint32_t arr)
{
    TMR_TimeBase_T  timeBaseConfig;
    /* Enable Clock */
    RCM_EnableAPB2PeriphClock(RCM_APB2_PERIPH_SYSCFG);
    RCM_EnableAPB1PeriphClock(RCM_APB1_PERIPH_TMR14);  //开启定时器时钟
    /* Set clockDivision = 1 */
    timeBaseConfig.clockDivision =  TMR_CKD_DIV1;
    /* Up-counter */
		timeBaseConfig.counterMode =  TMR_COUNTER_MODE_UP;   //向上计数
    /* Set divider = 47.So TMR1 clock freq ~= 48/(47 + 1) = 1MHZ */  
    timeBaseConfig.div = arr   ;             // 4800-1      //    预分频系数  计数频率  1us
    /* Set counter = 0xffff */
    timeBaseConfig.period = 100-1;                    //定时器重装载数值    等于10ms进一次中断
		//timeBaseConfig.div = 4800 - 1;     // 10kHz
    //timeBaseConfig.period = 50 - 1;   // 5ms中断
    /* Repetition counter = 0x0 */
    timeBaseConfig.repetitionCounter =  0;
    TMR_ConfigTimeBase(TMR14, &timeBaseConfig);
    /* Enable update interrupt*/
    TMR_EnableInterrupt(TMR14, TMR_INT_UPDATE);
    NVIC_EnableIRQRequest(TMR14_IRQn, 2);
    /*  Enable TMR14  */
//    TMR_Enable(TMR14);
//	  TMR_Disable(TMR14);
}


void TMR14_disable(void)
{
	TMR_Disable(TMR14);
}





//void APM_MINI_TMR3_Init(void)
//{
//    TMR_TimeBase_T  timeBaseConfig;
//    /* Enable Clock */
//    RCM_EnableAPB2PeriphClock(RCM_APB2_PERIPH_SYSCFG);
//    RCM_EnableAPB1PeriphClock(RCM_APB1_PERIPH_TMR3);  //开启定时器时钟
//    /* Set clockDivision = 1 */
//    timeBaseConfig.clockDivision =  TMR_CKD_DIV1;
//    /* Up-counter */
//		timeBaseConfig.counterMode =  TMR_COUNTER_MODE_UP;   //向上计数
//    /* Set divider = 47.So TMR1 clock freq ~= 48/(47 + 1) = 1MHZ */  
//    timeBaseConfig.div = 48000-1 ;                    //    预分频系数  计数频率  1us
//    /* Set counter = 0xffff */
//    timeBaseConfig.period = 1000-1;                    //定时器重装载数值    等于1s进一次中断
//    /* Repetition counter = 0x0 */
//    timeBaseConfig.repetitionCounter =  0;
//    TMR_ConfigTimeBase(TMR3, &timeBaseConfig);
//    /* Enable update interrupt*/
//    TMR_EnableInterrupt(TMR3, TMR_INT_UPDATE);
//    NVIC_EnableIRQRequest(TMR3_IRQn, 2);
//    /*  Enable TMR14  */
//    TMR_Enable(TMR3);
//}



void APM_MINI_TMR6_Init(void)
{
    TMR_TimeBase_T  timeBaseConfig;
    /* Enable Clock */
//    RCM_EnableAPB2PeriphClock(RCM_APB2_PERIPH_SYSCFG);
    RCM_EnableAPB1PeriphClock(RCM_APB1_PERIPH_TMR6);  //开启定时器时钟
    /* Set clockDivision = 1 */
    timeBaseConfig.clockDivision =  TMR_CKD_DIV1;
    /* Up-counter */
		timeBaseConfig.counterMode =  TMR_COUNTER_MODE_UP;   //向上计数
    /* Set divider = 47.So TMR1 clock freq ~= 48/(47 + 1) = 1MHZ */  
    timeBaseConfig.div = 48000-1 ;                    //    预分频系数  计数频率  1us
    /* Set counter = 0xffff */
    timeBaseConfig.period = 1000-1;                    //定时器重装载数值    等于1s进一次中断
    /* Repetition counter = 0x0 */
    timeBaseConfig.repetitionCounter =  0;
    TMR_ConfigTimeBase(TMR6, &timeBaseConfig);
    /* Enable update interrupt*/
    TMR_EnableInterrupt(TMR6, TMR_INT_UPDATE);
    NVIC_EnableIRQRequest(TMR6_IRQn, 2);
    /*  Enable TMR14  */
    TMR_Enable(TMR6);
}


/**********************************************************
//	*	函数名称： TMR6Isr()
//	* 功能    ： 定时器中断调用函数     1s进一次中断
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
volatile uint8_t g_2min_refresh_flag = 0;
uint32_t Aip_Tick = 0;
uint8_t Mcu_time = 0;
uint8_t Mcu_time_flag = 0;
uint8_t sys_led_flag = 1;
extern uint16_t the_clean_time;
extern uint8_t clean_module_flag;
extern uint8_t Storage_flag;
uint8_t clean_next_flag = 0;
uint16_t refresh_cnt = 0;   // 每秒 +1
void TMR6Isr(void)
{ 
	uint8_t normal_working;

	interval_tick++;
	led_tick++;	
	if(led_tick >= 10 && sys_led_flag  == 1)
	{
		sys_led_flag = 0;
		LED_Control(0);
		led_tick = 0;
	}

	/* CHANGE(Flash 事件落盘)：原 Aip_Tick 每 20s 置 Write_flag 已删除。 */

	Mcu_time++;            //60S判断一下时间 校准一下时间 用于定时开净水模块
	if(Mcu_time>=60)
	{
		Mcu_time_flag = 1;
		Mcu_time = 0;
	}

	evap_second_tick(); /* 蒸发：满 1h 置 pending */

	/* 2 分钟灯带刷新：校准/清洗/红灯故障不计时；纯缺水(0x04)仍累计以便刷全黄 */
	normal_working = (Calc_flag == _Cali_Null) &&
	                 (clean_state == WATERPUR_IDLE) &&
	                 (Storage_flag == 0u) &&
	                 (clean_module_flag == 0u) &&
	                 (alarm_need_red_led(current_alarm_status) == 0u);
	if(normal_working) {
		refresh_cnt++;
		if(refresh_cnt >= 120u) {
			refresh_cnt = 0;
			g_2min_refresh_flag = 1;
		}
	} else {
		refresh_cnt = 0;
		g_2min_refresh_flag = 0;
	}


	if(clean_state != WATERPUR_IDLE)
	{
			Clear_tick++;
		switch(clean_state)
		{
			case WATERPUR_WORKING:

				if(Clear_tick >= the_clean_time)
				{
							clean_next_flag = 1;
					  Clear_tick = 0;
				}
				else
				{
						if(clean_module_flag == 1)
						{
								report_time = (the_clean_time - Clear_tick);  // 剩余时间
								if(Clear_tick % 10 == 0)  
								{
									mcu_dp_value_update(DPID_CLEAN_TIME_LEFT, report_time + silence_time);
								}	
						}
				}
				break;
			case WATERPUR_SILENCING:
				if(Clear_tick >= silence_time)
				{
						clean_next_flag = 1;
					  Clear_tick = 0;
				}
				else
				{
						report_time = (silence_time - Clear_tick);  // 剩余时间
						if(Clear_tick % 10 == 0)  
						{
							mcu_dp_value_update(DPID_CLEAN_TIME_LEFT, report_time);
						}	
				}
				break;
		}
	}

}



/**********************************************************
//	*	函数名称： TMR3Isr()
//	* 功能    ： 定时器中断调用函数     1s进一次中断
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
void TMR3Isr(void)
{  

	
//    //Pump_tick++;         //水泵间歇出水模式  计时
//	Mcu_time++;            //60S判断一下时间 校准一下时间 用于晚上开净水模块
//	//Clear_tick++;
//	if(Mcu_time>=60)
//	{
//		Mcu_time_flag = 1;
//		Mcu_time = 0;
//	}		

}








//uint16_t Cheek_timer = 0; 
/**********************************************************
//	*	函数名称： TMR14Isr()
//	* 功能    ： 定时器中断调用函数    10ms进一次中断
//	*	参数    ： 无
//	*	返回值  :  无
***********************************************************/

uint16_t clean_breath_val = 0;     // 中断中更新
uint8_t clean_breath_dir = 0;     // 中断中更新
uint16_t step = 0.0;


uint16_t max_led_weakened = 100;



uint8_t led_couts_red = 0;


void cal_step_ing(void)
{
		if(clean_breath_dir == 0) 
				{
						if(clean_breath_val <= (max_led_weakened - step))
						{
								clean_breath_val += step;
						} 
						else 
						{
								clean_breath_val = max_led_weakened;
								clean_breath_dir = 1;
						}
				} 
				else 
				{
						if(clean_breath_val >= step) 
						{
								clean_breath_val -= step;
						}
						else 
						{
								clean_breath_val = 0;
								clean_breath_dir = 0;
						}
				}
}

void Set_Indicator_Brightness(uint16_t brightness)
{
    if(brightness > 999) brightness = 1000;
    TMR_SetCompare2(TMR3, brightness);
}

uint8_t Get_Dynamic_Step(void)
{
    // 报警时呼吸变化稍快，更醒目
    if(is_red_led_flag)
    {
        return 1;   // 报警时步进为2，变化稍快
    }
    else
    {
        return 1;   // 正常时步进为1，变化平缓
    }
}
extern uint16_t   mom_min;
#define CLEAN_BREATH_UPDATE_MS   10   // 更新间隔 10ms
void TMR14Isr(void)
{
    static uint8_t update_counter = 0;
    
    // ============================================================
    // 报警红灯：白天高峰呼吸；夜晚（低亮/关闭灯光）一律低亮呼吸，不停
    // 亮度数值勿改（白天 80 / 夜晚 40）
    // ============================================================
    if(is_red_led_flag)
    {
        led_show_set(LED_SHOW_ALARM_RED);
        if(Night_Mode[0].night_state == 0)
        {
            max_led_weakened = 80;
        }
        else
        {
            max_led_weakened = 40;      /* 低亮与关闭灯光：同为低亮闪 */
        }
        
        step = Get_Dynamic_Step();
        
        update_counter++;
        if(update_counter >= (CLEAN_BREATH_UPDATE_MS / 10))
        {
            update_counter = 0;
            led_couts_red++;
            if(led_couts_red >= 3)
            {
                cal_step_ing();
                led_couts_red = 0;
            }
        }
        /* 呼吸还是 0 时不要写灯带，否则上电刚点的水位灯会被写成全黑 */
        if(clean_breath_val >= 2u) {
            g_led_strip_cmd = LED_STRIP_CMD_RED;
        } else {
            g_led_strip_cmd = LED_STRIP_CMD_NONE;
        }
        return;
    }
    
    // ============================================================
    // 清洗呼吸：须看「是否已在夜间时段」
    // - 夜间已预设但未到点：日光呼吸
    // - 时段内低亮：低亮呼吸；时段内关灯：真灭
    // 亮度数值勿改（白天 130 / 夜晚低亮 150）
    // ============================================================
    if(clean_state != WATERPUR_IDLE)
    {
        uint8_t in_eff_night;
        uint8_t clean_lights;
        static uint16_t clean_rtc_div;
				
        /* 约 1s 刷新一次时刻，清洗跨入夜间点能切到关灯/低亮 */
        if(++clean_rtc_div >= 100u) {
            RTC_TIME_T t;
            clean_rtc_div = 0;
            RTC_ReadTime(RTC_FORMAT_BIN, &t);
            mom_min = (uint16_t)(t.hours * 60u + t.minutes);
        }
				
        in_eff_night = (Night_Mode[0].night_state != 0u) && is_in_night_time();

        led_show_set(LED_SHOW_CLEAN);
					
        if(!in_eff_night) {
            /* 未到夜间时段：强制日光呼吸（忽略已预设的关灯） */
            clean_lights = 1;
            max_led_weakened = 130;
        } else if(Night_Mode[0].led_mode == 1) {
            clean_lights = 1;
            max_led_weakened = 150; /* 夜间低亮 */
        } else {
            clean_lights = 0; /* 夜间时段内关闭灯光 */
        }
						
        if(clean_lights)
        {
            step = Get_Dynamic_Step();

            update_counter++;
            if(update_counter >= (CLEAN_BREATH_UPDATE_MS / 10))
            {
                update_counter = 0;
                cal_step_ing();
            }
            g_led_strip_cmd = LED_STRIP_CMD_CLEAN;
        }
        else
        {
            clean_breath_val = 0;
            clean_breath_dir = 0;
            update_counter = 0;
            max_led_weakened = 0;
            g_led_strip_cmd = LED_STRIP_CMD_CLEAN_OFF;
        }
        return;
    }

    g_led_strip_cmd = LED_STRIP_CMD_NONE;
    TMR_Disable(TMR14);
}