#include "led.h"
#include "timer.h"
#include "mcu_api.h"
#include "wifi.h"
#include "key.h"
#include "Aip33624.h"

/**********************************************************
//	*	函数名称： LED_Init( )
//	* 功能    ： LED和WBR3引脚初始化
//	*	参数    ： PB0--LED    PB3--WBR3
//	*	返回值  :  无
***********************************************************/
void LED_Init(void)
{
		GPIO_Config_T gpioConfig;
    RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOB);
    /* LED2 GPIO configuration */
	
    gpioConfig.pin = GPIO_PIN_0 | GPIO_PIN_3|GPIO_PIN_5;
    gpioConfig.mode = GPIO_MODE_OUT;
    gpioConfig.outtype = GPIO_OUT_TYPE_PP;
    gpioConfig.speed = GPIO_SPEED_50MHz;
    gpioConfig.pupd = GPIO_PUPD_NO;
    GPIO_Config(GPIOB, &gpioConfig);
}

/* PWM 低电平亮：0=日光常亮，700=夜晚低亮，1000=熄灭（与灯带模式一致） */
#define WIFI_LED_PWM_DAY        0
#define WIFI_LED_PWM_NIGHT_LOW  700
#define WIFI_LED_PWM_OFF        PWM_MAX_BRIGHTNESS

/* 配网超时：约 10 分钟（本函数约 20ms 调一次） */
#define WIFI_LED_PAIR_TIMEOUT   30000
#define WIFI_LED_BLINK_TICKS    10
/* 上电连续约 200ms 配网态才重置，避免模组先报配网再连回已绑定设备 */
#define WIFI_LED_BOOT_PAIR_NEED 10

static uint16_t wifi_led_mode_on_pwm(void)
{
    if(Night_Mode[0].night_state != 0 && is_in_night_time())
    {
        if(Night_Mode[0].led_mode == 1)
            return WIFI_LED_PWM_NIGHT_LOW;
        return WIFI_LED_PWM_OFF; /* 夜晚关灯：指示灯一并熄灭 */
    }
    return WIFI_LED_PWM_DAY;
}

static uint8_t wifi_led_is_pairing(uint8_t st)
{
    return (st == SMART_CONFIG_STATE ||
            st == AP_STATE ||
            st == SMART_AND_AP_STATE);
}

static uint8_t wifi_led_is_online(uint8_t st)
{
    /* 连上路由 / 连上云 都算配网成功，常亮（亮度跟灯光模式） */
    return (st == WIFI_CONNECTED || st == WIFI_CONN_CLOUD);
}

