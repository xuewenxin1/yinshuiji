#include "Aip33624.h"
#include "usart.h"
#include "timer.h"
#include "HX710C.h"
#include "WaterPump.h"
#include "FreeRTOS.h"
#include "task.h"
#include "RTC.h"


#define AIP33624_CMD_CUR         0x1Fu
#define AIP33624_CMD_GRID_INIT   0x50u  /* 上电/开关显示：GRID1~3，与改前一致 */
#define AIP33624_CMD_GRID_PIX    0x54u  /* 点灯：GRID1~5 */
#define AIP33624_CMD_ON          0x8Eu
#define AIP33624_CMD_OFF         0x82u

uint8_t green[6] = {0xda, 0xd9, 0xd8, 0xc2, 0xc1, 0xc0}; /* 反排序，6 段灯地址 */

volatile uint8_t g_led_strip_cmd = 0;

static void aip_bus_enter(void)
{
	NVIC_DisableIRQRequest(TMR14_IRQn);
	vTaskSuspendAll();
}

static void aip_bus_exit(void)
{
	(void)xTaskResumeAll();
	NVIC_EnableIRQRequest(TMR14_IRQn, 2);
}


/***********************************************************
//	*	函数名称： AIP_GPIO_Init()
//	* 功能    ： IIC引脚初始化
//	*	参数    ： SCL PB8    SDA PB9
//	*	返回值  :  无
***********************************************************/
void AIP_GPIO_Init(void)
{
		GPIO_Config_T gpioConfig;
    RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOB);
		
    gpioConfig.pin = AIP_PIN_CLK;
    gpioConfig.mode = GPIO_MODE_OUT;
    gpioConfig.outtype = GPIO_OUT_TYPE_PP;
    gpioConfig.speed = GPIO_SPEED_50MHz;
    gpioConfig.pupd = GPIO_PUPD_PU;
    GPIO_Config(AIP_GPIO_CLK, &gpioConfig);

		gpioConfig.pin = AIP_PIN_DIO;
    gpioConfig.mode = GPIO_MODE_OUT;
    gpioConfig.outtype = GPIO_OUT_TYPE_OD;
    gpioConfig.speed = GPIO_SPEED_50MHz;
    gpioConfig.pupd = GPIO_PUPD_PU;
    GPIO_Config(AIP_GPIO_DIO, &gpioConfig);
}
/**********************************************************
//	*	函数名称： Aip_Start()
//	* 功能    ： IIC开始信号
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
void Aip_Start(void)  
{
	AIP_DIO_1;
	delay_us(1);
	AIP_CLK_1;
	delay_us(1);
	AIP_DIO_0;
	delay_us(1);
	AIP_CLK_0;
	delay_us(1);
}

/**********************************************************
//	*	函数名称： Aip_Stop()
//	* 功能    ： IIC停止信号
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
void Aip_Stop(void)
{
	AIP_CLK_0;
	delay_us(1);
	AIP_DIO_0;
	delay_us(1);
	AIP_CLK_1;
	delay_us(1);
	AIP_DIO_1;
	delay_us(1);
}
/**********************************************************
//	*	函数名称： Aip33624_Wrirte(uint8_t data)
//	* 功能    ： 8字节传输数据
//	*	参数    ： 8字节数据 
//	*	返回值  :  无
***********************************************************/
void Aip33624_Wrirte(uint8_t data)
{
vTaskSuspendAll();	
	uint8_t i;
  for(i = 0;i < 8;i++) 
	{
		AIP_CLK_0;
		delay_us(2);
		if(data & 0x80)
		{
			AIP_DIO_1;
		}
		else
		{
			AIP_DIO_0;
		}
		delay_us(2);		
		AIP_CLK_1;
		data = data << 1;
		delay_us(2);
	}
	xTaskResumeAll();
}
/**********************************************************
//	*	函数名称： Aip_Write_Cmd(uint8_t cmd)
//	* 功能    ： 发送命令
//	*	参数    ： 数据命令 
//	*	返回值  :  无
***********************************************************/
void Aip_Write_Cmd(uint8_t cmd)
{
	Aip_Start();
	Aip33624_Wrirte(cmd);
	Aip_Stop();
}

