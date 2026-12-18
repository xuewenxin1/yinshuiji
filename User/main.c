#include "Board.h"
#include "stdio.h"
#include "usart.h"
#include "delay.h"
#include "Aip33624.h"
#include "WaterPump.h"
#include "HX710C.h"
#include "wifi.h"
#include "ADC.h"
#include "timer.h"
#include "led.h"
#include "RTC.h"
#include "key.h"
#include "flash.h"
#include "main.h"
#include "uart_cmd.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "list.h"

static TaskHandle_t xHandleTaskKeyToggle = NULL;
static TaskHandle_t xHandleTaskWeightTest = NULL;
static TaskHandle_t xHandleTaskJudgeTest = NULL;
static TaskHandle_t xHandleTaskTaskTest = NULL;
static void UserTaskCreate(void);

void vTaskKeyToggle(void* pvParameters);
void vTaskAWeightTest(void* pvParameters);
void vTaskAJudgeTest(void* pvParameters);
void vTaskTest(void* pvParameters);

int main(void)
{
	SCB->VTOR = FMC_BASE | 0x1800;
	USART1_Init();
	USART2_Init();
	LED_Init();
	AIP_GPIO_Init();
	AIP33624_Init();
	LED_Control(1);
	/* 颜色已是日光默认；完整 apply 等 TMR 初始化后再做 */
	delay_ms(200);

	Waterpump_Init();
	wifi_protocol_init();
	HX710C_Init();
	APM_MINI_TMR14_Init(4800-1);
	TMR3_PWM_Init();
	APM_MINI_TMR6_Init();

	RTC_Init();
	DMA_Init();
	ADC_Init();
	ADC_StartConversion();

	WIFI_EN(1);
	Key_Init();

	Read_B_K_Cali();
	consumable_flash_load(); /* 耗材独立 Flash，覆盖称重记录里的旧天数镜像 */
	weight_default_span_sync(); /* 未校准：立刻用活秤估一版水量% */
	if(weight_default_span_active()) {
		cal_update_percent_flag = 1; /* 启动后马上报一版 DP116 */
	}
	
	/* 上电灯带/WiFi 指示灯与日光模式一致，WiFi 灯先常亮 */
	apply_daytime_mode();
	Set_Indicator_Brightness(0); /* PWM 0=亮 */
	alarm_power_on_check(); /* 上电先无故障并点水位灯，调度后再检缺水/滤芯 */
	UserTaskCreate();
	printf("\r\nboot %s pct=%d def=%u\r\n",
	       MCU_VER,
	       (int)current_percent,
	       (unsigned)weight_default_span_active());
	vTaskStartScheduler();
}

static void UserTaskCreate(void)
{
	xTaskCreate(vTaskKeyToggle, "TaskKeyToggle", 128, NULL, 3, &xHandleTaskKeyToggle);
	xTaskCreate(vTaskAWeightTest, "TaskWeightTest", 128, NULL, 2, &xHandleTaskWeightTest);
	xTaskCreate(vTaskAJudgeTest, "TaskJudgeTest", 128, NULL, 1, &xHandleTaskJudgeTest);
	xTaskCreate(vTaskTest, "vTaskTest", 128, NULL, 0, &xHandleTaskTaskTest);
}

