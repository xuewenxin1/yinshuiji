#include "WaterPump.h"
#include "timer.h"
#include "RTC.h"
#include "key.h"
#include "LED.h"
#include "ADC.h"
#include "HX710C.h"
#include "Aip33624.h"
#include "flash.h"
#include "main.h"

uint8_t last_alarm_status = 0xFF;  // 记录上次故障状态
uint8_t current_alarm_status = 0;          // 当前故障状态（内部位或，上报时拆开）

/*
 * 泵故障 0x10（仅应开泵 PA12=1 时检测）：
 *   V < 0.18 连续 5 次 → 置位；V > 0.25 连续 5 次 → 清除
 *   0.18~0.25V 死区只清空两侧计数，不改变当前状态
 * 关泵：清计数，不改 abs（正常停泵不报）
 */
/* 0x10 miss-only: live V, <0.18 x5 set / >0.25 x5 clear; PA12=0 reset cnt */
#define PUMP_MISS_SET_THR_V    0.18f
#define PUMP_MISS_CLEAR_THR_V  0.25f
#define PUMP_MISS_SET_NEED     5u
#define PUMP_MISS_CLEAR_NEED   5u
/* 滤芯/缺水：与 Judge 任务 1s 同频，连续 3 次≈3s 确认报警与恢复 */
#define ALARM_CONFIRM_NEED  3u
/* 低水确认后持续 12 小时仍未加水：本次上电周期内有效，重启清零。 */
#define LOW_WATER_TIMEOUT_SEC (12u * 60u * 60u)

static uint8_t s_pump_absent = 0;
static uint8_t s_pump_set_n = 0u;
static uint8_t s_pump_clr_n = 0u;
/* 校准中已把缺泵报成 no_pump(0x100)。退出校准后补报一次正常故障码。 */
static uint8_t s_cali_reported_nopump = 0u;

static void pump_cnt_reset(void)
{
	s_pump_set_n = 0u;
	s_pump_clr_n = 0u;
}

#if 0
	return c;}  /* 应开且 V<阈值 连续计数 */
    /* 应开且 V≥门槛 连续计数 */
#endif
static uint8_t s_filt_miss_n = 0;
static uint8_t s_filt_ok_n = 0;
static uint8_t s_water_miss_n = 0;
static uint8_t s_water_ok_n = 0;
/* 低水超时不占用 current_alarm_status 的新 bit，避免与真实泵 0x10 冲突。 */
static uint32_t s_low_water_sec = 0u;
static uint8_t s_low_water_timeout = 0u;
static uint8_t s_last_reported_low_water_timeout = 0u;

static void alarm_debounce_reset(void)
{
	s_filt_miss_n = 0;
	s_filt_ok_n = 0;
	s_water_miss_n = 0;
	s_water_ok_n = 0;
}

static void low_water_timeout_reset(void)
{
	s_low_water_sec = 0u;
	s_low_water_timeout = 0u;
}

static void low_water_timeout_tick(void)
{
	if(s_low_water_timeout != 0u) {
		return;
	}
	if(s_low_water_sec < LOW_WATER_TIMEOUT_SEC) {
		s_low_water_sec++;
	}
	if(s_low_water_sec >= LOW_WATER_TIMEOUT_SEC) {
		s_low_water_timeout = 1u;
	}
}

/* 事件同步后按当前位图灌满计数，避免下一拍消抖把刚同步的状态冲掉 */
static void alarm_debounce_seed_from_status(uint8_t alarm)
{
	if((alarm & ALARM_BIT_FILTER) != 0u) {
		s_filt_miss_n = ALARM_CONFIRM_NEED;
		s_filt_ok_n = 0;
	} else {
		s_filt_ok_n = ALARM_CONFIRM_NEED;
		s_filt_miss_n = 0;
	}
	if((alarm & ALARM_BIT_LOW_WATER) != 0u) {
		s_water_miss_n = ALARM_CONFIRM_NEED;
		s_water_ok_n = 0;
	} else {
		s_water_ok_n = ALARM_CONFIRM_NEED;
		s_water_miss_n = 0;
	}
}

uint8_t pump_absent_get(void)
{
	return s_pump_absent;
}

/* 滤芯/泵缺失或低水超时才红呼吸；普通缺水 0x04 不红 */
uint8_t alarm_need_red_led(uint8_t alarm)
{
	return (((alarm & ALARM_BITS_NEED_RED) != 0u) ||
	        (s_low_water_timeout != 0u)) ? 1u : 0u;
}

/*
 * DP101：无故障报 0；多故障时分别上报各单码，不发组合值。
 * 缺泵一律 no_pump(0x100)。12h 低水超时仍报 0x10。
 * 缺泵优先于滤芯：同时缺失只报缺泵，避免后报滤芯盖住 App 显示。
 * 校准中缺泵时这次不上报缺水，内部缺水位不改。
 */
void alarm_dp_report(uint8_t alarm)
{
	uint8_t cali_nopump =
		((Calc_flag != _Cali_Null) && (s_pump_absent != 0u)) ? 1u : 0u;
	uint8_t pump_miss = ((alarm & ALARM_BIT_PUMP) != 0u) ? 1u : 0u;

	if((alarm == 0u) && (s_low_water_timeout == 0u) && (cali_nopump == 0u)) {
		mcu_dp_fault_update(DPID_ALARM_INFO, 0);
		return;
	}
	if((cali_nopump == 0u) &&
	   ((alarm & ALARM_BIT_LOW_WATER) != 0u) &&
	   (s_low_water_timeout == 0u)) {
		mcu_dp_fault_update(DPID_ALARM_INFO, ALARM_BIT_LOW_WATER);
	}
	if(s_low_water_timeout != 0u) {
		mcu_dp_fault_update(DPID_ALARM_INFO, ALARM_BIT_PUMP);
	}
	/* 无缺泵才报滤芯；有缺泵时只报 no_pump（最后上报，优先显示） */
	if((pump_miss == 0u) && ((alarm & ALARM_BIT_FILTER) != 0u)) {
		mcu_dp_fault_update(DPID_ALARM_INFO, ALARM_BIT_FILTER);
	}
	if(pump_miss != 0u) {
		mcu_dp_fault_update(DPID_ALARM_INFO, ALARM_FAULT_NO_PUMP);
	}
}

// 保存清洗前的灯光模式
uint8_t led_mode = 0;
extern uint16_t mom_min;
// 保存当前灯光模式（未到夜间时段记为日光）
void Save_Current_LED_Mode(void)
{
	RTC_TIME_T TimeStruct;

	RTC_ReadTime(RTC_FORMAT_BIN, &TimeStruct);
	mom_min = (uint16_t)(TimeStruct.hours * 60u + TimeStruct.minutes);

	if(Night_Mode[0].night_state != 0u && is_in_night_time()) {
		if(Night_Mode[0].led_mode == 1) {
			led_mode = 1;  /* 夜间低亮 */
		} else {
			led_mode = 2;  /* 夜间关灯 */
		}
	} else {
		led_mode = 0;  /* 日光（含：夜间已预设但未到点） */
	}
}