/**********************************************************
//	*	函数名称： AIP33624_Init()
//	* 功能    ： AIP 初始化
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
extern uint8_t LED_NUM_VALL;
void AIP33624_Init(void)
{
	Aip_Write_Cmd(AIP33624_CMD_CUR);
	Aip_Write_Cmd(AIP33624_CMD_GRID_INIT);
	Aip33624_WriteData(0xc0,0x00);
	Aip_Write_Cmd(AIP33624_CMD_ON);
	LED_NUM_VALL = 0;
}




/**********************************************************
//	*	函数名称： AIP33624_Init()
//	* 功能    ： AIP 初始化
//	*	参数    ： 无 
//	*	返回值  :  无
***********************************************************/
void AIP33624_OFF(void)
{
	Aip_Write_Cmd(AIP33624_CMD_CUR);
	Aip_Write_Cmd(AIP33624_CMD_GRID_INIT);
	Aip_Write_Cmd(AIP33624_CMD_OFF);
}

/* OFF(0x82) 之后必须再开显示，否则写 RAM 也不亮 */
void AIP33624_ON(void)
{
	Aip_Write_Cmd(AIP33624_CMD_CUR);
	Aip_Write_Cmd(AIP33624_CMD_GRID_INIT);
	Aip_Write_Cmd(AIP33624_CMD_ON);
}

/**********************************************************
//	*	函数名称： 显示数据定点改写
//	* 功能  ：全写RAM数据
//	*	参数：addr 对应 addr2[] 里面地址 
//	*	返回值 :无
***********************************************************/

void Aip33624_WriteData(uint8_t address,uint8_t dat)
{
	uint8_t i;
	Aip_Write_Cmd(AIP33624_CMD_GRID_INIT);
	Aip_Start();
//	Aip33624_Wrirte(0x20);
	Aip33624_Wrirte(address);
	for(i = 0;i < 50 ;i++)
	{
		Aip33624_Wrirte(dat);
	}
	Aip_Stop();
}


/**********************************************************
//	*	函数名称： AIP_Display
//	* 功能:显示数据定点改写  固定地址
//	*	参数:addr 对应 addr2[] 里面地址  
//	*	返回值 :无
***********************************************************/
void  AIP_Display(uint8_t addr,uint8_t DATA)
{
	Aip33624_WriteData(0xc0,0x00);
		Aip_Write_Cmd(AIP33624_CMD_GRID_PIX);
		Aip_Start();           //开始
		Aip33624_Wrirte(0x20); //写入地址1
		Aip_Stop();           //结束
		Aip_Start();            //开始
		Aip33624_Wrirte(addr);   //写入地址二
		Aip33624_Wrirte(DATA);   //写入数据
		Aip_Stop();  	//结束
		delay_us(1);

}


/***********************************************************
函数名称 ：AIP_Display_1()
参数：addr 对应 green[] 里面地址
DATA : 红灯数据
data ：绿灯数据
dat  ：蓝灯数据
************************************************************/
void AIP_Display_1(uint8_t addr,uint8_t DATA,uint8_t data, uint8_t dat)   //绿灯首地址
{
		Aip_Write_Cmd(AIP33624_CMD_GRID_PIX);
		Aip_Start();           //开始
		Aip33624_Wrirte(0x20); //写入地址1
		Aip_Stop();           //结束
		Aip_Start();            //开始
		Aip33624_Wrirte(addr+8);   //红
		Aip33624_Wrirte(DATA);   //写入数据
		Aip_Stop();  	//结束
		delay_us(1);	
          
		Aip_Start();            
		Aip33624_Wrirte(addr);     //绿
		Aip33624_Wrirte(data);   
		Aip_Stop();  	
		delay_us(1);

        
		Aip_Start();           
		Aip33624_Wrirte(addr+16);    //蓝
		Aip33624_Wrirte(dat);   
		Aip_Stop();  	
		delay_us(1);
	

}



