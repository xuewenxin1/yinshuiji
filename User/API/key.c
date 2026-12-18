#include "key.h"
#include "WaterPump.h"
#include "HX710C.h"
#include "Aip33624.h"

uint8_t key_flag;    //按键标志位
uint8_t Key_Value;    //存储按键键值

/***************按键引脚初始化*****************/
void Key_Init(void)
{
	GPIO_Config_T gpioConfig;
	RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOB);
	gpioConfig.mode = GPIO_MODE_IN;
    gpioConfig.pupd = GPIO_PUPD_PD;
    gpioConfig.pin = GPIO_PIN_4;
    GPIO_Config(GPIOB, &gpioConfig);
	
}

/*********************读取按键键值，返回键值***************/
uint8_t Key_GetSate(void)
{
	return (!GPIO_ReadInputBit(GPIOB,GPIO_PIN_4));
}


#define T_DEBOUNCE     2       // 40ms消抖（20ms*2）
#define T_LONG_PRESS   180     // 5000ms长按（20ms*250）— 重置设备
#define TIMEOUT_MS     100     // 2000ms超时（20ms*100）

unsigned char key_driver(void) 
{     
    static unsigned char key_state = 0;
    static unsigned int key_time = 0;
    unsigned char key_press, key_return = N_KEY;
 
    key_press = Key_GetSate();  // 读取按键状态
    
    switch (key_state) 
    {       
        case 0:  // 等待按键按下
            if (key_press == 0) 
            {  // 按键按下
                key_time = 0;
                key_state = 2;
            }
            break;
            
        case 2:  // 按键有效按下，检测长按
            if (key_press == 0) {  // 仍然按下
                key_time++;
                if (key_time >= T_LONG_PRESS) {  // 达到长按时间
                    key_return = L_KEY;
                    key_state = 3;  // 进入等待释放状态
                }
            } else {  // 按键释放
                key_return = S_KEY;  // 短按
                key_state = 0;
            }
            break;
            
        case 3:  // 长按已触发，等待释放
            if (key_press == 1) {  // 按键释放
                key_state = 0;  // 返回初始状态
            }
            break;
            
        default:
            key_state = 0;
            break;
    }
    
    return key_return;
}

uint8_t key_read(void)                             
{ 
    static uint8_t click_cnt = 0;         // 点击计数
    static uint16_t timer_cout = 0;       // 计时器（20ms单位）
    uint8_t key_val, result = N_KEY;      // 每次调用时初始化result

    key_val = key_driver();          // 获取按键状态
    
    // 长按直接返回L_KEY，并清空连击计数
    if (key_val == L_KEY) {
        result = L_KEY;
        click_cnt = 0;
        timer_cout = 0;
        return result;
    }
    
    // 处理短按事件（但不立即返回，等待可能的连击）
    if (key_val == S_KEY) 
    {
        click_cnt++;
        
        // 如果这是第一次按下，启动计时器
        if (click_cnt == 1) {
            timer_cout = 0;
        }
    }
    
    // 处理连击和超时逻辑
    if (click_cnt > 0) {
        timer_cout++;
        
        // 检查是否达到3次连击（在超时时间内）
        if (click_cnt >= 3) {
            result = F_KEY;  // 返回连击事件
            click_cnt = 0;
            timer_cout = 0;
            return result;
        }
        
        // 检查是否超时
        if (timer_cout >= TIMEOUT_MS) {
            // 超时后，如果有1次点击，返回短按
            if (click_cnt == 1) {
                result = S_KEY;
            }
            // 2次点击不返回任何事件
            else {
                result = N_KEY;
            }
            
            click_cnt = 0;
            timer_cout = 0;
            return result;
        }
    }
    
    // 如果没有按键事件且没有连击计数，返回N_KEY
    return result;
}


uint8_t switch_1_flag =0;   //开关按键标志位

uint8_t  SKey_num =0;    //WiFi重置标志位
uint8_t  key_mach_flag = Null_Mode;     /* 上电后由 Flash 恢复；无效则默认感应 */

/* 合法出水模式：持续/间歇/感应；否则回默认感应 */
uint8_t work_mode_sanitize(uint8_t m)
{
	if(m == continue_Mode || m == interval_Mode || m == induction_Mode) {
		return m;
	}
	return induction_Mode;
}

void work_mode_apply_restored(void)
{
	key_mach_flag = work_mode_sanitize(key_mach_flag);
	if(key_mach_flag == interval_Mode) {
		interval_state = 1;
		interval_tick = 0;
	}
}