/*
 * 清洗结束：按「当前」夜晚设定恢复，不沿用进清洗时的快照
 * （清洗跨越 15:50 等边界后，结束应以此时段为准）
 */

	/* 清洗显示：滤芯/泵/低水超时红呼吸优先；普通缺水走清洗呼吸 */
static void led_apply_clean_or_alarm(void)
{
	TMR_Enable(TMR14);
	if(alarm_need_red_led(current_alarm_status) != 0u) {
		is_red_led_flag = 1;
		led_show_set(LED_SHOW_ALARM_RED);
	} else {
		is_red_led_flag = 0;
		led_show_set(LED_SHOW_CLEAN);
	}
}

/*
 * 退红灯后同拍恢复灯带（对齐 clean_exit）：
 * 清红呼吸命令 → ambient（含夜晚低亮/关灯）→ WATER 则立刻画水位（含档0全黄）。
 * 不强制日光；SHOW_OFF 保持灭，不置 flag 以免后面误点亮。
 */
static void alarm_exit_restore_led(void)
{
	uint8_t ledn;

	is_red_led_flag = 0;
	g_led_strip_cmd = LED_STRIP_CMD_NONE;
	TMR_Disable(TMR14);
	led_show_enter_ambient();

	if(led_show_get() == LED_SHOW_OFF) {
		LED_NUM_VALL_flag = 0;
		return;
	}

	if(led_show_get() != LED_SHOW_WATER) {
		LED_NUM_VALL_flag = 1;
		return;
	}

	/* 档位无效时补库存档；缺水保持 0（全黄） */
	if(LED_NUM_VALL == 0xFFu) {
		if(g_weight_calibration_ready) {
			ledn = LED_Weight_Check();
			LED_NUM_VALL = ledn;
		}
	} else if((LED_NUM_VALL == 0u) && g_weight_calibration_ready &&
	          ((current_alarm_status & ALARM_BIT_LOW_WATER) == 0u)) {
		/* 非缺水却缓存为 0：再读一次避免误黄 */
		ledn = LED_Weight_Check();
		if(ledn != 0u) {
			LED_NUM_VALL = ledn;
		}
	}

	if(LED_NUM_VALL != 0xFFu) {
		LED_Water_Wight(LED_NUM_VALL); /* 含 0=全黄 */
		LED_NUM_VALL_flag = 0;
	} else {
		LED_NUM_VALL_flag = 1;
	}
}

/* 校准结束/恢复出厂：即时同步故障 DP（事件路径，消抖灌满与状态一致）。 */
void LED_Rearm_From_Alarm_State(void)
{
	uint8_t alarm = 0;
	uint8_t led_num = LED_NUM_VALL;

	if(Calc_flag != _Cali_Null) {
		is_red_led_flag = 0;
		g_led_strip_cmd = LED_STRIP_CMD_NONE;
		led_show_set(LED_SHOW_OFF);
		AIP33624_OFF();
		return;
	}

	if(DRINK_HALL() != 0) {
		alarm |= ALARM_BIT_FILTER;
	}
	led_num = LED_Weight_Check();
	LED_NUM_VALL = led_num;
	/* 事件重判时若当前库存已恢复或无有效库存，结束本次低水超时状态。 */
	if((g_weight_calibration_ready == 0u) || (led_num != 0u)) {
		low_water_timeout_reset();
	}
	if(g_weight_calibration_ready && (led_num == 0u)) {
		alarm |= ALARM_BIT_LOW_WATER;
	}
	if(s_pump_absent != 0u) {
		alarm |= ALARM_BIT_PUMP;
	}

	current_alarm_status = alarm;
	last_alarm_status = alarm;
	alarm_debounce_seed_from_status(alarm);
	alarm_dp_report(alarm);
	/* 事件路径已经按当前状态同步 App，避免下一轮重复上报超时态。 */
	s_last_reported_low_water_timeout = s_low_water_timeout;

	if(clean_state != WATERPUR_IDLE) {
		led_apply_clean_or_alarm();
		return;
	}

	if(alarm_need_red_led(alarm) != 0u) {
		is_red_led_flag = 1;
		led_show_set(LED_SHOW_ALARM_RED);
		TMR_Enable(TMR14);
		return;
	}

	/* 无红故障（可仍有缺水）：ambient + 水位/全黄 */
	alarm_exit_restore_led();
}

/* 故障边沿上报 App；校准中不切灯；清洗中红灯优先于清洗呼吸。
 * 普通缺水 App 报 0x04、本机全黄；低水持续 12h 后 App 报 0x10 并红呼吸。 */
void alarm_status_notify(void)
{
	uint8_t alarm_changed = (current_alarm_status != last_alarm_status) ? 1u : 0u;
	uint8_t timeout_changed =
		(s_low_water_timeout != s_last_reported_low_water_timeout) ? 1u : 0u;
	uint8_t changed = alarm_changed;
	uint8_t need_red = alarm_need_red_led(current_alarm_status);

	/* 低水恢复先等低水消抖清位，避免超时态刚退出就短暂回报 0x04。 */
	if(timeout_changed &&
	   ((s_low_water_timeout != 0u) ||
	    ((current_alarm_status & ALARM_BIT_LOW_WATER) == 0u))) {
		changed = 1u;
	}

	if(changed) {
		alarm_dp_report(current_alarm_status);
#if DBG_EVT_PRINT
		printf("[ALM] 0x%02X -> 0x%02X cali=%d clean=%d pump_abs=%u\r\n",
		       (int)last_alarm_status, (int)current_alarm_status,
		       (int)(Calc_flag != _Cali_Null),
		       (int)(clean_state != WATERPUR_IDLE),
		       (unsigned)s_pump_absent);
#endif
		last_alarm_status = current_alarm_status;
		if((s_low_water_timeout != 0u) ||
		   ((current_alarm_status & ALARM_BIT_LOW_WATER) == 0u)) {
			s_last_reported_low_water_timeout = s_low_water_timeout;
		}
	}

	if(Calc_flag != _Cali_Null) {
		return;
	}
	if(clean_state != WATERPUR_IDLE) {
		led_apply_clean_or_alarm();
		return;
	}

	if(need_red != 0u) {
		is_red_led_flag = 1;
		led_show_set(LED_SHOW_ALARM_RED);
		TMR_Enable(TMR14);
		return;
	}

	/* 无红：退红或边沿后恢复水位（含缺水全黄） */
	if(changed || (is_red_led_flag != 0u)) {
		alarm_exit_restore_led();
	}
}