/************************************************************
// 函数名称 ： LED_Water_Wight

//参数： 0-10，对应要开的灯数
           
//反向请把 green[]数组调换位置
************************************************************/
/* 默认即日光模式色值，避免上电先亮一版旧高亮再被夜晚逻辑改掉 */
uint8_t yellow_red = 55;
uint8_t yellow_green = 45;
uint8_t yellow_blue = 2;

uint8_t blue_red = 15;
uint8_t blue_green = 100;
uint8_t blue_blue = 120;

volatile uint8_t led_show_mode = LED_SHOW_WATER;

void led_show_set(uint8_t mode)
{
	led_show_mode = mode;
}

uint8_t led_show_get(void)
{
	return led_show_mode;
}

/* 按当前夜间设定进入水位常亮或关灯（调用方须已排除报警/清洗占用） */
extern uint16_t mom_min;
void led_show_enter_ambient(void)
{
	RTC_TIME_T TimeStruct;

	if(Calc_flag != _Cali_Null) {
		return;
	}

	RTC_ReadTime(RTC_FORMAT_BIN, &TimeStruct);
	mom_min = (uint16_t)(TimeStruct.hours * 60u + TimeStruct.minutes);

	if(Night_Mode[0].night_state != 0u && is_in_night_time()) {
		if(Night_Mode[0].led_mode == 1) {
			LED_ALL_Weakened();
			led_show_set(LED_SHOW_WATER);
		} else {
			night_led_enter_off();
		}
	} else {
		apply_daytime_mode();
		led_show_set(LED_SHOW_WATER);
	}
}

/* 满载采完后灭灯带，提示搬走水桶采空载 */
void led_cali_enter_off(void)
{
	is_red_led_flag = 0;
	TMR_Disable(TMR14);
	led_show_set(LED_SHOW_OFF);
	aip_bus_enter();
	AIP33624_OFF();
	aip_bus_exit();
	LED_NUM_VALL_flag = 0;
}

void LED_Water_Wight(uint8_t Num)
{
	uint8_t i;
	uint8_t n;

	if(Calc_flag != _Cali_Null) {
		return;
	}

	aip_bus_enter();
	if(led_show_mode != LED_SHOW_WATER) {
		aip_bus_exit();
		return;
	}
	n = Num;
	if(n > 6u) {
		n = 6u;
	}
	AIP33624_ON();
	for(i = 0u; i < 6u; i++) {
		if(i < n) {
			AIP_Display_1(green[i], blue_red, blue_green, blue_blue);
		} else {
			AIP_Display_1(green[i], yellow_red, yellow_green, yellow_blue);
		}
	}
	aip_bus_exit();
}

/*
 * 全条紫色常亮提示（直接写驱动，不经水位/红/清洗入口）。
 * 长按重置设备成功后的视觉反馈；调用方负责提示后恢复灯带。
 */
void LED_Hint_Purple_Ms(uint16_t ms)
{
	uint8_t i;

	is_red_led_flag = 0;
	TMR_Disable(TMR14);
	led_show_set(LED_SHOW_OFF);
	AIP33624_ON();
	aip_bus_enter();
	/* 紫 ≈ 红+蓝 */
	for(i = 0; i < 6u; i++) {
		AIP_Display_1(green[i], 90, 0, 140);
	}
	aip_bus_exit();
	if(ms > 0u) {
		delay_ms(ms);
	}
	aip_bus_enter();
	AIP33624_OFF();
	aip_bus_exit();
	led_show_set(LED_SHOW_OFF);
	need_led_flag = 0;
}






//uint8_t Yellow_flag = 0;
///************************************************************
////	*	函数名称： Yellow_Blink()
////	* 功能    ： 水量见底 ，最后一个黄灯进行闪烁 ，利用定时器中断计数
////	*	参数    ： 无 
////	*	返回值  :  无
//************************************************************/
//void Yellow_Blink(void) 
//{
//		if(Yellow_flag == 0 )
//		{
//			AIP_Display_1(green[0],255,255,0);
//			for(uint8_t i=0;i<7;i++)
//			{
//				AIP_Display_1(green[i],0,0,255);
//			}
//			Yellow_flag = 1;
//		}
//		else
//		{
//			for(uint8_t i=0;i<7;i++)
//			AIP_Display_1(green[i],0,0,255);
//				Yellow_flag = 0;
//		}
//}