uint32_t last_short_press_timestamp = 0; // 上一次短按的时间戳（以20ms为单位）
uint32_t current_timestamp = 0;         // 当前时间戳（20ms单位）
uint32_t time_diff = 0;
extern uint8_t LED_NUM_VALL_flag;

static void key_wifi_reset(void)
{
	USART1_Init();
	wifi_protocol_init();
	WIFI_EN(1);
	delay_ms(1000);
	mcu_reset_wifi();
	delay_ms(100);
	WIFI_EN(1);
	delay_ms(100);
}

/* 长按 5s：清本地数据 + 重置配网；紫灯提示后恢复正常灯带 */
void key_factory_reset_device(void)
{
	filter_time = 30;
	Pure_time = 90;
	Clear_time_report = 30;
	consumable_on_reset();

	weight_factory_reset_cali();
	key_mach_flag = induction_Mode;
	interval_tick = 0;
	interval_state = 1;
	/* CHANGE(Flash 事件落盘)：出厂只擦区，不写默认包；上电无标记则走默认值。 */
	Write_flag = 0;
	cal_update_percent_flag = 1;

	Night_Mode[0].night_state = 0;
	Night_Mode[0].led_mode = 1;
	Night_Mode[0].start_hour = 0;
	Night_Mode[0].start_min = 0;
	Night_Mode[0].end_hour = 0;
	Night_Mode[0].end_min = 0;
	report_night_Raw();
	mcu_dp_enum_update(DPID_WORK_MODE, key_mach_flag);
	Start_min = 0;
	End_min = 0;
	night_change_flag = 1;
 	//给模组发重置
	wifi_uart_write_frame(Factory_settings_reset, MCU_TX_VER, 0);
	

	LED_Hint_Purple_Ms(2000);
	/* 有故障→红闪；无故障→蓝黄水位（现场重判霍尔/水位，不靠边沿） */
	wifi_uart_write_frame(Factory_settings_reset, MCU_TX_VER, 0);
	key_wifi_reset();
	LED_Rearm_From_Alarm_State();
}

void Key_Check(void)
{
	Key_Value = key_read();

	current_timestamp++;
	if(current_timestamp == 0xFFFFFFFF)
	{
		current_timestamp = 0;
		last_short_press_timestamp = 0;
	}

	if(clean_state != WATERPUR_IDLE)
	{
		return;
	}
	
	switch(Key_Value)
	{
		case S_KEY:
			if(current_alarm_status != 0)
			{
				break;
			}
			time_diff = current_timestamp - last_short_press_timestamp;
			if(last_short_press_timestamp == 0 || time_diff >= 50)
			{
				last_short_press_timestamp = current_timestamp;
				if(key_mach_flag == interval_Mode)
				{
					PUMP_MODE_TURN(induction_Mode);
					mcu_dp_enum_update(DPID_WORK_MODE, 2);
				}
				else
				{
					/* 感应/持续等：短按切到间歇 */
					PUMP_MODE_TURN(interval_Mode);
					mcu_dp_enum_update(DPID_WORK_MODE, 1);
				}
			}
			break;

		case F_KEY:
			key_wifi_reset();
			last_short_press_timestamp = 0;
			break;

		case L_KEY:
			key_factory_reset_device();
			last_short_press_timestamp = 0;
			break;

		default:
			break;
	}
}


void PUMP_MODE_TURN(uint8_t state)      //用来切换时停滞一下
{
	/* 出水模式真正切换：与校准/清洗相同，清饮水窗并重新稳定，避免切泵误报喝 */
	if((state != key_mach_flag) &&
	   ((state == continue_Mode) || (state == interval_Mode) ||
	    (state == induction_Mode))) {
		reset_device_stable();
	}

		switch(state)
		{
			case continue_Mode:
				PUMP_POWER(0);
				delay_ms(1000);
				key_mach_flag = continue_Mode;  //持续模式
				Write_flag = 1; /* CHANGE(Flash 事件落盘)：模式切换结束，下一秒任务写入 */
			break;
			case interval_Mode:
				PUMP_POWER(0);
				delay_ms(1000);
				interval_state = 1;
				interval_tick = 0;
				key_mach_flag = interval_Mode;     //间歇模式
				Write_flag = 1;
				break;
			case induction_Mode:
				PUMP_POWER(0);
				delay_ms(1000);
				key_mach_flag = induction_Mode;     //感应模式
				Write_flag = 1;
			break;
			default :
				break ;	
		}


}