/* 上电只点水位灯、先报无故障。缺水/滤芯由 alarm_poll 周期确认 */
void alarm_power_on_check(void)
{
	current_alarm_status = 0;
	last_alarm_status = 0;
	s_pump_absent = 0;
	pump_cnt_reset();
	alarm_debounce_reset();
	low_water_timeout_reset();
	s_last_reported_low_water_timeout = 0u;
	is_red_led_flag = 0;
	TMR_Disable(TMR14);
	led_show_set(LED_SHOW_WATER);
	LED_NUM_VALL = LED_Weight_Check();
	LED_Water_Wight(LED_NUM_VALL);
	LED_NUM_VALL_flag = 0;
	mcu_dp_fault_update(DPID_ALARM_INFO, 0);
}

/*
 * 滤芯 + 缺水统一周期检测（约 1s 调一次）：
 * 各连续 ALARM_CONFIRM_NEED(3) 次同态才改位并经 notify 报 App / 切红灯或水位灯。
 */
void alarm_poll(void)
{
	uint8_t next;
	uint8_t ledn = 0;

	if(Calc_flag != _Cali_Null) {
		return;
	}

	next = current_alarm_status;

	/* —— 滤芯（PA4）消抖 —— */
	if(DRINK_HALL() != 0) {
		/* 通知饮水模块（V8 清 drink；V9 空操作）；报警消抖不变 */
		drink_on_filter_absent();
		s_filt_ok_n = 0;
		if(s_filt_miss_n < 255u) {
			s_filt_miss_n++;
		}
		if(s_filt_miss_n >= ALARM_CONFIRM_NEED) {
			next |= ALARM_BIT_FILTER;
		}
	} else {
		s_filt_miss_n = 0;
		if(s_filt_ok_n < 255u) {
			s_filt_ok_n++;
		}
		if(s_filt_ok_n >= ALARM_CONFIRM_NEED) {
			next &= (uint8_t)~ALARM_BIT_FILTER;
		}
	}

	/* —— 缺水（库存灯档）消抖：App 0x04；本机全黄；持续12h后转0x10红呼吸 —— */
	/* 缺水消抖：已校准 / 默认量程未校准 都报（灯档 0 → 0x04） */
	if(g_weight_calibration_ready) {
		ledn = LED_Weight_Check();
		if(ledn == 0u) {
			s_water_ok_n = 0;
			if(s_water_miss_n < 255u) {
				s_water_miss_n++;
			}
			if(s_water_miss_n >= ALARM_CONFIRM_NEED) {
				next |= ALARM_BIT_LOW_WATER;
				low_water_timeout_tick();
			}
			/* 缓存档 0；无红故障时刷全黄 */
			LED_NUM_VALL = 0u;
			if((clean_state == WATERPUR_IDLE) &&
			   (alarm_need_red_led(next) == 0u)) {
				LED_NUM_VALL_flag = 1;
			}
		} else {
			s_water_miss_n = 0;
			if(s_water_ok_n < 255u) {
				s_water_ok_n++;
			}
			if(s_water_ok_n >= ALARM_CONFIRM_NEED) {
				next &= (uint8_t)~ALARM_BIT_LOW_WATER;
				low_water_timeout_reset();
			}
			if((clean_state == WATERPUR_IDLE) && (ledn != LED_NUM_VALL) &&
			   (alarm_need_red_led(next) == 0u)) {
				LED_NUM_VALL = ledn;
				LED_NUM_VALL_flag = 1;
			} else if(ledn != LED_NUM_VALL) {
				LED_NUM_VALL = ledn; /* 红灯期间仍更新缓存，退红后正确 */
			}
		}
	} else {
		s_water_miss_n = 0;
		s_water_ok_n = 0;
		next &= (uint8_t)~ALARM_BIT_LOW_WATER;
		low_water_timeout_reset();
	}

	/* 泵缺失位由 pump_absent_detect_poll 维护，此处保留 */
	if(s_pump_absent != 0u) {
		next |= ALARM_BIT_PUMP;
	} else {
		next &= (uint8_t)~ALARM_BIT_PUMP;
	}

	current_alarm_status = next;
	alarm_status_notify();
}

/*
 * PA0 -> 0x10 miss-only (~1s live sample):
 *   V < 0.18 consecutive x5 -> set; V > 0.25 consecutive x5 -> clear.
 * May stack with low-water 0x04 or low-water timeout (App also uses 0x10).
 * PA12=0: reset cnt only.
 */
void pump_absent_detect_poll(void)
{
	uint16_t raw;
	float v;
	uint8_t prev;
	uint8_t pump_on;
#if DBG_PUMP_ADC_PRINT
	const char *br = "?";
	int v_i;
	int v_f;
#endif

	ADC_Pump_Sense_Read(&raw, &v);
	prev = s_pump_absent;
	pump_on = (GPIO_ReadInputBit(GPIOA, GPIO_PIN_12) != Bit_RESET) ? 1u : 0u;

	if(pump_on == 0u) {
		pump_cnt_reset();
#if DBG_PUMP_ADC_PRINT
		br = "off";
		goto pump_dbg_print;
#else
		goto pump_status_apply;
#endif
	}

	if(v < PUMP_MISS_SET_THR_V) {
		s_pump_clr_n = 0u;
		if(s_pump_absent == 0u) {
			if(s_pump_set_n < 0xFFu) {
				s_pump_set_n++;
			}
			if(s_pump_set_n >= PUMP_MISS_SET_NEED) {
				s_pump_absent = 1u;
				s_pump_set_n = 0u;
#if DBG_EVT_PRINT || DBG_PUMP_ADC_PRINT
				printf("[PUMP] MISS set\r\n");
#endif
			}
		} else {
			s_pump_set_n = 0u;
		}
#if DBG_PUMP_ADC_PRINT
		br = "miss";
#endif
	} else if(v > PUMP_MISS_CLEAR_THR_V) {
		s_pump_set_n = 0u;
		if(s_pump_absent != 0u) {
			if(s_pump_clr_n < 0xFFu) {
				s_pump_clr_n++;
			}
			if(s_pump_clr_n >= PUMP_MISS_CLEAR_NEED) {
				s_pump_absent = 0u;
				s_pump_clr_n = 0u;
#if DBG_EVT_PRINT || DBG_PUMP_ADC_PRINT
				printf("[PUMP] MISS clear\r\n");
#endif
			}
		} else {
			s_pump_clr_n = 0u;
		}
#if DBG_PUMP_ADC_PRINT
		br = "ok";
#endif
	} else {
		/* 滞回死区：不向任一方向累计，保持当前缺泵状态。 */
		s_pump_set_n = 0u;
		s_pump_clr_n = 0u;
#if DBG_PUMP_ADC_PRINT
		br = "dead";
#endif
	}

#if DBG_PUMP_ADC_PRINT
pump_dbg_print:
	v_i = (int)v;
	v_f = (int)((v - (float)v_i) * 100.0f);
	if(v_f < 0) {
		v_f = -v_f;
	}
	printf("[PUMP] raw=%u V=%d.%02d on=%u br=%s set=%u clr=%u abs=%u alm=0x%02X\r\n",
	       (unsigned)raw, v_i, v_f, (unsigned)pump_on, br,
	       (unsigned)s_pump_set_n, (unsigned)s_pump_clr_n,
	       (unsigned)s_pump_absent, (unsigned)current_alarm_status);
#endif

pump_status_apply:
	if(s_pump_absent != prev) {
		if(s_pump_absent != 0u) {
			current_alarm_status |= ALARM_BIT_PUMP;
		} else {
			current_alarm_status &= (uint8_t)~ALARM_BIT_PUMP;
		}
		alarm_status_notify();
	} else if((Calc_flag != _Cali_Null) && (s_pump_absent != 0u) &&
	          (s_cali_reported_nopump == 0u)) {
		/* 进校准前已缺泵、故障位没变：补报一次 no_pump，不报缺水 */
		alarm_dp_report(current_alarm_status);
	}
	if((Calc_flag != _Cali_Null) && (s_pump_absent != 0u)) {
		s_cali_reported_nopump = 1u;
	} else {
		s_cali_reported_nopump = 0u;
	}
}