//////////////////////****************红灯呼吸**********************///////////////
uint32_t yellow_tick=0;
void Red_Blink(void)
{
	uint16_t factor;
	if(led_show_mode != LED_SHOW_ALARM_RED) {
		return;
	}
	factor = clean_breath_val / 2;  // 读取当前亮度
	AIP33624_ON();
	AIP_Display_1(green[0],factor,0,0);
	AIP_Display_1(green[1],factor,0,0);
	AIP_Display_1(green[2],factor,0,0);
	AIP_Display_1(green[3],factor,0,0);
	AIP_Display_1(green[4],factor,0,0);
	AIP_Display_1(green[5],factor,0,0);
}

void Clean_Breathing(void)
{
    uint8_t i;
    uint8_t n;
    uint16_t factor;

    if(led_show_mode != LED_SHOW_CLEAN) {
        return;
    }
    factor = clean_breath_val;  // 读取当前亮度（幅度保持客户选定，不改公式）
    n = LED_NUM_VALL;
    if(n > 6u) {
        n = 6u;
    }

    for(i = 0u; i < n; i++)
	{
        AIP_Display_1(green[i],
            (blue_red * factor) >> 8,
            (blue_green * factor) >> 8,
            (blue_blue * factor) >> 8);
    }
    for(i = n; i < 6u; i++)
	{
        AIP_Display_1(green[i],
            (yellow_red * factor) >> 8,
            (yellow_green * factor) >> 8,
            (yellow_blue * factor) >> 8);
    }
}

/* LED_STRIP_DRV_VER 1：红/清洗只在任务写灯带 */
void led_strip_service(void)
{
	static uint8_t clean_off_done = 0;
	uint8_t cmd;

	if(Calc_flag != _Cali_Null) {
		return;
	}

	cmd = g_led_strip_cmd;
	if(cmd == LED_STRIP_CMD_NONE) {
		clean_off_done = 0;
		return;
	}

	/* 清洗已退出：丢弃残留 CLEAN，避免 ON()/亮度为0 冲掉水位灯 */
	if((cmd == LED_STRIP_CMD_CLEAN || cmd == LED_STRIP_CMD_CLEAN_OFF) &&
	   ((clean_state == WATERPUR_IDLE) || (led_show_get() != LED_SHOW_CLEAN))) {
		g_led_strip_cmd = LED_STRIP_CMD_NONE;
		clean_off_done = 0;
		return;
	}

	aip_bus_enter();
	cmd = g_led_strip_cmd;
	if(cmd == LED_STRIP_CMD_RED) {
		clean_off_done = 0;
		Red_Blink();
	} else if(cmd == LED_STRIP_CMD_CLEAN) {
		clean_off_done = 0;
		AIP33624_ON();
		Clean_Breathing();
	} else if(cmd == LED_STRIP_CMD_CLEAN_OFF) {
		if(clean_off_done == 0u) {
			AIP33624_OFF();
			clean_off_done = 1u;
		}
	}
	aip_bus_exit();
}





uint8_t LED_STATE = LED_num;

//void RGB_LED_state(void)
//{
//	switch(LED_STATE)
//	{
//		case guzhang:                               //出现故障显示红灯
//				Red_Blink();    //红色呼吸灯故障灯
//		break;
//		case LED_num:                           //正常显示水量
//			LED_Water_Wight(LED_Weight_Check());
//		break;
//		case normal:
//		break;
//		default:
//		break;
//	}

//}










/**************************/    //定时结束继续保持夜间模式开启状态
uint8_t need_led_flag = 1;  //为1则需要灯带亮，用于task任务的呼吸灯
extern uint8_t  LED_NUM_VALL_flag;
uint8_t night_change_flag = 0;
uint16_t Start_min = 0;
uint16_t End_min = 0;
uint16_t mom_min = 0;
static uint8_t last_night_state = 0xFF;     // 上次夜间模式状态
static uint8_t last_led_mode = 0xFF;        // 上次LED模式
static uint8_t last_in_night_time = 0xFF;   // 上次是否在夜间时间段内