/***************WIFI指示灯PWM控制*********************/
void WIFI_LED(uint8_t wifi_work_state)
{
    static uint16_t timeout_counter = 0;
    static uint8_t blink_timer = 0;
    static uint8_t is_blink_on = 0;
    static uint8_t prev_state = 0xFF;
    static uint8_t pair_timed_out = 0;
    static uint8_t boot_pair_reset_done = 0;
    static uint8_t boot_pair_hits = 0;

    /* 上电仅一次：连续多次配网态才重置；已绑定态直接结束观察 */
    if(!boot_pair_reset_done)
    {
        if(wifi_led_is_pairing(wifi_work_state))
        {
            if(boot_pair_hits < 255u) {
                boot_pair_hits++;
            }
            if(boot_pair_hits >= WIFI_LED_BOOT_PAIR_NEED)
            {
                boot_pair_reset_done = 1;
                mcu_reset_wifi();
            }
        }
        else if(wifi_led_is_online(wifi_work_state) ||
                wifi_work_state == WIFI_NOT_CONNECTED)
        {
            boot_pair_reset_done = 1;
            boot_pair_hits = 0;
        }
        else
        {
            boot_pair_hits = 0;
        }
    }

    if(prev_state != wifi_work_state)
    {
        timeout_counter = 0;
        blink_timer = 0;
        is_blink_on = 0;
        if(!wifi_led_is_pairing(wifi_work_state) &&
           wifi_work_state != WIFI_NOT_CONNECTED)
        {
            pair_timed_out = 0;
        }
        if(wifi_led_is_pairing(wifi_work_state))
        {
            /* 进入配网：先亮一下再闪 */
            Set_Indicator_Brightness(WIFI_LED_PWM_DAY);
        }
        else if(wifi_led_is_online(wifi_work_state) ||
                wifi_work_state == WIFI_SATE_UNKNOW ||
                wifi_work_state == WIFI_LOW_POWER)
        {
            /* 上电未知/低功耗：先常亮，等模组报真实状态再切闪/灭 */
            Set_Indicator_Brightness(wifi_led_mode_on_pwm());
            if(wifi_led_is_online(wifi_work_state))
            {
                mcu_dp_bool_update(DPID_SWITCH, !switch_1_flag);
                mcu_dp_enum_update(DPID_WORK_MODE, key_mach_flag);
            }
        }
        prev_state = wifi_work_state;
    }

    switch(wifi_work_state)
    {
        case AP_STATE:
        case SMART_CONFIG_STATE:
        case SMART_AND_AP_STATE:
            if(pair_timed_out)
            {
                Set_Indicator_Brightness(WIFI_LED_PWM_OFF);
                break;
            }
            timeout_counter++;
            if(timeout_counter >= WIFI_LED_PAIR_TIMEOUT)
            {
                /* 配网超时：熄灭（并关闭模组使能，与原逻辑一致） */
                pair_timed_out = 1;
                WIFI_EN(0);
                Set_Indicator_Brightness(WIFI_LED_PWM_OFF);
                break;
            }
            blink_timer++;
            if(blink_timer >= WIFI_LED_BLINK_TICKS)
            {
                blink_timer = 0;
                is_blink_on = !is_blink_on;
                /* 配网闪烁用日光亮度，保证可见 */
                Set_Indicator_Brightness(is_blink_on ? WIFI_LED_PWM_DAY : WIFI_LED_PWM_OFF);
            }
            break;

        case WIFI_NOT_CONNECTED:
            /* 已配过但未连上路由：继续闪，超时只关灯不强制杀模组（避免已绑定设备突然失联） */
            if(pair_timed_out)
            {
                Set_Indicator_Brightness(WIFI_LED_PWM_OFF);
                break;
            }
            timeout_counter++;
            if(timeout_counter >= WIFI_LED_PAIR_TIMEOUT)
            {
                pair_timed_out = 1;
                Set_Indicator_Brightness(WIFI_LED_PWM_OFF);
                break;
            }
            blink_timer++;
            if(blink_timer >= WIFI_LED_BLINK_TICKS)
            {
                blink_timer = 0;
                is_blink_on = !is_blink_on;
                Set_Indicator_Brightness(is_blink_on ? WIFI_LED_PWM_DAY : WIFI_LED_PWM_OFF);
            }
            break;

        case WIFI_CONNECTED:
        case WIFI_CONN_CLOUD:
            /* 成功：常亮，亮度跟日光/夜晚低亮/夜晚关灯 */
            Set_Indicator_Brightness(wifi_led_mode_on_pwm());
            break;

        case WIFI_SATE_UNKNOW:
        case WIFI_LOW_POWER:
        default:
            /* 上电初期模组未报状态：保持常亮，不要灭掉 */
            Set_Indicator_Brightness(wifi_led_mode_on_pwm());
            break;
    }
}

/**********************************************************
//	*	函数名称： WIFI_EN(uint8_t )
//	* 功能    ： WBR3 使能引脚
//	*	参数    ： 0失能  1使能 
//	*	返回值  :  无
***********************************************************/

void WIFI_EN(uint8_t vall)
{
		if(vall == 0)
			GPIO_WriteBitValue(GPIOB,GPIO_PIN_3,Bit_RESET);
		else
			GPIO_WriteBitValue(GPIOB,GPIO_PIN_3,Bit_SET);
}

/**********************************************************
//	*	函数名称： LED_Control(uint8_t )
//	* 功能    ： LED 使能引脚
//	*	参数    ： 0关灯  1开灯 
//	*	返回值  :  无
***********************************************************/
void LED_Control(uint8_t val)
{
	if(val == 0)
		GPIO_WriteBitValue(GPIOB,GPIO_PIN_0,Bit_SET);
	else
		GPIO_WriteBitValue(GPIOB,GPIO_PIN_0,Bit_RESET);
}

/**********************************************************
//	*	函数名称： LED_Blink( )
//	* 功能    ： LED 闪烁,利用定时器中断计数 
//	*	参数    ： 无  
//	*	返回值  :  无
***********************************************************/
//void LED_Blink(void)
//{

//	if(led_tick >= 2)
//	{
//		LED_Control(0);
//		led_tick = 0;
//	}
//	else
//	LED_Control(1);

//}