void Restore_LED_State(void)
{
	clean_breath_val = 0;
	clean_breath_dir = 0;

	/* 滤芯/泵/低水超时红呼吸；普通缺水不红 */
	if(alarm_need_red_led(current_alarm_status) != 0u) {
		is_red_led_flag = 1;
		led_show_set(LED_SHOW_ALARM_RED);
		TMR_Enable(TMR14);
		return;
	}

	is_red_led_flag = 0;
	led_show_enter_ambient();

	/* 档 0 也要画（全黄），避免芯片停在全黑 */
	if(led_show_get() == LED_SHOW_WATER && LED_NUM_VALL != 0xFFu) {
		LED_Water_Wight(LED_NUM_VALL);
		LED_NUM_VALL_flag = 0;
	} else if(led_show_get() == LED_SHOW_OFF) {
		LED_NUM_VALL_flag = 0;
	} else {
		LED_NUM_VALL_flag = 1;
	}
}

/*
 * 清洗退出统一恢复灯带（成功 / 过压失败 / App 取消）：
 * 先 IDLE + 清刷灯命令 + 关 TMR14，再 Restore；
 * 水位模式用现成 LED_NUM_VALL 重画，不算库存、不改 %。
 */
void clean_exit_restore_led(void)
{
	clean_state = WATERPUR_IDLE;
	g_led_strip_cmd = LED_STRIP_CMD_NONE;
	TMR_Disable(TMR14);
	Restore_LED_State(); /* 有故障会再开 TMR14 红呼吸；夜间关灯保持 OFF */
	if(led_show_get() == LED_SHOW_WATER && LED_NUM_VALL != 0xFFu) {
		LED_Water_Wight(LED_NUM_VALL);
		LED_NUM_VALL_flag = 0;
	}
	/* 清洗退出：清饮水窗/候选，重新稳定后再统计，避免与洗前点混合 */
	reset_device_stable();
#if DBG_EVT_PRINT
	printf("[CLEAN] exit restore+stb_clr\r\n");
#endif
}
uint8_t  _Mode;  //记录当前水泵工作模式
uint8_t Waterpur_flag = 0;
//水泵芯片是反向处理，低电平开启，高电平关闭
void Waterpump_Init(void)
{
	//IN_PUMP水泵 控制初始化 
	 GPIO_Config_T gpioConfig;

   RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOA | RCM_AHB_PERIPH_GPIOB);

   gpioConfig.pin =  GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_11|GPIO_PIN_12|GPIO_PIN_6;
   gpioConfig.mode = GPIO_MODE_OUT;
   gpioConfig.outtype = GPIO_OUT_TYPE_PP;
   gpioConfig.speed = GPIO_SPEED_50MHz;
   gpioConfig.pupd = GPIO_PUPD_NO;
   GPIO_Config(GPIOA, &gpioConfig);
	
	 gpioConfig.mode = GPIO_MODE_OUT;          //配置 PUPM_POWER
	 gpioConfig.pin = GPIO_PIN_15; 
   gpioConfig.outtype = GPIO_OUT_TYPE_PP;
   gpioConfig.speed = GPIO_SPEED_50MHz;
   gpioConfig.pupd = GPIO_PUPD_NO;
	 GPIO_Config(GPIOB, &gpioConfig);
	
	 GPIO_SetBit(GPIOB,GPIO_PIN_15);   //水泵MOTOR 关
		GPIO_ClearBit(GPIOA,GPIO_PIN_12);   //水泵
	 GPIO_ClearBit(GPIOA,GPIO_PIN_8);   //UV 开
	
           	//  水泵状态初始化
	 gpioConfig.pin = GPIO_PIN_1|GPIO_PIN_2;
	 gpioConfig.mode = GPIO_MODE_IN;
	 gpioConfig.pupd = GPIO_PUPD_NO;  
	 GPIO_Config(GPIOB, &gpioConfig);      //浮空输入
	 
	       //霍尔开关初始化
	 gpioConfig.pin = GPIO_PIN_4|GPIO_PIN_5;
//	 gpioConfig.pin = GPIO_PIN_4;
	 gpioConfig.mode = GPIO_MODE_IN;
	 gpioConfig.pupd = GPIO_PUPD_NO;  
	 GPIO_Config(GPIOA, &gpioConfig);      //浮空输入
	 
}


void PUMP_WATERPUR(uint8_t vall)          //净水m模块开关
{
		if(vall == 0)
			GPIO_WriteBitValue(GPIOA,GPIO_PIN_6,Bit_RESET);
		else
			GPIO_WriteBitValue(GPIOA,GPIO_PIN_6,Bit_SET);
}


void PUMP_POWER(uint8_t vall)              //水泵开关
{
		if(vall == 1)
			GPIO_WriteBitValue(GPIOA,GPIO_PIN_12,Bit_SET);
		else
			GPIO_WriteBitValue(GPIOA,GPIO_PIN_12,Bit_RESET);
}



/************************************************************
//	*	函数名称： PUMP_continuity()
//	* 功能    ： 持续出水
//	*	参数    ： 无 
//	*	返回值  :  无
************************************************************/

void PUMP_continuity(void)
{	
			PUMP_POWER(1);      //1为开
}

uint16_t report_time = 0;
/**************记录上次工作模式************************/
void Record_Mode(void)
{
	Drink_pump = 0;
	if(_Mode == continue_Mode)  //上次为持续出水模式
	{
		key_mach_flag =continue_Mode;
	}
	else if(_Mode == interval_Mode)  //上次为间歇模式
	{
		PUMP_MODE_TURN(interval_Mode);
		
	}
	else if(_Mode == induction_Mode)
	{
		key_mach_flag =induction_Mode;
	}
}