void vTaskKeyToggle(void* pvParameters)
{
	while(1) {
		wifi_uart_service();
		WIFI_LED(mcu_get_wifi_work_state());
		Key_Check();
		led_strip_service();
		vTaskDelay(20);
	}
}
extern uint8_t g_2min_refresh_flag;
extern uint8_t Storage_flag;
extern uint8_t clean_module_flag;
void vTaskAWeightTest(void* pvParameters)
{
	while(1) {
		uart_cmd_poll(); /* USART2 校准命令 */
		weight_default_span_sync(); /* 未校准：活秤刷新库存/% */
		Calc_flash();
		Pump_Logic();
		Timer_Cali_pump();
		timer_day_report();
		evap_inventory_poll(); /* 蒸发 pending：正常则扣 1h 并清位 */
		
		/* 2 分钟刷新：真正画完再清标志，避免提前消费 */
		if (g_2min_refresh_flag) {
				if (Calc_flag == _Cali_Null &&
						led_show_get() == LED_SHOW_WATER &&
						!is_red_led_flag &&
						clean_state == WATERPUR_IDLE &&
						Storage_flag == 0u &&
						clean_module_flag == 0u &&
						(alarm_need_red_led(current_alarm_status) == 0u))
						{
								LED_NUM_VALL = LED_Weight_Check();
								LED_Water_Wight(LED_NUM_VALL);
								g_2min_refresh_flag = 0;
						}
		}
		vTaskDelay(900);
	}
} 
void vTaskAJudgeTest(void* pvParameters)
{
	while(1) {
		LED_switch();
		Write_K_B_clac(); /* CHANGE(Flash 事件落盘)：消费事件 Write_flag，清洗中会推迟 */
		ADC_Cali_Water_pur();
		ADC_Pump_Sense_Debug_Poll(); /* 临时：PA0 泵在位电压，量完关 DBG_PUMP_ADC_PRINT */
		alarm_poll();                /* 滤芯/缺水：1s×3≈3s 确认报警与恢复 */
		pump_absent_detect_poll();   /* 泵 0x10：缺泵 V<0.18 x5；V>0.25 x5恢复 */
		vTaskDelay(1000);
	}
}

/* 校准结束后立刻按缓存重量刷新一次 % 并上报（空载%可为0，也要清 flag） */
void cal_update(void)
{
	LED_Weight_Check();
	mcu_dp_value_update(DPID_REMAIN_WATER_PER, percent_dp_value());
	cal_update_percent_flag = 0;
}

/*
 * 饮水任务：称重/清洗中不采。缺水、无滤芯仍采。周期 500ms。
 * 采样节拍由 DRINK_ALG_VER 决定（V8=2s / V9=5s）。
 */
extern uint8_t s_is_stable;
extern volatile uint32_t g_hx_dout_to_cnt;
void vTaskTest(void* pvParameters)
{
	while(1) {
		if(cal_update_percent_flag == 1) {
			cal_update();
		}
		{
			static uint8_t last_drink_gate = 0xFF;
			static uint8_t hb_div = 0;
			uint8_t drink_gate = 0;

			if(Calc_flag != _Cali_Null) {
				drink_gate = 1;
			} else if(clean_state != WATERPUR_IDLE) {
				drink_gate = 2;
			}
#if DBG_DRINK_PRINT
			if(drink_gate != last_drink_gate) {
				printf("[DRINK] gate=%u (0=run 1=cali 2=clean)\r\n",
				       (unsigned)drink_gate);
				last_drink_gate = drink_gate;
			}
			/* ~10s 心跳：HB 停 → 卡在本圈采样；HB 有但无 DRINK → gate/!ready/!stb */
			if(++hb_div >= 20u) {
				hb_div = 0;
				printf("[HB] gate=%u ready=%u stb=%u mode=%u clean=%u cali=%u hx_to=%lu ver=%d\r\n",
				       (unsigned)drink_gate,
				       (unsigned)g_weight_calibration_ready,
				       (unsigned)s_is_stable,
				       (unsigned)key_mach_flag,
				       (unsigned)clean_state,
				       (unsigned)Calc_flag,
				       (unsigned long)g_hx_dout_to_cnt,
				       (int)DRINK_ALG_VER);
			}
#endif
			if(drink_gate != 0) {
				vTaskDelay(500);
				continue;
			}
		}
		if(g_weight_calibration_ready && !s_is_stable)
		{
				 check_device_stable();
		}
		else if(g_weight_calibration_ready && s_is_stable)
		{
			new_drink_detection();
		}
#if DBG_DRINK_PRINT
		{
			static uint8_t told_nready = 0;
			if(!g_weight_calibration_ready) {
				if(!told_nready) {
					printf("[DRINK] skip !ready\r\n");
					told_nready = 1;
				}
			} else {
				told_nready = 0;
			}
		}
#endif
		
		vTaskDelay(500);
	}
}