//void apply_daytime_mode(void)
//{
//    yellow_red = 90;
//    yellow_green = 80;
//    yellow_blue = 5;
//		blue_red = 40;
//		blue_green = 180;
//		blue_blue = 200;
//    //LED_weakened = 200;
//		TMR_Enable(TMR14);
//		need_led_flag = 1;
//		Set_Indicator_Brightness(0);  // 100%亮度
//    LED_NUM_VALL_flag = 1;  // 标记需要更新灯带
//}
void apply_daytime_mode(void)
{
    // 黄色：更低亮度
    yellow_red = 55;       // 原90，降低35
    yellow_green = 45;     // 原80，降低35
    yellow_blue = 2;       // 原5，降低3
    
    // 蓝色：更低亮度
    blue_red = 15;         // 原40，降低25
    blue_green = 100;      // 原180，降低80
    blue_blue = 120;       // 原200，降低80
    
    /* 水位常亮不需要 TMR14；上电若误开，中断会按空闲把灯带冲掉 */
    if(is_red_led_flag || (clean_state != WATERPUR_IDLE)) {
        TMR_Enable(TMR14);
    }
    need_led_flag = 1;
    Set_Indicator_Brightness(0);
    LED_NUM_VALL_flag = 1;
}
void apply_night_off_mode(void)
{
    yellow_red = 0;
    yellow_green = 0;
    yellow_blue = 0;
    blue_red = 0;
    blue_green = 0;
    blue_blue = 0;
	 need_led_flag = 0;
    Set_Indicator_Brightness(1000);  // 关闭指示灯
	/* 勿置 LED_NUM_VALL_flag：OFF 时 Pump 不会写灯，置 1 只会造成空转 */
	LED_NUM_VALL_flag = 0;
}

/* 夜间全灭并真正关掉灯带芯片（告警红/清洗占用时不要调用） */
void night_led_enter_off(void)
{
	apply_night_off_mode();
	led_show_set(LED_SHOW_OFF);
	aip_bus_enter();
	AIP33624_OFF();
	aip_bus_exit();
}

void LED_ALL_Weakened(void) //减弱灯光
{
		yellow_red = 90/6;
		yellow_green = 80/6;
		yellow_blue = 5/6;
		blue_red = 40/6;
		blue_green = 180/6;
		blue_blue = 200/6;
		need_led_flag = 1;
		//APM_MINI_TMR14_Init(48000-1);
		//LED_weakened = 40;
    Set_Indicator_Brightness(700);
		LED_NUM_VALL_flag = 1;	
	
}


uint8_t is_in_night_time(void)
{
    if(End_min > Start_min)  
    {
        // 不跨天：例如 22:00 到 23:59（同一天内）
        return (mom_min >= Start_min) && (mom_min < End_min);
    }
    else  
    {
        // 跨天：例如 22:00 到 06:00（跨越午夜）
        return (mom_min >= Start_min) || (mom_min < End_min);
    }
}