/************************************************************
//	*	函数名称： Pump_clear()
//	* 功能    ： 清洗模式
//	*	参数    ： 无
//	*	返回值  :  无
************************************************************/

uint8_t Storage_flag=0;      //净水模式开关
uint8_t timer_day_flag = 0;
uint8_t clean_workstop_flag = 0;
//执行净水模块处理
uint8_t clean_state = WATERPUR_IDLE;
uint8_t clean_by_day_flag = 0;
extern uint8_t  clean_module_flag;
extern uint8_t clean_first_flag;
uint16_t the_clean_time = 0;
uint8_t is_red_led_flag = 0;
static uint8_t am_done = 0;  // 上午清洗完成
static uint8_t pm_done = 0;  // 下午已启动（保持到 14:25，防窗口内重开）
/* 耗材日结与清洗解耦：仅日历日；清洗调度仍用 am_done/pm_done */
static uint32_t s_last_settle_ymd = 0u; /* (y<<16)|(m<<8)|d，y 为 RTC 年偏移 */
static uint8_t s_rtc_valid = 0u;        /* 涂鸦校时成功后才允许扣天 */

void CLEAN_MODULE_HANDLE()
{
	if(clean_workstop_flag == 1)
    {
        // 电压过高，直接停止清洗
        PUMP_WATERPUR(0);  // 关闭净水
        
        if(clean_by_day_flag == 1)  // 定时清洗
        {
            // 上报定时清洗开关关闭
            mcu_dp_bool_update(DPID_CLEAN_SWITCH,0); 
            clean_by_day_flag = 0;
            Storage_flag = 0;
            /* 耗材已按日历日结，清洗成败不再驱动扣天；保留 pm_done 防同窗重开 */
        }
        
        if(clean_module_flag == 1)  // 清洗模式
        {
            clean_module_flag = 0;
            //mcu_dp_value_update(DPID_CLEAN_TIME_LEFT,0); //上报剩余时间为0
            mcu_dp_enum_update(DPID_CLEAN_STATUS,0); //上报清洗失败
            //Clear_time_report = 30; //重置清洗时间
        }
        // 恢复原来模式
        Record_Mode();

        Clear_tick = 0;
        clean_first_flag = 0;
        clean_workstop_flag = 0;
        clean_exit_restore_led();
        return;
    }
	switch(clean_state)
	{
		case WATERPUR_IDLE:
		break;
		case WATERPUR_WORKING:
			if(GPIO_ReadInputBit(GPIOA,GPIO_PIN_6)== 0)
			{
				PUMP_POWER(0);
				if(clean_module_flag == 1)
				{
					mcu_dp_value_update(DPID_CLEAN_TIME_LEFT, clean_module_time + silence_time);
				}
				PUMP_WATERPUR(1);  //净水开
			}
			//Clear_tick++;
			if(clean_by_day_flag == 1)
			{
				mcu_dp_bool_update(DPID_CLEAN_SWITCH,1); 
			}
			if(clean_next_flag)
			{
				/* 手动 / 定时：工作段结束都进 5min 静置，关净水、出水泵保持关 */
				clean_state = WATERPUR_SILENCING;
				PUMP_WATERPUR(0);
				if(clean_module_flag == 1) {
					mcu_dp_value_update(DPID_CLEAN_TIME_LEFT, silence_time);
				}
				clean_next_flag = 0;
			}
		break;
		case WATERPUR_SILENCING:
			//Clear_tick++;
			if(clean_next_flag)
			{
				clean_state = WATERPUR_COMPLETED;
				the_clean_time = 0;
				//Clear_tick = 0;
				clean_next_flag = 0;
			}
		break;
		case WATERPUR_COMPLETED:
			if(clean_by_day_flag == 1)   //定时净水模块工作结束上报开关状态
			{
				clean_by_day_flag = 0;
				Storage_flag = 0;
				PUMP_WATERPUR(0);
				/* 定时清洗结束只关开关；耗材日结已与清洗解耦 */
				mcu_dp_bool_update(DPID_CLEAN_SWITCH,0);
				mcu_dp_bool_update(DPID_CLEAN_SWITCH,0);
			}
			if(clean_module_flag == 1)  //手动清洁模式
			{
				clean_module_flag = 0;
				mcu_dp_value_update(DPID_CLEAN_TIME_LEFT,0); //VALUE型数据上报;当前清洗模式运行剩余时间
				mcu_dp_enum_update(DPID_CLEAN_STATUS,1); //清洗成功上报;
				Clear_time_report = 30; //重置清洗净水时间
				/* DP115 已屏蔽：mcu_dp_value_update(DPID_CLEAR_REMAIN_TIME, Clear_time_report); */
			}
#if DBG_EVT_PRINT
			printf("[CLEAN] done alarm=0x%02X\r\n", (int)current_alarm_status);
#endif
			clean_first_flag = 0;
			Record_Mode();        //判断上次工作状态
			clean_exit_restore_led();
		break;
		default:
		break;
	}											

}
 /************************************************************
//	*	函数名称： Pump_clear()
//	* 功能    ： 清洗模式 ---打开净水模块
//	*	参数    ： 无
//	*	返回值  :  无
************************************************************/
uint8_t clean_first_flag = 0; //刚开始进入清洁时置为1
extern uint8_t clean_state;

void Pump_clear()
{
	PUMP_POWER(0);  //水泵关
	if(clean_first_flag == 1)
	{
#if DBG_EVT_PRINT
		printf("[CLEAN] manual start 30min\r\n");
#endif
		clean_state = WATERPUR_WORKING;
		the_clean_time =  clean_module_time;
		clean_first_flag = 0;
		led_apply_clean_or_alarm();
		reset_device_stable(); /* 清洗开始即清窗，结束时再重置并重新稳定 */
	}
	CLEAN_MODULE_HANDLE();

}
/************************************************************
//	*	函数名称： PUMP_Waterpur()
//	* 功能    ： 净水单独工作模式
//	*	参数    ： 无
//	*	返回值  :  无
************************************************************/

extern uint8_t Mcu_time_flag;

void Timer_Cali_pump(void)
{
    if(Mcu_time_flag == 1)
    {
        Mcu_time_flag = 0;
        mcu_get_system_time();
        
        RTC_TIME_T TimeStruct;
        RTC_ReadTime(RTC_FORMAT_BIN, &TimeStruct);
				
        // 时间范围检测函数
        #define IN_RANGE(hour, min_start, min_end) \
            (TimeStruct.hours == (hour) && \
             TimeStruct.minutes >= (min_start) && \
             TimeStruct.minutes <= (min_end))

        // 凌晨2:00-2:02
        if(IN_RANGE(2, 0, 2) && !am_done && clean_state == WATERPUR_IDLE)
        {
            am_done = 1;
            Storage_flag = 1;
            clean_by_day_flag = 1;
#if DBG_EVT_PRINT
						printf("[CLEAN] sched 02:00\r\n");
#endif
						PUMP_POWER(0);  //水泵关
						Save_Current_LED_Mode();
						clean_state = WATERPUR_WORKING;
						led_apply_clean_or_alarm();
						the_clean_time =  scheduled_clean_time_max;
						reset_device_stable();
        }
        // 下午2:00-2:02：到点开洗；pm_done 挡住同窗口重入
        else if(IN_RANGE(14, 0, 2) && !pm_done && clean_state == WATERPUR_IDLE)
        {
            pm_done = 1;
            Storage_flag = 1;
            clean_by_day_flag = 1;
#if DBG_EVT_PRINT
						printf("[CLEAN] sched 14:00\r\n");
#endif
            PUMP_POWER(0);  //水泵关
						Save_Current_LED_Mode();
						clean_state = WATERPUR_WORKING;
						led_apply_clean_or_alarm();
						the_clean_time =  scheduled_clean_time_max;
						reset_device_stable();
        }
        // 凌晨2:03以后重置上午标志
        else if(IN_RANGE(2,23, 25))
        {
            am_done = 0;
						Storage_flag = 0;
						clean_by_day_flag = 0;
						mcu_dp_bool_update(DPID_CLEAN_SWITCH,0);
        }
        // 下午2:25 清当日调度标志，次日可再开定时清洗
        else if(IN_RANGE(14,25, 28))
        {
						pm_done = 0;
						Storage_flag = 0;
						clean_by_day_flag = 0;
						mcu_dp_bool_update(DPID_CLEAN_SWITCH,0);
        }
    }
}
/**********************切换模式********************************/
/**********************切换模式********************************/
void pump_key_mode(void)  //切换模式
{
    static unsigned char last_mode = 0xFF;

    // 仅在模式变化时执行切换打印
    if(last_mode != key_mach_flag)
    {
#if DBG_EVT_PRINT
				printf("[MODE] %d -> %d pause=%d\r\n",
				       (int)last_mode, (int)key_mach_flag, (int)switch_1_flag);
#endif
				mcu_dp_enum_update(DPID_WORK_MODE,key_mach_flag);
				PUMP_POWER(0);  // 关闭一下
				delay_ms(20);
        last_mode = key_mach_flag;  // 更新记录
    }
	switch(key_mach_flag)
	{
		case continue_Mode:
			PUMP_continuity();
			_Mode = continue_Mode;
		break;
		case interval_Mode:
			Interval_water();
			_Mode = interval_Mode;
		break;
		case induction_Mode:
			Induction_water();
			_Mode = induction_Mode;
		break;
		default:
			Pump_tick = 0;
			Clear_tick = 0;
		break;
	}
}
uint32_t interval_tick = 0;      // 间歇模式计时器
uint8_t interval_state = 1;      // 0=停止状态, 1=工作状态

void Interval_water(void)
{
    // 每秒调用一次(tmr6)
    //interval_tick++;
    if(interval_state == 0)  // 停止状态
    {
        if(interval_tick >= INTERVAL_STOP_DURATION)
        {
            // 停止时间到，开始工作
            PUMP_POWER(1);  // 开启水泵
            interval_state = 1;
            interval_tick = 0;
        }
        else
        {
            PUMP_POWER(0);  // 保持关闭
        }
    }
    else  // 工作状态
    {
        if(interval_tick >= INTERVAL_WORK_DURATION)
        {
            // 工作时间到，停止工作
            PUMP_POWER(0);  // 关闭水泵
            interval_state = 0;
            interval_tick = 0;
        }
        else
        {
            PUMP_POWER(1);  // 保持开启
        }
    }
}

void Induction_water(void)  //感应出水
{
	if(GPIO_ReadInputBit(GPIOA,GPIO_PIN_5)!= 0 && GPIO_ReadInputBit(GPIOA,GPIO_PIN_12) == 0)
	{
			PUMP_POWER(1);
			Pump_tick = 0;	
		
	
	}else{
			Pump_tick ++;
			if(Pump_tick >= 30)
			{
				PUMP_POWER(0);
				Pump_tick = 0;
			}
	}

}	


uint8_t DRINK_HALL(void)
{
	//检测到滤芯为低电平0
	return (GPIO_ReadInputBit(GPIOA,GPIO_PIN_4));	
}
uint8_t  warn_Time = 0;
uint8_t  LED_NUM_VALL = 6;
uint8_t 	Drink_pump = 0;
uint8_t  LED_NUM_VALL_flag = 0;

/* 非清洗、非红灯时，按库存档刷新水位灯 */
static void water_led_paint(void)
{
	if(Calc_flag != _Cali_Null) {
		LED_NUM_VALL_flag = 0;
		return;
	}
	if(LED_NUM_VALL_flag != 1) {
		return;
	}
	if(is_red_led_flag ||
	   led_show_get() == LED_SHOW_ALARM_RED ||
	   led_show_get() == LED_SHOW_CLEAN)
	{
		return;
	}
	if(led_show_get() == LED_SHOW_OFF) {
		LED_NUM_VALL_flag = 0;
		return;
	}
	if(Night_Mode[0].night_state == 0 && blue_green == 0 && yellow_green == 0) {
		apply_daytime_mode();
	}
	led_show_set(LED_SHOW_WATER);
	LED_Water_Wight(LED_NUM_VALL);
	LED_NUM_VALL_flag = 0;
}

/*
 * 三块并列，由本函数做薄仲裁（互不包一层）：
 * 1) 称重：关泵，不做故障检测
 * 2) 清洗优先于连续/间歇/感应出水；校准不关泵
 * 3) 故障检测改由 alarm_poll（Judge 任务约 1s）
 */
void Pump_Logic(void)
{
#if DBG_EVT_PRINT
	{
		static uint8_t last_arb = 0xFF;
		uint8_t arb;

		if(Calc_flag != _Cali_Null) {
			arb = 1;
		} else if((Storage_flag == 1) || (clean_module_flag == 1) ||
		          (clean_state != WATERPUR_IDLE)) {
			arb = 2;
		} else if(switch_1_flag != 0) {
			arb = 3;
		} else {
			arb = 4;
		}
		if(arb != last_arb) {
			printf("[ARB] %u (1=cali 2=clean 3=pause 4=work) alarm=0x%02X\r\n",
			       (unsigned)arb, (int)current_alarm_status);
			last_arb = arb;
		}
	}
#endif
	if(Calc_flag != _Cali_Null) {
		/* 校准全程关出水泵，不改工作模式、不改灯。 */
		is_red_led_flag = 0;
		if(clean_state != WATERPUR_IDLE) {
			CLEAN_MODULE_HANDLE();
		}
		PUMP_POWER(0);
		return;
	}

	/* 滤芯稳态恢复（消抖确认无 0x80）后再恢复工作模式，避免霍尔毛刺 */
	if((current_alarm_status & ALARM_BIT_FILTER) == 0u) {
		if(warn_Time == 0) {
			work_mode_apply_restored();
			warn_Time = 1;
			LED_NUM_VALL_flag = 1;
		}
	} else {
		warn_Time = 0;
	}

	if(Storage_flag == 1) {
		CLEAN_MODULE_HANDLE();
		return;
	}
	if(clean_module_flag == 1) {
		Pump_clear();
		return;
	}
	if(clean_state != WATERPUR_IDLE) {
		CLEAN_MODULE_HANDLE();
		return;
	}

	water_led_paint();
	if(switch_1_flag == 0) {
		pump_key_mode();
	} else {
		PUMP_POWER(0);
	}
}