void LED_switch(void)
{
    RTC_TIME_T TimeStruct;

    /* 校准关灯提示搬走水桶：只保存夜晚设定，不抢写灯带 */
    if(Calc_flag != _Cali_Null) {
        return;
    }

    RTC_ReadTime(RTC_FORMAT_BIN, &TimeStruct);

    if(night_change_flag == 0)
    {
        // 只在外部没有设置变化标志时才进行内部检测
        if(Night_Mode[0].night_state != 0)  // 夜间模式开启
        {
            mom_min = TimeStruct.hours * 60 + TimeStruct.minutes;
            
            // 判断是否在夜间时间段内
            uint8_t in_night_time = is_in_night_time();
            // 检查是否有状态变化
            if(last_night_state != Night_Mode[0].night_state || 
               last_led_mode != Night_Mode[0].led_mode ||
               last_in_night_time != in_night_time)
            {
                night_change_flag = 1;  // 有变化
                // 更新记录的状态
                last_night_state = Night_Mode[0].night_state;
                last_led_mode = Night_Mode[0].led_mode;
                last_in_night_time = in_night_time;
            }
        }
        else  // 夜间模式关闭
        {
            // 检查是否有从夜间模式切换到非夜间模式
            if(last_night_state != 0)
            {
                night_change_flag = 1;
                last_night_state = 0;
                last_led_mode = 0xFF;
                last_in_night_time = 0xFF;
            }
        }
    }
    
    // 如果有变化标志,执行相应操作
    if(night_change_flag)
    {
        /* 报警占用灯带：只更新色值意图，不抢写黄蓝；清 flag 留给消警后刷 */
        if(is_red_led_flag) {
            if(Night_Mode[0].night_state != 0) {
                if(mom_min == 0) {
                    mom_min = TimeStruct.hours * 60 + TimeStruct.minutes;
                }
                if(is_in_night_time()) {
                    if(Night_Mode[0].led_mode == 1) {
                        LED_ALL_Weakened();
                    } else {
                        apply_night_off_mode();
                    }
                } else {
                    apply_daytime_mode();
                }
            } else {
                apply_daytime_mode();
            }
            night_change_flag = 0;
            LED_NUM_VALL_flag = 1;
            return;
        }
        /* 清洗中：只改色值/时段，显示源保持 CLEAN，由 TMR14 呼吸或灭 */
        if(clean_state != WATERPUR_IDLE) {
            if(Night_Mode[0].night_state != 0) {
                if(mom_min == 0) {
                    mom_min = TimeStruct.hours * 60 + TimeStruct.minutes;
                }
                if(is_in_night_time()) {
                    if(Night_Mode[0].led_mode == 1) {
                        LED_ALL_Weakened();
                    } else {
                        apply_night_off_mode();
                    }
                } else {
                    apply_daytime_mode();
                }
            } else {
                apply_daytime_mode();
            }
            if(led_show_mode != LED_SHOW_ALARM_RED) {
                led_show_set(LED_SHOW_CLEAN);
            }
            night_change_flag = 0;
            return;
        }
        if(Night_Mode[0].night_state != 0)  // 夜间模式开启
        {
            if(mom_min == 0)  // 需要重新计算（如果是从外部触发的）
            {
                mom_min = TimeStruct.hours * 60 + TimeStruct.minutes;
            }
            
            uint8_t in_night_time = is_in_night_time();
            
            if(in_night_time)
            {
                // 在夜间时间段内
                if(Night_Mode[0].led_mode == 1)  // led_mode = 1：降低亮度
                {
                    LED_ALL_Weakened();
                    led_show_set(LED_SHOW_WATER);
                }
                else  // led_mode = 0：灯光关闭
                {
                    night_led_enter_off();
                }
            }
            else
            {
                apply_daytime_mode();
                led_show_set(LED_SHOW_WATER);
                
                // 如果正好到达结束时间，关闭夜间模式
                if(mom_min == End_min)       
                {
                    Night_Mode[0].night_state = 0;  // 关闭夜间模式
                    report_night_Raw();              // 上报
                    apply_daytime_mode();
                    led_show_set(LED_SHOW_WATER);
                }
            }
        }
        else  // 夜间模式关闭，使用白天模式
        {
            apply_daytime_mode();
            led_show_set(LED_SHOW_WATER);
        }
        
        // 清除变化标志
        night_change_flag = 0;
        LED_NUM_VALL_flag = 1; /* 下一拍按水位刷（OFF 时 Water_Wight 被模式拦住） */
        
    }
}



uint8_t night_raw[6] = {0};
void report_night_Raw(void)
{
	//APM_MINI_TMR14_Init(4800-1);
	night_raw[0] = Night_Mode[0].night_state;
	night_raw[1] = Night_Mode[0].led_mode;
	night_raw[2] = Night_Mode[0].start_hour;
	night_raw[3] = Night_Mode[0].start_min;
	night_raw[4] = Night_Mode[0].end_hour;
	night_raw[5] = Night_Mode[0].end_min;
	//GPIO_ClearBit(GPIOB, GPIO_PIN_5);//WIFi指示灯开
	mcu_dp_raw_update(DPID_NIGHT_MODE,night_raw,6); //RAW型数据上报;
}