uint8_t filter_time =30;
uint8_t Pure_time =90;
uint8_t Clear_time_report=30;

#define CONSUMABLE_MAGIC  0xC05A0001u

typedef struct {
	uint32_t magic;
	uint32_t filter;
	uint32_t pure;
	uint32_t clear;
	uint32_t last_settle_ymd;
	uint32_t crc;
} ConsumableRecord;

static uint32_t consumable_crc(const ConsumableRecord *rec)
{
	const uint8_t *p = (const uint8_t *)rec;
	uint32_t crc = 0xFFFFFFFFu;
	uint32_t i;
	for(i = 0u; i < (uint32_t)(sizeof(ConsumableRecord) - sizeof(uint32_t)); i++) {
		crc ^= p[i];
		crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
	}
	return crc;
}

#if DBG_DAY_PRINT || DBG_EVT_PRINT
static void consumable_print_ymd(const char *tag, uint32_t ymd)
{
	uint8_t y = (uint8_t)((ymd >> 16) & 0xFFu);
	uint8_t m = (uint8_t)((ymd >> 8) & 0xFFu);
	uint8_t d = (uint8_t)(ymd & 0xFFu);

	if(ymd == 0u) {
		printf("%s=0(empty)", tag);
	} else {
		printf("%s=%u-%02u-%02u(0x%06lX)", tag,
		       (unsigned)(2000u + y), (unsigned)m, (unsigned)d,
		       (unsigned long)ymd);
	}
}
#endif

static void consumable_flash_save(void)
{
	ConsumableRecord rec;

	rec.magic = CONSUMABLE_MAGIC;
	rec.filter = filter_time;
	rec.pure = Pure_time;
	rec.clear = Clear_time_report;
	rec.last_settle_ymd = s_last_settle_ymd;
	rec.crc = consumable_crc(&rec);

	EarseFlash_1K(Consumable_Data);
	WriteFlash(Consumable_Data, (uint8_t *)&rec, sizeof(rec));
#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] save f=%u p=%u c=%u rtc=%u ",
	       (unsigned)filter_time, (unsigned)Pure_time,
	       (unsigned)Clear_time_report, (unsigned)s_rtc_valid);
	consumable_print_ymd("last", s_last_settle_ymd);
	printf("\r\n");
#endif
}

/* 上电：有有效记录则恢复，否则默认 30 天、锚点空 */
void consumable_flash_load(void)
{
	ConsumableRecord rec = *(const ConsumableRecord *)Consumable_Data;

	if(rec.magic == CONSUMABLE_MAGIC && consumable_crc(&rec) == rec.crc &&
	   rec.filter <= 30u && rec.pure <= 90u && rec.clear <= 30u) {
		filter_time = (uint8_t)rec.filter;
		Pure_time = (uint8_t)rec.pure;
		Clear_time_report = (uint8_t)rec.clear;
		s_last_settle_ymd = rec.last_settle_ymd;
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] load ok f=%u p=%u c=%u ",
		       (unsigned)filter_time, (unsigned)Pure_time,
		       (unsigned)Clear_time_report);
		consumable_print_ymd("last", s_last_settle_ymd);
		printf("\r\n");
#endif
		return;
	}

	filter_time = 30;
	Pure_time = 90;
	Clear_time_report = 30;
	s_last_settle_ymd = 0u;
#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] load default 30 last=0 (magic/crc/range fail)\r\n");
#endif
}

static uint32_t consumable_pack_ymd(uint8_t year, uint8_t month, uint8_t day)
{
	return ((uint32_t)year << 16) | ((uint32_t)month << 8) | (uint32_t)day;
}

static uint8_t consumable_days_in_month(uint8_t year, uint8_t month)
{
	static const uint8_t mdays[13] = {
		0u, 31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u
	};
	uint16_t full_year;

	if(month < 1u || month > 12u) {
		return 30u;
	}
	if(month != 2u) {
		return mdays[month];
	}
	full_year = (uint16_t)(2000u + year);
	if(((full_year % 4u) == 0u && (full_year % 100u) != 0u) ||
	   ((full_year % 400u) == 0u)) {
		return 29u;
	}
	return 28u;
}

static int32_t consumable_ymd_to_serial(uint32_t ymd)
{
	uint8_t y = (uint8_t)((ymd >> 16) & 0xFFu);
	uint8_t m = (uint8_t)((ymd >> 8) & 0xFFu);
	uint8_t d = (uint8_t)(ymd & 0xFFu);
	int32_t n = 0;
	uint8_t i;

	if(m < 1u || m > 12u || d < 1u || d > 31u) {
		return -1;
	}
	for(i = 0u; i < y; i++) {
		n += (consumable_days_in_month(i, 2u) == 29u) ? 366 : 365;
	}
	for(i = 1u; i < m; i++) {
		n += (int32_t)consumable_days_in_month(y, i);
	}
	n += (int32_t)d;
	return n;
}

static void consumable_dec_one(uint8_t *v)
{
	if(*v < 1u) {
		*v = 0u;
	} else {
		(*v)--;
	}
}

static uint32_t consumable_today_ymd(void)
{
	RTC_DATE_T DateStruct;

	RTC_ReadDate(RTC_FORMAT_BIN, &DateStruct);
	return consumable_pack_ymd(DateStruct.year, DateStruct.month, DateStruct.date);
}

/* 连续读 3 次日期一致且非 2000 年默认，才用于锚点/扣天；否则返回 0 */
static uint32_t consumable_today_ymd_stable(void)
{
	uint32_t a;
	uint32_t b;
	uint32_t c;

	a = consumable_today_ymd();
	b = consumable_today_ymd();
	c = consumable_today_ymd();
	if(a == 0u || a != b || b != c) {
		return 0u;
	}
	/* year==0 → 2000-01-xx，首次校时未生效时的默认日，禁止落盘/扣天 */
	if(((a >> 16) & 0xFFu) == 0u) {
		return 0u;
	}
	return a;
}

void consumable_rtc_synced(void)
{
	uint32_t today;

	s_rtc_valid = 1u;
	today = consumable_today_ymd_stable();
#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] rtc_ok f=%u p=%u c=%u ",
	       (unsigned)filter_time, (unsigned)Pure_time,
	       (unsigned)Clear_time_report);
	if(today == 0u) {
		printf("today=unstable ");
	} else {
		consumable_print_ymd("today", today);
		printf(" ");
	}
	consumable_print_ymd("last", s_last_settle_ymd);
	printf("\r\n");
#endif
	(void)today;
}

/* 重置耗材：调用方已把对应项置 30；锚到今天并独立落盘 */
void consumable_on_reset(void)
{
	uint32_t today;

	if(s_rtc_valid != 0u) {
		today = consumable_today_ymd_stable();
		s_last_settle_ymd = (today != 0u) ? today : 0u;
	} else {
		s_last_settle_ymd = 0u;
	}
#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] reset f=%u p=%u c=%u rtc=%u ",
	       (unsigned)filter_time, (unsigned)Pure_time,
	       (unsigned)Clear_time_report, (unsigned)s_rtc_valid);
	consumable_print_ymd("last", s_last_settle_ymd);
	printf("\r\n");
#endif
	consumable_flash_save();
}

void timer_day_report(void)/*************上报剩余天数*********************/
{
	static uint8_t last_fault = 0xFF;
	static uint8_t s_day_wait_logged = 0u;
	uint8_t current_fault = 0;
	uint32_t today;
	int32_t serial_today;
	int32_t serial_last;
	int32_t delta;
	uint8_t days;
	uint8_t i;

	/* 设备清洗天数不再参与到期告警（已去掉清洗倒数） */
	if(filter_time <= 0)
		current_fault = 2;
	else if(Pure_time <= 0)
		current_fault = 1;
	else
		current_fault = 0;

	if(current_fault != last_fault)
	{
		mcu_dp_fault_update(DPID_EXPIRE_INFO, current_fault);
		last_fault = current_fault;
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] expire_fault=%u f=%u p=%u c=%u\r\n",
		       (unsigned)current_fault, (unsigned)filter_time,
		       (unsigned)Pure_time, (unsigned)Clear_time_report);
#endif
	}

	if(s_rtc_valid == 0u) {
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		if(s_day_wait_logged == 0u) {
			s_day_wait_logged = 1u;
			printf("[DAY] wait_rtc f=%u p=%u c=%u ",
			       (unsigned)filter_time, (unsigned)Pure_time,
			       (unsigned)Clear_time_report);
			consumable_print_ymd("last", s_last_settle_ymd);
			printf("\r\n");
		}
#endif
		goto report_if_needed;
	}

	today = consumable_today_ymd_stable();
	if(today == 0u) {
		/* 读回不稳定或仍是默认日：本轮不锚不扣 */
		goto report_if_needed;
	}
	if(s_last_settle_ymd == 0u) {
		/* 首次锚点：当天不扣，防上电连扣 */
		s_last_settle_ymd = today;
		consumable_flash_save();
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] anchor(no deduct) f=%u p=%u c=%u ",
		       (unsigned)filter_time, (unsigned)Pure_time,
		       (unsigned)Clear_time_report);
		consumable_print_ymd("today", today);
		printf("\r\n");
#endif
		goto report_if_needed;
	}

	if(today == s_last_settle_ymd) {
		goto report_if_needed; /* 防重复扣 */
	}

	if(today < s_last_settle_ymd) {
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] rollback skip ");
		consumable_print_ymd("today", today);
		printf(" ");
		consumable_print_ymd("last", s_last_settle_ymd);
		printf("\r\n");
#endif
		goto report_if_needed; /* 校时回拨：不加不扣 */
	}

	serial_today = consumable_ymd_to_serial(today);
	serial_last = consumable_ymd_to_serial(s_last_settle_ymd);
	if(serial_today < 0 || serial_last < 0 || serial_today <= serial_last) {
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] serial skip st=%ld sl=%ld ",
		       (long)serial_today, (long)serial_last);
		consumable_print_ymd("today", today);
		printf(" ");
		consumable_print_ymd("last", s_last_settle_ymd);
		printf("\r\n");
#endif
		goto report_if_needed;
	}

	/* 按实际跨日全额补扣（不超过剩余），不设封顶 */
	delta = serial_today - serial_last;
	days = (uint8_t)((delta > 255) ? 255 : delta);

#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] settle BEFORE -delta=%ld days=%u f=%u p=%u c=%u ",
	       (long)delta, (unsigned)days,
	       (unsigned)filter_time, (unsigned)Pure_time,
	       (unsigned)Clear_time_report);
	consumable_print_ymd("today", today);
	printf(" ");
	consumable_print_ymd("last", s_last_settle_ymd);
	printf("\r\n");
#endif

	for(i = 0u; i < days; i++) {
		consumable_dec_one(&filter_time);
		consumable_dec_one(&Pure_time);
		/* Clear_time_report：去掉清洗倒数，日结不再扣减 */
	}

	s_last_settle_ymd = today;
	timer_day_flag = 1;
	consumable_flash_save();
#if DBG_DAY_PRINT || DBG_EVT_PRINT
	printf("[DAY] settle AFTER -%u f=%u p=%u c=%u\r\n",
	       (unsigned)days, (unsigned)filter_time, (unsigned)Pure_time,
	       (unsigned)Clear_time_report);
#endif

report_if_needed:
	if(timer_day_flag == 1)
	{
#if DBG_DAY_PRINT || DBG_EVT_PRINT
		printf("[DAY] report dp f=%u p=%u c=%u\r\n",
		       (unsigned)filter_time, (unsigned)Pure_time,
		       (unsigned)Clear_time_report);
#endif
		mcu_dp_value_update(DPID_FILTER_REMAIN_TIME, filter_time);
		mcu_dp_value_update(DPID_PURE_TIME_STILL, Pure_time);
		/* DP115 已屏蔽：mcu_dp_value_update(DPID_CLEAR_REMAIN_TIME, Clear_time_report); */
		timer_day_flag = 0;
	}
}



void ADC_Cali_Water_pur(void)  //净水模块检测电压
{
    static uint8_t over_voltage_count = 0;  //连续过压计数
    
    if(Storage_flag == 1 || clean_module_flag == 1) 
    {
			if(ADC_Cali_Water() > 1.0  || ADC_Cali_Water() == 0.0)  //电压过高
        {     
            over_voltage_count++;  
            if(over_voltage_count >= 3)  // 连续3次过压才触发
            {
                clean_workstop_flag = 1;  //设置停止标志
#if DBG_EVT_PRINT
                printf("[CLEAN] overvolt stop\r\n");
#endif
                over_voltage_count = 0;
            }
        }
        else  //正常工作电压内
        {
            //Waterpur_flag = 0;
            over_voltage_count = 0;  // 重置计数 
        }
    }
    else
    {
        return ;
    }
}



