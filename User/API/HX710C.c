#include "HX710C.h"
#include "Aip33624.h"
#include "key.h"
#include "WaterPump.h"
#include "flash.h"
#include "LED.h"
#include "RTC.h"
#include "main.h"
#include <math.h>  // 需要包含头文件
#include "portmacro.h"
#include "FreeRTOS.h"
#include "task.h"


float Init_val = 68471.078125;      //记录要校准的值
float Not_weight = 64593.394;       //记录初始
float Current_Water_weight = 0;
/* Authoritative water weight. Instant ADC-derived samples must not overwrite it. */
float water_total_weight_g = 0;
float K_Weight = 0.006060;
float B_Weight = -50106.433594;
static float M8 = 1095;     /* 空设备(水箱+底座)目标克重 */
#define M_FULL_DEFAULT  3008.0f
static float M_full = M_FULL_DEFAULT; /* 100% 克重：校准结束改为当时实时总重 */
static unsigned long s_hx_last_adc = 0;
volatile uint32_t g_hx_dout_to_cnt = 0; /* DOUT 等待超时次数，[HB] 用 */

#define HX710A_WEIGHT_SAMPLE_COUNT        20u
#define HX710A_WEIGHT_TRIM_COUNT          3u
#define HX710A_PULSES_WEIGHT_10HZ         25u

uint8_t g_weight_calibration_ready = 0u;

static void weight_calibration_gate_set(uint8_t ready)
{
    ready = ready ? 1u : 0u;
    if(g_weight_calibration_ready == ready)
    {
        return;
    }

    g_weight_calibration_ready = ready;
}

void Weight_Calibration_GateClear(void)
{
    weight_calibration_gate_set(0u);
}

/*
 * CHANGE(Flash 事件落盘)：只保留一种记录格式。
 * 上电：magic+CRC 有效则读出；否则用编译默认值。不做旧格式迁移。
 */
#define USER_DATA_MAGIC         0xA5A5B710u
#define USER_DATA_RECORD_BYTES  48u
#define USER_DATA_ERASE_BYTES   1024u
#define WATER_WEIGHT_INVALID    (-1.0f)
#define WATER_WEIGHT_MAX_G      10000.0f /* Flash/脏数据顶；库存可超过 M_full，显示仍封 100% */

typedef struct {
	uint32_t magic;
	uint32_t sequence;
	float k;
	float b;
	float total_weight_g;
	uint32_t work_mode;
	uint32_t switch_1;
	uint32_t filter_time;
	uint32_t pure_time;
	uint32_t clear_time;
	uint32_t reserved;
	uint32_t crc;
} WeightUserRecord;

static uint8_t s_data_used = 0u;
static uint32_t s_record_sequence = 0u;
static uint8_t s_water_state_valid = 0u;
static uint32_t s_last_percent_report_ms = 0u;
/* 未真校准：用默认 M8/M_full + 活秤估%，可出水；缺水仍按灯档报 */
static uint8_t s_default_span_mode = 0u;
/* 串口分步校准中：Calc_flash 不推进 App 自动流程 */
static uint8_t s_uart_cali_active = 0u;
static uint8_t s_uart_cali_step = 0u; /* 0=off 1=wait FULL 2=wait EMPTY 3=wait COMMIT */

static void weight_state_save(void);
static void weight_state_clear(void);

/* 百分比 0% 克重：补偿「悬空当 M8」与「桌上空机」之差 */
static float s_pct_zero_g = 1095.0f;

static void pct_zero_update_from_m(void)
{
	/*
	 * 假设：悬空≈0 力、线性；M8/M_full 为真实空/满质量。
	 * 桌上干机读数 ≈ M8 + (M_full-M8)*(M8/M_full)
	 */
	if(M_full < 1.0f) {
		s_pct_zero_g = M8;
		return;
	}
	s_pct_zero_g = M8 + (M_full - M8) * (M8 / M_full);
}

static float pct_zero_g(void)
{
	return s_pct_zero_g;
}

static float pct_span_g(void)
{
	float s = M_full - s_pct_zero_g;
	return (s < 1.0f) ? 1.0f : s;
}

void weight_pct_tare_set_default(void)
{
	pct_zero_update_from_m();
}

/* 出厂/清数据使用固定编译期默认值，不根据当前 ADC 动态修改 B。 */
#define WEIGHT_K_DEFAULT  0.006060f
#define WEIGHT_B_DEFAULT  (-50106.433594f)

/* 默认量程：按 M8~M_full 线性算%（不用校准后的 pct_zero 补偿，否则易算成 0→App 一直 5%） */
static void weight_pct_from_g(float g)
{
	float zero_g;
	float span;
	float p;

	if(s_default_span_mode != 0u) {
		zero_g = M8;
		span = M_full - M8;
	} else {
		zero_g = pct_zero_g();
		span = pct_span_g();
	}
	if(span < 1.0f) {
		span = 1.0f;
	}
	p = ((g - zero_g) / span) * 100.0f;
	if(p < 0.0f) {
		p = 0.0f;
	}
	if(p > 100.0f) {
		p = 100.0f;
	}
	current_percent = (uint8_t)p;
}

static void weight_pct_from_inventory(void)
{
	weight_pct_from_g(water_total_weight_g);
}

static void percent_dp_report_if_step(void);

/* 开启默认量程可用：允许喝水/%，库存跟活秤，不落盘伪校准 */
static void weight_default_span_enable(void)
{
	s_default_span_mode = 1u;
	s_water_state_valid = 1u;
	weight_calibration_gate_set(1u);
}

void weight_default_span_clear(void)
{
	s_default_span_mode = 0u;
}

uint8_t weight_default_span_active(void)
{
	return s_default_span_mode;
}

uint8_t uart_cali_is_active(void)
{
	return s_uart_cali_active;
}

/**
 * 默认量程下：用当前活秤刷新库存与 %（约 1s 调一次即可）。
 */
void weight_default_span_sync(void)
{
	float g;

	if(s_default_span_mode == 0u) {
		return;
	}
	if(Calc_flag != _Cali_Null) {
		return;
	}

	g = Get_Weight();
	if(g < 0.0f) {
		g = 0.0f;
	}
	if(g > WATER_WEIGHT_MAX_G) {
		g = WATER_WEIGHT_MAX_G;
	}
	water_total_weight_g = g;
	Current_Water_weight = g;
	s_water_state_valid = 1u;
	weight_pct_from_inventory();
	percent_dp_report_if_step(); /* 没校准也要随水位变化上报 App */
}

/**
 * 恢复“新机”称重参数：K/B 使用默认值，清除累计水量和用户数据。
 * 复位后仍可用默认量程显示水量%（不写 Flash）。
 */
void weight_factory_reset_cali(void)
{
	M_full = M_FULL_DEFAULT;
	weight_pct_tare_set_default();
	K_Weight = WEIGHT_K_DEFAULT;
	B_Weight = WEIGHT_B_DEFAULT;

	Not_weight = (M8 - B_Weight) / K_Weight;
	Init_val = (M_full - B_Weight) / K_Weight;
	Current_Water_weight = 0;
	water_total_weight_g = 0;
	current_percent = 0;
	s_data_used = 0u;
	s_water_state_valid = 0u;
	s_record_sequence = 0u;
	Write_flag = 0u;
	s_uart_cali_active = 0u;
	s_uart_cali_step = 0u;
	drink_detection_reset();
	/* CHANGE(Flash 事件落盘)：出厂擦掉用户区，上电无有效标记则走默认 K/B/模式。 */
	weight_state_clear();
	weight_default_span_enable();
}
void HX710C_Init(void)
{
	GPIO_Config_T gpioConfig;
    RCM_EnableAHBPeriphClock(RCM_AHB_PERIPH_GPIOB);
		
    gpioConfig.pin = HX710_PIN_CLK;
    gpioConfig.mode = GPIO_MODE_OUT;
    gpioConfig.outtype = GPIO_OUT_TYPE_PP;
    gpioConfig.speed = GPIO_SPEED_50MHz;
    gpioConfig.pupd = GPIO_PUPD_NO;
    GPIO_Config(HX710_GPIO_CLK, &gpioConfig);
	
		gpioConfig.pin = HX710_PIN_DIO;
    gpioConfig.mode = GPIO_MODE_IN;
		gpioConfig.pupd =GPIO_PUPD_PU;
    GPIO_Config(HX710_GPIO_DIO, &gpioConfig);
	
}

/* CHANGE: Read one completed HX710A conversion and select the next mode. */
static uint8_t hx710a_read_raw(uint8_t total_pulses, uint32_t *raw24)
{
    uint32_t value = 0u;
    uint32_t waited_us = 0u;
    uint8_t bit_index;
    uint8_t extra_pulses;

    if((raw24 == NULL) || (total_pulses != HX710A_PULSES_WEIGHT_10HZ))
    {
        return 0u;
    }

    HX710_CLK_0;
    while(HX710_DIO)
    {
        if(waited_us >= HX710A_DOUT_TIMEOUT_US)
        {
            g_hx_dout_to_cnt++;
#if DBG_DRINK_PRINT
            {
                static uint32_t s_last_to_tick = 0;
                uint32_t now = xTaskGetTickCount();
                if((s_last_to_tick == 0u) ||
                   ((now - s_last_to_tick) >= pdMS_TO_TICKS(1000))) {
                    printf("[HX] dout_to cnt=%lu\r\n",
                           (unsigned long)g_hx_dout_to_cnt);
                    s_last_to_tick = now;
                }
            }
#endif
            return 0u;
        }
        delay_us(10u);
        waited_us += 10u;
    }

    for(bit_index = 0u; bit_index < 24u; bit_index++)
    {
        taskENTER_CRITICAL();
        HX710_CLK_1;
        delay_us(1u);
        value <<= 1u;
        if(HX710_DIO)
        {
            value |= 1u;
        }
        HX710_CLK_0;
        taskEXIT_CRITICAL();
    }

    extra_pulses = (uint8_t)(total_pulses - 24u);
    while(extra_pulses-- > 0u)
    {
        taskENTER_CRITICAL();
        HX710_CLK_1;
        delay_us(1u);
        HX710_CLK_0;
        taskEXIT_CRITICAL();
    }

    *raw24 = value & 0x00FFFFFFUL;
    return 1u;
}

/* CHANGE: Preserve the legacy offset-binary code used by K_Weight and B_Weight. */
static uint32_t hx710a_raw24_to_weight_code(uint32_t raw24)
{
    return raw24 ^ 0x00800000UL;
}

static uint8_t hx710a_read_weight_filtered(uint8_t last_total_pulses, uint32_t *weight_code)
{
    uint32_t samples[HX710A_WEIGHT_SAMPLE_COUNT];
    uint32_t sum = 0u;
    uint32_t raw24;
    uint32_t temp;
    uint8_t i;
    uint8_t j;

    if((weight_code == NULL) || (last_total_pulses != HX710A_PULSES_WEIGHT_10HZ))
    {
        return 0u;
    }

    for(i = 0u; i < HX710A_WEIGHT_SAMPLE_COUNT; i++)
    {
        uint8_t pulses = (i == (HX710A_WEIGHT_SAMPLE_COUNT - 1u)) ?
                         last_total_pulses : HX710A_PULSES_WEIGHT_10HZ;

        if(!hx710a_read_raw(pulses, &raw24))
        {
            return 0u;
        }
        samples[i] = hx710a_raw24_to_weight_code(raw24);
    }

    for(i = 0u; i < (HX710A_WEIGHT_SAMPLE_COUNT - 1u); i++)
    {
        for(j = 0u; j < (HX710A_WEIGHT_SAMPLE_COUNT - 1u - i); j++)
        {
            if(samples[j] > samples[j + 1u])
            {
                temp = samples[j];
                samples[j] = samples[j + 1u];
                samples[j + 1u] = temp;
            }
        }
    }

    for(i = HX710A_WEIGHT_TRIM_COUNT;
        i < (HX710A_WEIGHT_SAMPLE_COUNT - HX710A_WEIGHT_TRIM_COUNT);
        i++)
    {
        sum += samples[i];
    }

    *weight_code = sum / (HX710A_WEIGHT_SAMPLE_COUNT - (2u * HX710A_WEIGHT_TRIM_COUNT));
    return 1u;
}

unsigned long HX710C_Read(void)
{
    uint32_t raw24;

    /* CHANGE: Keep the legacy offset-binary result for existing calibration. */
    if(!hx710a_read_raw(HX710A_PULSES_WEIGHT_10HZ, &raw24))
    {
        return s_hx_last_adc;
    }

    s_hx_last_adc = raw24 ^ 0x800000UL;
    return s_hx_last_adc;
}

float Read_Weight(void)
{
    uint8_t i, j;
    float Weight_Buff[20];      // 采集20个数据
    float temp, num = 0;
    
    // 1. 采集20次数据
    for(i = 0; i < 20; i++)
    {
        Weight_Buff[i] = HX710C_Read();

    }
    
    // 2. 冒泡排序（从小到大）
    for(i = 0; i < 19; i++)          // 20个数据，外层循环19次
    {
        for(j = 0; j < 19 - i; j++)  // 内层循环
        {
            if(Weight_Buff[j] > Weight_Buff[j + 1])
            {
                temp = Weight_Buff[j];
                Weight_Buff[j] = Weight_Buff[j + 1];
                Weight_Buff[j + 1] = temp;
            }
        }
    }
    
    // 3. 去掉最小3个（下标0~2）和最大3个（下标17~19），取中间14个
    //    即从下标3开始，到下标16结束，共14个数据
    for(i = 3; i < 17; i++)      // i = 3 ~ 16
    {
        num += Weight_Buff[i];
    }

    {
        float avg = num / 14.0f;

        return avg;              // 除以14，返回平均值
    }
}

uint8_t Cali_demand = 0;
extern uint8_t LED_NUM_VALL_flag;
uint8_t Calc_flag = _Cali_Null;
uint8_t cal_update_percent_flag = 0;

/* 前向声明 */
void drink_detection_reset(void);

/*
 * 校准结果只提交一次；Calc_flag 保持 __Cali_cali 直到 App 下发 prepare(0)。
 * 这样 Pump_Logic / 饮水互锁与旧行为一致，避免“成功瞬间放泵”造成误饮水/晃动告警。
 */
static uint8_t s_cali_committed = 0;
/* 本次点「开始」之前的饮水允许。没校准完成就退出时恢复，避免清掉上一次成功结果 */
static uint8_t s_ready_before_cali = 0;

static void cali_restore_ready(void)
{
	weight_calibration_gate_set(s_ready_before_cali);
}

void cali_mark_start(void)
{
	s_ready_before_cali = g_weight_calibration_ready;
}


void cali_ack_finish(void)
{
	s_cali_committed = 0;
	Calc_flag = _Cali_Null;
}

/* App 已取消/结束则采样线程不得再推进步骤 */
static uint8_t cali_was_aborted(void)
{
	return (Calc_flag == _Cali_Null) ? 1u : 0u;
}

/*
 * App 确认结束：装回后重采当前实时总重 g。
 * 成功校准：g 写入库存并定为 100%（M_full=g），再微调 B 使当前 ADC 对准 g。
 * 取消校准不改 M_full/B、不提交库存。
 */
void cali_on_app_ack(void)
{
	float adc, g, span_g;
	int pct;
	uint8_t prev_state = Calc_flag;
	uint8_t calibration_completed = s_cali_committed;

	/*
	 * 进页面和确认完成都是枚举 0，用收到之前的状态区分：
	 * 空闲：误触进入/退出，不改上一次校准，也不影响下一次再校准。
	 */
	if((prev_state == _Cali_Null) && (calibration_completed == 0u)) {
#if DBG_CALI_PRINT
		printf("[CALI] ack ignore, idle\r\n");
#endif
		return;
	}

	/*
	 * 已点开始但还没到「等确认」：中止本次，不写入新数据。
	 * 饮水允许恢复到点开始之前，已校准过的机器可以继续统计。
	 */
	if(!((calibration_completed != 0u) && (prev_state == __Cali_cali))) {
		cali_ack_finish();
		s_uart_cali_active = 0u;
		s_uart_cali_step = 0u;
		reset_device_stable();
		cali_restore_ready();
		LED_Rearm_From_Alarm_State();
#if DBG_CALI_PRINT
		printf("[CALI] ack abort prev=%u ready=%u\r\n",
		       (unsigned)prev_state, (unsigned)s_ready_before_cali);
#endif
		return;
	}

	cali_ack_finish();
	s_uart_cali_active = 0u;
	s_uart_cali_step = 0u;

	adc = Read_Weight();
	g = adc * K_Weight + B_Weight;
	span_g = M_full - M8;
	if(span_g < 1.0f) {
		span_g = 1.0f;
	}
	pct = (int)(((g - M8) / span_g) * 100.0f);
	Current_Water_weight = g;

	cal_update_percent_flag = 1;
	reset_device_stable();   // 校准完成 → 重置稳定
	if(calibration_completed)
	{
		B_Weight = g - K_Weight * adc;
		M_full = g;
		pct_zero_update_from_m();
		Current_Water_weight = g;
		water_total_weight_g = g;
		s_water_state_valid = 1u;
		Init_val = (M_full - B_Weight) / K_Weight;
		weight_default_span_clear();
		weight_calibration_gate_set(1u);
		Weight_flash_Save(0, K_Weight);
		pct = 100;
	}
#if DBG_CALI_PRINT
	printf("[CALI] ack done=%d pct=%d inv=%d valid=%d\r\n",
	       (int)calibration_completed, pct,
	       (int)Current_Water_weight, (int)s_water_state_valid);
#endif
	/* 校准结束立刻按库存/滤芯重判：有故障红灯，无故障恢复进校准前的日/夜灯带 */
	LED_Rearm_From_Alarm_State();
}

void Calc_flash(void)
{
	float span;
	float adc_now;
	int d_adc;
	uint8_t sample_ok;
	uint32_t adc_code;

	/* 串口分步校准：FULL/EMPTY 由命令触发，不走 App 自动抬起检测 */
	if(s_uart_cali_active != 0u) {
		return;
	}

	switch(Calc_flag)
	{
		case _Cali_Null:
			Cali_demand = 0;
			break;

		case _Cali_start:
			s_cali_committed = 0;
			weight_calibration_gate_set(0u);
			reset_device_stable(); /* 校准开始清窗，与清洗开始一致 */
			sample_ok = Weight_calibration(1);  /* 先满载采样，灯带保持当前日/夜 */
			if(cali_was_aborted()) {
				break;
			}
			if(!sample_ok)
			{
#if DBG_CALI_PRINT
				printf("[CALI] fail full sample\r\n");
#endif
				mcu_dp_enum_update(DPID_APP_CALI, 3);
				Calc_flag = _Cali_Null;
				reset_device_stable();
				cali_restore_ready();
				LED_Rearm_From_Alarm_State();
				break;
			}
			delay_ms(100);
			if(cali_was_aborted()) {
				break;
			}
			/* 满载采完再灭灯，提示搬走水桶后采空载 */
			led_cali_enter_off();
			Cali_demand = 0;
			if(cali_was_aborted()) {
				break;
			}
			Calc_flag = _Cali_Check;
#if DBG_CALI_PRINT
			printf("[CALI] full ok, lift machine\r\n");
#endif
			break;

		case _Cali_Check:
			Cali_demand++;
			/* 整机搬起：传感器卸载；空载采样点仍为悬空（流程不变） */
			sample_ok = hx710a_read_weight_filtered(HX710A_PULSES_WEIGHT_10HZ,
			                                        &adc_code);
			if(sample_ok)
			{
				/* The filtered helper returns an offset-binary weight code. */
				adc_now = (float)adc_code;
			}
			else
			{
				adc_now = 0.0f;
			}
			d_adc = (int)(Init_val - adc_now);
			if(sample_ok && (d_adc > (int)CALI_REMOVE_DELTA)) {
				delay_ms(500);
				if(cali_was_aborted()) {
					break;
				}
				sample_ok = Weight_calibration(0);
				if(cali_was_aborted()) {
					break;
				}
				if(sample_ok)
				{
#if DBG_CALI_PRINT
					printf("[CALI] empty ok\r\n");
#endif
					if(!cali_was_aborted()) {
						Calc_flag = __Cali_cali;
					}
				}
				else if(!cali_was_aborted())
				{
#if DBG_CALI_PRINT
					printf("[CALI] fail empty sample\r\n");
#endif
					mcu_dp_enum_update(DPID_APP_CALI, 3);
					Calc_flag = _Cali_Null;
					reset_device_stable();
					cali_restore_ready();
					LED_Rearm_From_Alarm_State();
				}
			} else if(!cali_was_aborted() && (Cali_demand > 20)) {
				Cali_demand = 0;
				s_cali_committed = 0;
				cali_restore_ready();
#if DBG_CALI_PRINT
				printf("[CALI] fail timeout lift\r\n");
#endif
				mcu_dp_enum_update(DPID_APP_CALI, 3);
				Calc_flag = _Cali_Null;
				reset_device_stable();
				LED_Rearm_From_Alarm_State();
			}
			break;

		case __Cali_cali:
			Cali_demand = 0;
			if(cali_was_aborted()) {
				break;
			}
			if(s_cali_committed) {
				break; /* 已提交：等待 App prepare(0) 再进 _Cali_Null */
			}
			span = Init_val - Not_weight;
			/*
			 * 跨度过小 → K 偏大 → 装回水箱后虚高 130%~150%。
			 * 多次校准若满/空不一致也会拉开偏差，直接判失败让用户重做。
			 */
			if(span < CALI_MIN_ADC_SPAN) {
#if DBG_CALI_PRINT
				printf("[CALI] fail span %d\r\n", (int)span);
#endif
				mcu_dp_enum_update(DPID_APP_CALI, 3);
				s_cali_committed = 0;
				cali_restore_ready();
				Calc_flag = _Cali_Null;
				reset_device_stable();
				LED_Rearm_From_Alarm_State();
				break;
			}
			K_Weight = (M_FULL_DEFAULT - M8) / span;
			B_Weight = M8 - (K_Weight * Not_weight);
			pct_zero_update_from_m();          /* 百分比 0% 用公式补偿，不改采空方式 */
			/*
			 * CHANGE(Flash 事件落盘)：校准成功只存 K/B。
			 * 总重量仍无效，等 App 结束校准再写入，避免断电后把空载当库存。
			 */
			if(cali_was_aborted()) {
				break;
			}
			Current_Water_weight = Not_weight * K_Weight + B_Weight;
			s_water_state_valid = 0u;
			water_total_weight_g = WATER_WEIGHT_INVALID;
			Weight_flash_Save(0, K_Weight);
			mcu_dp_enum_update(DPID_APP_CALI, 2);
			cal_update_percent_flag = 1;
			s_cali_committed = 1;
#if DBG_CALI_PRINT
			printf("[CALI] OK wait ack span=%d\r\n", (int)span);
#endif
			break;

		default:
			Cali_demand = 0;
			break;
	}
}

/* 串口校准：ENTER→FULL→EMPTY→COMMIT；字串尽量短以省 Flash */
static void cali_uart_reply(uint8_t ok, const char *tag)
{
	printf(ok ? "CALI OK %s\r\n" : "CALI FAIL %s\r\n", tag);
}

void cali_uart_status(void)
{
	printf("CALI ST m=%u s=%u r=%u v=%u d=%u p=%u i=%d\r\n",
	       (unsigned)s_uart_cali_active,
	       (unsigned)s_uart_cali_step,
	       (unsigned)g_weight_calibration_ready,
	       (unsigned)s_water_state_valid,
	       (unsigned)s_default_span_mode,
	       (unsigned)current_percent,
	       (int)water_total_weight_g);
}

uint8_t cali_uart_enter(void)
{
	if((clean_state != WATERPUR_IDLE) || (s_uart_cali_active != 0u) ||
	   (Calc_flag != _Cali_Null)) {
		cali_uart_reply(0u, "ENTER");
		return 0u;
	}
	cali_mark_start();
	Weight_Calibration_GateClear();
	s_cali_committed = 0;
	s_uart_cali_active = 1u;
	s_uart_cali_step = 1u;
	Calc_flag = __Cali_cali;
	PUMP_POWER(0);
	led_cali_enter_off();
	reset_device_stable();
	cali_uart_reply(1u, "ENTER");
	return 1u;
}

uint8_t cali_uart_full(void)
{
	if((s_uart_cali_active == 0u) || (s_uart_cali_step != 1u) ||
	   !Weight_calibration(1)) {
		cali_uart_reply(0u, "FULL");
		return 0u;
	}
	s_uart_cali_step = 2u;
	cali_uart_reply(1u, "FULL");
	return 1u;
}

uint8_t cali_uart_empty(void)
{
	float span;

	if((s_uart_cali_active == 0u) || (s_uart_cali_step != 2u) ||
	   !Weight_calibration(0)) {
		cali_uart_reply(0u, "EMPTY");
		return 0u;
	}
	span = Init_val - Not_weight;
	if(span < CALI_MIN_ADC_SPAN) {
		cali_uart_reply(0u, "EMPTY");
		return 0u;
	}
	K_Weight = (M_FULL_DEFAULT - M8) / span;
	B_Weight = M8 - (K_Weight * Not_weight);
	pct_zero_update_from_m();
	Current_Water_weight = Not_weight * K_Weight + B_Weight;
	s_water_state_valid = 0u;
	water_total_weight_g = WATER_WEIGHT_INVALID;
	Weight_flash_Save(0, K_Weight);
	s_cali_committed = 1;
	s_uart_cali_step = 3u;
	mcu_dp_enum_update(DPID_APP_CALI, 2);
	cali_uart_reply(1u, "EMPTY");
	return 1u;
}

uint8_t cali_uart_commit(void)
{
	if((s_uart_cali_active == 0u) || (s_uart_cali_step != 3u) ||
	   (s_cali_committed == 0u)) {
		cali_uart_reply(0u, "COMMIT");
		return 0u;
	}
	cali_on_app_ack();
	cali_uart_reply(1u, "COMMIT");
	return 1u;
}

uint8_t cali_uart_abort(void)
{
	if((s_uart_cali_active == 0u) && (Calc_flag == _Cali_Null)) {
		cali_uart_reply(1u, "ABORT");
		return 1u;
	}
	s_cali_committed = 0;
	s_uart_cali_active = 0u;
	s_uart_cali_step = 0u;
	Calc_flag = _Cali_Null;
	reset_device_stable();
	cali_restore_ready();
	if((s_data_used == 0u) || (s_water_state_valid == 0u)) {
		weight_default_span_enable();
	}
	LED_Rearm_From_Alarm_State();
	cali_uart_reply(1u, "ABORT");
	return 1u;
}

/* CHANGE(Flash 事件落盘)：由各事件结束置 1，vTaskAJudgeTest 内 Write_K_B_clac 真正写。 */
uint8_t Write_flag = 0;

static uint32_t weight_state_crc(const WeightUserRecord *record)
{
	const uint8_t *p = (const uint8_t *)record;
	uint32_t crc = 0xFFFFFFFFu;
	uint32_t i;
	for(i = 0u; i < (uint32_t)(sizeof(WeightUserRecord) - sizeof(uint32_t)); i++) {
		crc ^= p[i];
		crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
	}
	return crc;
}

static uint8_t weight_state_record_valid(const WeightUserRecord *record)
{
	if(record->magic != USER_DATA_MAGIC) return 0u;
	if(record->work_mode > induction_Mode) return 0u;
	if(record->k < 0.000001f || record->k > 5.0f) return 0u;
	if(record->total_weight_g < WATER_WEIGHT_INVALID || record->total_weight_g > WATER_WEIGHT_MAX_G) return 0u;
	return (weight_state_crc(record) == record->crc) ? 1u : 0u;
}

static uint32_t weight_state_slot_count(void)
{
	return USER_DATA_ERASE_BYTES / (uint32_t)sizeof(WeightUserRecord);
}

static void weight_state_save(void)
{
	WeightUserRecord record;
	uint32_t slot;
	uint32_t address;
	uint32_t blank = 0xFFFFFFFFu;
	uint8_t mode_to_save;

	/* CHANGE(Flash 事件落盘)：清洗过程不写，避免把 clear_Mode 等过程态写进记录。 */
	if(clean_state != WATERPUR_IDLE) {
		return;
	}

	record.magic = USER_DATA_MAGIC;
	record.sequence = ++s_record_sequence;
	record.k = K_Weight;
	record.b = B_Weight;
	record.total_weight_g = s_water_state_valid ? water_total_weight_g : WATER_WEIGHT_INVALID;
	/* 只存用户三档模式；清洗态回落到清洗前的 _Mode */
	mode_to_save = key_mach_flag;
	if(mode_to_save == clear_Mode) {
		mode_to_save = _Mode;
	}
	record.work_mode = work_mode_sanitize(mode_to_save);
	record.switch_1 = switch_1_flag;
	record.filter_time = filter_time;
	record.pure_time = Pure_time;
	record.clear_time = Clear_time_report;
	/* reserved：满箱 100% 克重，旧记录为 0 则上电仍用默认 3008 */
	record.reserved = (uint32_t)(M_full + 0.5f);
	record.crc = weight_state_crc(&record);

	for(slot = 0u; slot < weight_state_slot_count(); slot++) {
		address = User_Data + slot * (uint32_t)sizeof(WeightUserRecord);
		if(ReadFlashTest(address) == blank) break;
	}
	if(slot >= weight_state_slot_count()) {
		EarseFlash_1K(User_Data);
		slot = 0u;
		address = User_Data;
	}

	/* Write the complete record; CRC makes a partial power-loss write invalid. */
	WriteFlash(address, (uint8_t *)&record, sizeof(record));
	s_data_used = 1u;
}

static void weight_state_clear(void)
{
	EarseFlash_1K(User_Data);
}

void Write_K_B_clac(void)
{
	if(Write_flag != 1) {
		return;
	}
	/* CHANGE(Flash 事件落盘)：清洗未结束则保留 flag，结束后再写。 */
	if(clean_state != WATERPUR_IDLE) {
		return;
	}
	Write_flag = 0;
	weight_state_save();
}

void Weight_flash_Save(uint32_t user_data, float K_data)
{
	(void)user_data;
	(void)K_data;
	weight_state_save();
}

void Read_B_K_Cali(void)
{
	WeightUserRecord record;
	WeightUserRecord best;
	uint8_t found = 0u;
	uint32_t slot;
	uint32_t address;

	pct_zero_update_from_m();
	for(slot = 0u; slot < weight_state_slot_count(); slot++) {
		address = User_Data + slot * (uint32_t)sizeof(WeightUserRecord);
		record = *(const WeightUserRecord *)address;
		if(weight_state_record_valid(&record) && (!found || record.sequence > best.sequence)) {
			best = record;
			found = 1u;
		}
	}

	if(found) {
		s_data_used = 1u;
		s_record_sequence = best.sequence;
		K_Weight = best.k;
		B_Weight = best.b;
		filter_time = (uint8_t)(best.filter_time & 0xFFu);
		Pure_time = (uint8_t)best.pure_time;
		Clear_time_report = (uint8_t)best.clear_time;
		switch_1_flag = (uint8_t)best.switch_1;
		key_mach_flag = work_mode_sanitize((uint8_t)best.work_mode);
		if((best.reserved >= 1500u) && (best.reserved <= 8000u)) {
			M_full = (float)best.reserved;
		} else {
			M_full = M_FULL_DEFAULT;
		}
		pct_zero_update_from_m();
		Not_weight = (M8 - B_Weight) / K_Weight;
		Init_val = (M_full - B_Weight) / K_Weight;
		water_total_weight_g = best.total_weight_g;
		s_water_state_valid = (best.total_weight_g > WATER_WEIGHT_INVALID) ? 1u : 0u;
		Current_Water_weight = s_water_state_valid ? water_total_weight_g : 0.0f;
		if(s_water_state_valid) {
			s_default_span_mode = 0u;
			weight_calibration_gate_set(1u);
			weight_pct_from_inventory();
		} else {
			/* 有 K/B 但无库存：默认量程活秤估%，不误报缺水 */
			weight_default_span_enable();
		}
#if DBG_EVT_PRINT
		printf("[FLASH] load mode=%d inv=%d pct=%d valid=%d def=%u\r\n",
		       (int)key_mach_flag, (int)water_total_weight_g,
		       (int)current_percent, (int)s_water_state_valid,
		       (unsigned)s_default_span_mode);
#endif
	} else {
		/* 无 Flash：默认 K/B + 默认量程可用（不校准也能显示水量%） */
		s_data_used = 0u;
		s_record_sequence = 0u;
		filter_time = 30;
		Pure_time = 90;
		Clear_time_report = 30;
		switch_1_flag = 0;
		key_mach_flag = induction_Mode;
		K_Weight = WEIGHT_K_DEFAULT;
		B_Weight = WEIGHT_B_DEFAULT;
		M_full = M_FULL_DEFAULT;
		pct_zero_update_from_m();
		Not_weight = (M8 - B_Weight) / K_Weight;
		Init_val = (M_full - B_Weight) / K_Weight;
		water_total_weight_g = 0.0f;
		Current_Water_weight = 0.0f;
		weight_default_span_enable();
#if DBG_EVT_PRINT
		printf("[FLASH] empty, default span on\r\n");
#endif
	}

	work_mode_apply_restored(); /* 同步间歇计数；非法模式已 sanitize */
}



float Curr_vall = 0.0;    
float Get_Weight(void) //测得实际的重量
{
		      
		Curr_vall = (float)Read_Weight();
		float tem_weight = (Curr_vall*K_Weight)+ B_Weight;
		return tem_weight;
}


uint8_t Weight_calibration(uint8_t cal)  //开始校准		函数需调用两次
{
			uint32_t weight_code;

			if(!hx710a_read_weight_filtered(HX710A_PULSES_WEIGHT_10HZ, &weight_code))
			{
				return 0u;
			}

			if(cal == 1)	
			{
					Init_val = (float)weight_code;
			}
			else 
			{
				Not_weight = (float)weight_code;
			}

			return 1u;
}

/* --------------------------------------------------------------------------
 * 水位百分比：只认库存 water_total_weight_g，不跟活秤 ADC。
 *   改 current_percent：校准确认、饮水/加水入账、约 10min 心跳。
 *   DP116：<5% 显示 5；其余向上取整到 5 的倍数（96~100→100）；灯档/缺水仍用 1% 精度。
 *   Pump_Logic 约 900ms 调 LED_Weight_Check 只算灯档/缺水，库存不变则 % 不变。
 * -------------------------------------------------------------------------- */
uint8_t  current_percent = 0;           /* 内部实际百分比 0~100 */
uint16_t water_precent_report_couts = 0;
uint8_t over_weight_flag = 0;


#define PCT_REPORT_PERIOD_N     667u
#define PCT_DP_STEP             5u

static uint8_t s_last_percent_dp = 0xFF;

/*
 * App 展示：向上取整到 5/10/…/100；内部 <5%（含 0）一律显示 5（档位规则不改）。
 * 例：96~100→100，要掉到 95 才报 95。
 */
static uint8_t percent_report_quantize(uint8_t pct)
{
	uint8_t q;

	if(pct < PCT_DP_STEP) {
		return PCT_DP_STEP; /* <5% 全部显示 5 */
	}
	if(pct >= 100u) {
		return 100u;
	}
	q = (uint8_t)((((uint16_t)pct + PCT_DP_STEP - 1u) / PCT_DP_STEP) * PCT_DP_STEP);
	if(q > 100u) {
		q = 100u;
	}
	return q;
}

uint8_t percent_dp_value(void)
{
	return percent_report_quantize(current_percent);
}

static void percent_dp_report(void)
{
	uint8_t q = percent_dp_value();

	mcu_dp_value_update(DPID_REMAIN_WATER_PER, q);
	s_last_percent_dp = q;
	water_precent_report_couts = 0;
}

/* 饮水/加水：仅当向上取整后的 5% 档相对上次变化才报，1% 内部抖动不刷 App */
static void percent_dp_report_if_step(void)
{
	uint8_t q = percent_dp_value();

	if(q == s_last_percent_dp) {
		return;
	}
	percent_dp_report();
}



/**
 * @brief 根据库存克重更新水位% / 灯档 / 缺水告警（不读 HX710）
 * @return 灯带档位 0~6，供 Pump_Logic 刷灯
 */
 
uint8_t LED_Weight_Check(void)
{
    static uint8_t LED_NUM = 0;

    /* 库存未生效：不当缺水档 0，避免误报 0x04 */
    if(!s_water_state_valid) {
        return (LED_NUM != 0u) ? LED_NUM : 6u;
    }

    Current_Water_weight = water_total_weight_g;
    /* 与 weight_pct_from_g 同一套：默认量程用 M8~M_full，校准后用 pct_zero */
    weight_pct_from_g(Current_Water_weight);

    /* 约 10min 心跳上报 DP116 */
    water_precent_report_couts++;
    if(water_precent_report_couts >= PCT_REPORT_PERIOD_N) {
        percent_dp_report();
    }

    {
        int P_Water = current_percent;
        if(P_Water >= 80) LED_NUM = 6;
        else if(P_Water >= 60) LED_NUM = 4;
        else if(P_Water >= 40) LED_NUM = 3;
        else if(P_Water >= 30) LED_NUM = 2;
        else if(P_Water >= 20) LED_NUM = 1;
        else LED_NUM = 0;
    }

#if DBG_PCT_PRINT
    {
        static uint8_t last_pct_log = 0xFF;
        if(current_percent != last_pct_log) {
            printf("[PCT] %d led=%d inv=%d\r\n",
                   (int)current_percent, (int)LED_NUM,
                   (int)water_total_weight_g);
            last_pct_log = current_percent;
        }
    }
#endif

    return LED_NUM;
}


/* --------------------------------------------------------------------------
 * 饮水窗（DRINK_ALG_VER）：差分为正=变轻；死区静稳结算
 *   V8：2s×20 点；V9：5s×2 点（仅邻点差分，无需 40s 长窗）
 * 间歇/感应：PA12 边沿清窗并禁采 DRINK_PUMP_BLANK_MS；且需稳定满
 * DRINK_PUMP_STABLE_MS 才采样（压泵启停扰秤误报）。
 * -------------------------------------------------------------------------- */
/* 泵边沿后禁采；稳定满此时长才允许采（间歇 6min 周期误报） */
#define DRINK_PUMP_BLANK_MS    20000u
#define DRINK_PUMP_STABLE_MS   15000u
#if (DRINK_ALG_VER == 9)
#define DRINK40_POINT_PERIOD_MS   5000u
#define DRINK40_WIN_POINTS        2u
#else
#define DRINK40_POINT_PERIOD_MS   2000u
#define DRINK40_WIN_POINTS        20u
#endif
#define DRINK40_POINT_SAMPLES     8u
#define DRINK40_POINT_TRIM        2u
#define DRINK_REPORT_FACTOR       1.8f

#define V7_DEADBAND_G       0.80f
#if (DRINK_ALG_VER == 9)
#define V7_SIP_MAX_G        5.0f    /* 0.85~5 → drink；>5 → change */
#define V7_CHANGE_MIN_G     50.0f
#define V7_NO_EVENT_TIMEOUT_MS (5u * 60u * 1000u) /* 5min 超时兜底 */
#else
#define V7_SIP_MAX_G        8.0f    /* 0.85~8 → drink；>8 → change */
#define V7_CHANGE_MIN_G     200.0f
#define V7_NO_EVENT_TIMEOUT_MS (30u * 1000u) /* 30s 超时兜底 */
#endif
#define V7_DRINK_MIN_G      2.5f
#define V7_DRINK_MAX_G      50.0f
#define V7_CHANGE_MAX_G     3500.0f
#if (DRINK_ALG_VER == 9)
#define V7_STABLE_NEED      2u      /* V9：5s×2≈10s 静稳（试） */
#else
#define V7_STABLE_NEED      3u      /* V8：2s×3≈6s 静稳 */
#endif

static uint32_t s_win_adc[DRINK40_WIN_POINTS];
static uint8_t  s_win_n = 0;
static uint32_t s_last_sample_ms = 0;
static float s_total_drink = 0.0f;
static uint8_t s_drink_times = 0;
static uint8_t s_sip_pending = 0;
static float s_sip_pending_g = 0.0f;
static uint8_t s_sip_stable_n = 0;
static uint8_t s_sip_wait_n = 0;
static uint8_t s_bucket_off = 0;
static float s_bucket_inv_snap = 0.0f;
static float s_bucket_w_off = 0.0f;
static uint8_t s_bucket_on_stable_n = 0;
static float   s_v7_drink_water = 0.0f;
static float   s_v7_change_water = 0.0f;
static uint8_t s_v7_dead_n = 0u;
static uint32_t s_v7_session_ms = 0u; /* 有残留起算；有效事件刷新；超时清 */

static void drink_sip_pending_clear(void);
static void drink_inventory_apply(float delta_g, uint8_t is_drink);
static void drink_win_reset(void);
static void v7_accum_clear(void);
static void drink40_judge_window_v7(void);

static float drink_adc_to_g(uint32_t adc)
{
	return ((float)adc * K_Weight) + B_Weight;
}

static float drink_win_last_g(void)
{
	if(s_win_n == 0u) {
		return 0.0f;
	}
	return drink_adc_to_g(s_win_adc[s_win_n - 1u]);
}

static void bucket_off_clear(void)
{
	s_bucket_off = 0;
	s_bucket_inv_snap = 0.0f;
	s_bucket_w_off = 0.0f;
	s_bucket_on_stable_n = 0;
}

/* 用窗末活重对齐库存/%（加水/减水不离桶、离位归位共用） */
static void drink_inventory_flush_live(float w_live)
{
	float delta_g;

	if(w_live < pct_zero_g()) {
		w_live = pct_zero_g();
	}
	delta_g = water_total_weight_g - w_live;
	drink_inventory_apply(delta_g, 0u);
}



// ====== 稳定检测：3s 一次，连续 3 次变化 <3g（约 9s）======
#define STABLE_CHECK_COUNT    3
#define STABLE_THRESHOLD_G    3.0f
#define STABLE_SAMPLE_MS      3000u

 uint8_t s_is_stable = 0;              // 1=设备稳定，0=不稳定
static uint8_t s_stable_count = 0;           // 连续稳定次数
static float s_last_stable_weight = 0.0f;    // 上次检测重量
static uint8_t s_first_stable_check = 1;     // 首次检测标志
static uint32_t s_last_stable_check_ms = 0;  // 上次检测时刻

// ============================================================
// 稳定检测：约 3s 一次；第 1 次记基线；之后连续 3 次差值<3g 才允许饮水窗
// ============================================================
void check_device_stable(void)
{
    uint32_t now_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t elapsed = now_ms - s_last_stable_check_ms;
    
    if (elapsed < STABLE_SAMPLE_MS) {
        return;
    }
    s_last_stable_check_ms = now_ms;
    
    /* Read_Weight×20：若只有 [STB] rd 无 rd_ok，卡在称重 */
#if DBG_DRINK_PRINT
    printf("[STB] rd\r\n");
#endif
    float cur_weight = Get_Weight();
#if DBG_DRINK_PRINT
    printf("[STB] rd_ok g=%d\r\n", (int)cur_weight);
#endif
    
    // 首次检测
    if (s_first_stable_check) {
        s_last_stable_weight = cur_weight;
        s_first_stable_check = 0;
        s_stable_count = 0;
        s_is_stable = 0;
#if DBG_DRINK_PRINT
        printf("[STB] base g=%d\r\n", (int)cur_weight);
#endif
        return;
    }
    
    // 计算差值
    float diff = cur_weight - s_last_stable_weight;
    if (diff < 0) diff = -diff;
    s_last_stable_weight = cur_weight;
    
    if (diff < STABLE_THRESHOLD_G) {
        s_stable_count++;
        if (s_stable_count >= STABLE_CHECK_COUNT) {
            if(s_is_stable == 0u) {
#if DBG_DRINK_EVT
                printf("[STB] 1 c=%u g=%d\r\n",
                       (unsigned)s_stable_count, (int)cur_weight);
#endif
            }
            s_is_stable = 1;
            s_win_n = 0;
        }
    } else {
        if(s_is_stable != 0u) {
#if DBG_DRINK_EVT
            printf("[STB] 0 d=%d g=%d\r\n", (int)diff, (int)cur_weight);
#endif
        }
        s_stable_count = 0;
        s_is_stable = 0;
    }
}

// ============================================================
// 重置稳定检测
// ============================================================
void reset_device_stable(void)
{
#if DBG_DRINK_EVT
    printf("[CLR] rst dk=%d ch=%d i=%d\r\n",
           (int)s_v7_drink_water, (int)s_v7_change_water,
           (int)water_total_weight_g);
#endif
    s_first_stable_check = 1;
    s_stable_count = 0;
    s_is_stable = 0;
    s_last_stable_weight = 0;
    s_last_stable_check_ms = 0;
    /* CHANGE(饮水40s测试)：校准/消警后清空 40s 窗 */
    s_win_n = 0;
    s_last_sample_ms = 0;
    drink_sip_pending_clear();
    bucket_off_clear();
    v7_accum_clear();
}

static uint8_t read_drink_point_adc(uint32_t *out_adc)
{
	uint32_t buf[DRINK40_POINT_SAMPLES];
	uint32_t sum = 0u;
	uint8_t i, j;
	uint32_t t;

	if(out_adc == NULL) {
		return 0u;
	}

	for(i = 0u; i < DRINK40_POINT_SAMPLES; i++) {
		buf[i] = HX710C_Read();
	}
	for(i = 0u; i < (DRINK40_POINT_SAMPLES - 1u); i++) {
		for(j = 0u; j < (DRINK40_POINT_SAMPLES - 1u - i); j++) {
			if(buf[j] > buf[j + 1u]) {
				t = buf[j];
				buf[j] = buf[j + 1u];
				buf[j + 1u] = t;
			}
		}
	}
	for(i = DRINK40_POINT_TRIM; i < (DRINK40_POINT_SAMPLES - DRINK40_POINT_TRIM); i++) {
		sum += buf[i];
	}
	*out_adc = sum / (DRINK40_POINT_SAMPLES - (2u * DRINK40_POINT_TRIM));
	return 1u;
}

static void drink_sip_pending_clear(void)
{
	s_sip_pending = 0;
	s_sip_pending_g = 0.0f;
	s_sip_stable_n = 0;
	s_sip_wait_n = 0;
}

static void drink_win_reset(void)
{
	s_win_n = 0;
	drink_sip_pending_clear();
	/* 只清饮水；change 由结算/全量复位单独处理 */
	s_v7_drink_water = 0.0f;
}

static void drink40_commit_sip(float remain)
{
	long drink_ml = (long)(remain * DRINK_REPORT_FACTOR + 0.5f);
#if DBG_DRINK_EVT
	printf("[DRINK] ml=%ld g=%d\r\n", drink_ml, (int)remain);
#endif
	mcu_dp_value_update(DPID_WATER_QUANTITY, drink_ml);
	mcu_dp_value_update(DPID_DRINK_FREQUENCY, 1);
	s_total_drink += (float)drink_ml;
	s_drink_times++;
	/* 系数后的真实水量：App 上报与库存扣减同一套 drink_ml */
	drink_inventory_apply((float)drink_ml, 1u);
}

/* 首次采样：20 点全部填成该值当基线，不判决；之后每点顶掉最老一点再判 */
static void drink_win_fill(uint32_t adc)
{
	uint8_t i;

	for(i = 0u; i < DRINK40_WIN_POINTS; i++) {
		s_win_adc[i] = adc;
	}
	s_win_n = (uint8_t)DRINK40_WIN_POINTS;
}

/* CHANGE(饮水40s滑动窗)：未满则追加；已满则丢掉最老一点再写入最新点 */
static void drink_win_push(uint32_t adc)
{
	uint8_t i;

	if(s_win_n < DRINK40_WIN_POINTS) {
		s_win_adc[s_win_n] = adc;
		s_win_n++;
		return;
	}
	for(i = 0u; i < (DRINK40_WIN_POINTS - 1u); i++) {
		s_win_adc[i] = s_win_adc[i + 1u];
	}
	s_win_adc[DRINK40_WIN_POINTS - 1u] = adc;
}



/* CHANGE(饮水40s测试)：库存加减后刷新 %，不跟活秤绝对克重 */
static void drink_inventory_apply(float delta_g, uint8_t is_drink)
{
	float Pw;
	int raw_percent;

	(void)is_drink;

	if(!s_water_state_valid) {
		return;
	}

	water_total_weight_g -= delta_g;
	if(water_total_weight_g < pct_zero_g()) {
		water_total_weight_g = pct_zero_g();
	}
	/* 允许超过校准 100% 克重（满水按压当加水）；显示/灯/DP 仍封顶 100% */
	if(water_total_weight_g > WATER_WEIGHT_MAX_G) {
		water_total_weight_g = WATER_WEIGHT_MAX_G;
	}
	Current_Water_weight = water_total_weight_g;
	Pw = ((Current_Water_weight - pct_zero_g()) / pct_span_g());
	raw_percent = (int)(Pw * 100);
	if(raw_percent < 0) {
		raw_percent = 0;
	}
	if(raw_percent > 100) {
		raw_percent = 100;
	}
	current_percent = (uint8_t)raw_percent;
	percent_dp_report_if_step();
	Write_flag = 1;
}

/* --------------------------------------------------------------------------
 * 蒸发扣库存（不跟活秤、不报饮水；无积欠补扣）
 *   满 1h 置 s_evap_pending=1；主循环正常则扣 1h 并清 0
 *   离位 / 清洗中 / 校准中：不处理、不清标记，等恢复后再扣这一次
 *   暂停 2g/h；开+感应 3.0 / 间歇 3.5 / 持续 4.0；clear_Mode 等 2.0
 * -------------------------------------------------------------------------- */
#define EVAP_SEC_PER_HOUR     3600u
#define EVAP_G_PAUSE          2.0f
#define EVAP_G_INDUCTION      2.0f
#define EVAP_G_INTERVAL       3.0f
#define EVAP_G_CONTINUE       3.5f

static uint16_t s_evap_sec = 0u;
static volatile uint8_t s_evap_pending = 0u;

void evap_second_tick(void)
{
	if(s_evap_pending != 0u) {
		return; /* 有待处理则不再累秒，避免叠小时 */
	}
	s_evap_sec++;
	if(s_evap_sec >= EVAP_SEC_PER_HOUR) {
		s_evap_sec = 0u;
		s_evap_pending = 1u;
	}
}

static float evap_rate_g_hour(void)
{
	/* switch_1_flag：1=暂停→2g；0=运行→按模式 */
	if(switch_1_flag != 0u) {
		return EVAP_G_PAUSE;
	}
	switch(key_mach_flag) {
	case continue_Mode:
		return EVAP_G_CONTINUE;
	case interval_Mode:
		return EVAP_G_INTERVAL;
	case induction_Mode:
		return EVAP_G_INDUCTION;
	default:
		/* clear_Mode 等：按暂停速率 2g/h */
		return EVAP_G_PAUSE;
	}
}

void evap_inventory_poll(void)
{
	float delta_g;

	if(s_evap_pending == 0u) {
		return;
	}

	/* 异常：不消费标记，等正常后再处理 */
	if(!s_water_state_valid) {
		return;
	}
	if(s_bucket_off != 0u) {
		return;
	}
	if(clean_state != WATERPUR_IDLE) {
		return;
	}
	if(Calc_flag != _Cali_Null) {
		return;
	}

	delta_g = evap_rate_g_hour();
#if DBG_LIVE_WT_PRINT || DBG_MAIN_PRINT
	printf("[EVAP] -%.1f pause=%u mode=%u inv0=%d\r\n",
	       (double)delta_g, (unsigned)switch_1_flag,
	       (unsigned)key_mach_flag, (int)water_total_weight_g);
#endif
	drink_inventory_apply(delta_g, 0u);
	s_evap_pending = 0u;
#if DBG_LIVE_WT_PRINT || DBG_MAIN_PRINT
	printf("[EVAP] ok inv=%d pct=%d\r\n",
	       (int)water_total_weight_g, (int)current_percent);
#endif
}

/* ===== 饮水统计判决（V8/V9 参数见文件头宏）=====
 * 邻点差分（正=变轻）有符号累加：死区 / drink / change
 * 连续死区满 STABLE_NEED：先加减水，再饮水
 * 会话超时：change 合格→活重冲；drink 超时只清不入账
 * 报喝：滤芯在位（V8 过程中也清/挡累加；V9 仅上报时检查）
 * ===== */

static void v7_win_rebase(void);
static uint8_t v7_change_qualified(void);
static void v7_ui_after_inventory(void);
static void v7_change_flush_live(void);

static void v7_accum_clear(void)
{
	s_v7_drink_water = 0.0f;
	s_v7_change_water = 0.0f;
	s_v7_dead_n = 0u;
	s_v7_session_ms = 0u;
}

static void v7_drink_clear(void)
{
	s_v7_drink_water = 0.0f;
}

static void v7_change_clear(void)
{
	s_v7_change_water = 0.0f;
}

static uint8_t v7_has_residual(void)
{
	float ad;
	float ac;

	ad = s_v7_drink_water;
	if(ad < 0.0f) {
		ad = -ad;
	}
	ac = s_v7_change_water;
	if(ac < 0.0f) {
		ac = -ac;
	}
	return ((ad >= 0.5f) || (ac >= 0.5f)) ? 1u : 0u;
}

/* 有效饮水/加减水入账后刷新会话超时窗口 */
static void v7_mark_valid_event(void)
{
	s_v7_session_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* 拆窗重建基线 */
static void v7_win_rebase(void)
{
	s_win_n = 0;
	drink_sip_pending_clear();
}

static uint8_t v7_change_qualified(void)
{
	float ac;

	ac = s_v7_change_water;
	if(ac < 0.0f) {
		ac = -ac;
	}
	return ((ac >= V7_CHANGE_MIN_G) && (ac <= V7_CHANGE_MAX_G)) ? 1u : 0u;
}

static uint8_t v7_drink_qualified(void)
{
	return ((s_v7_drink_water >= V7_DRINK_MIN_G) &&
	        (s_v7_drink_water <= V7_DRINK_MAX_G)) ? 1u : 0u;
}

/* PA4：低电平=滤芯在位（与报警语义一致，此处只读不做消抖） */
static uint8_t v7_filter_present(void)
{
	return (DRINK_HALL() == 0u) ? 1u : 0u;
}

/* 区间合格且滤芯在位才允许报饮水 */
static uint8_t v7_drink_can_report(void)
{
	return ((v7_drink_qualified() != 0u) && (v7_filter_present() != 0u)) ? 1u : 0u;
}

/* 改库存后：灯档跟库存，并上报当前 5% 档百分比 */
static void v7_ui_after_inventory(void)
{
	uint8_t ledn;

	ledn = LED_Weight_Check();
	if(clean_state == WATERPUR_IDLE) {
		if(ledn != LED_NUM_VALL) {
			LED_NUM_VALL = ledn;
			LED_NUM_VALL_flag = 1;
		}
	}
	percent_dp_report();
}

/* 合格 change：窗末活重冲库存 + UI */
static void v7_change_flush_live(void)
{
	float w_live;

	if(s_win_n == 0u) {
		return;
	}
	w_live = drink_win_last_g();
#if DBG_DRINK_EVT
	printf("[CHG] flush=%d live=%d a=%lu i=%d\r\n",
	       (int)s_v7_change_water, (int)w_live,
	       (unsigned long)((s_win_n != 0u) ? s_win_adc[s_win_n - 1u] : 0u),
	       (int)water_total_weight_g);
#endif
	drink_inventory_flush_live(w_live);
	v7_ui_after_inventory();
	v7_accum_clear();
	v7_win_rebase();
}

/*
 * 会话超时兜底（V8=30s / V9=5min）：
 * |change| 合格 → 活重冲；drink 只清不入账；其余清残留重采
 */
static void v7_session_timeout_poll(void)
{
	uint32_t now_ms;

	if(v7_has_residual() == 0u) {
		s_v7_session_ms = 0u;
		return;
	}
	now_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
	if(s_v7_session_ms == 0u) {
		s_v7_session_ms = now_ms;
		return;
	}
	if((now_ms - s_v7_session_ms) < V7_NO_EVENT_TIMEOUT_MS) {
		return;
	}

	if(v7_change_qualified() != 0u) {
#if DBG_DRINK_EVT
		printf("[TO] chg dk=%d ch=%d i=%d\r\n",
		       (int)s_v7_drink_water, (int)s_v7_change_water,
		       (int)water_total_weight_g);
#endif
		v7_change_flush_live();
		return;
	}

#if DBG_DRINK_EVT
	printf("[TO] drop dk=%d ch=%d i=%d\r\n",
	       (int)s_v7_drink_water, (int)s_v7_change_water,
	       (int)water_total_weight_g);
#endif
	/* drink 超时不入账，与 change 残留一并清除 */
	v7_accum_clear();
	v7_win_rebase();
}


/* 满 V7_STABLE_NEED 次死区：先加减水，再饮水 */
static void v7_settle_stable(void)
{
	if(v7_change_qualified() != 0u) {
		v7_change_flush_live();
		return;
	}

	/* change 未合格：丢掉 change 残留，再判饮水 */
	if((s_v7_change_water > 0.5f) || (s_v7_change_water < -0.5f)) {
#if DBG_DRINK_EVT
		printf("[CLR] chg=%d\r\n", (int)s_v7_change_water);
#endif
		v7_change_clear();
	}

	if(v7_drink_can_report() != 0u) {
#if DBG_DRINK_EVT
		printf("[DRINK] ok g=%d a=%lu i=%d\r\n",
		       (int)s_v7_drink_water,
		       (unsigned long)((s_win_n != 0u) ? s_win_adc[s_win_n - 1u] : 0u),
		       (int)water_total_weight_g);
#endif
		drink40_commit_sip(s_v7_drink_water);
		v7_ui_after_inventory();
		v7_drink_clear();
		v7_mark_valid_event();
		v7_win_rebase();
	} else {
#if DBG_DRINK_EVT
		if((s_v7_drink_water > 0.5f) || (s_v7_drink_water < -0.5f)) {
			printf("[CLR] dk=%d f=%u i=%d\r\n",
			       (int)s_v7_drink_water,
			       (unsigned)v7_filter_present(),
			       (int)water_total_weight_g);
		}
#endif
		v7_drink_clear();
	}
	s_v7_dead_n = 0u;
}

static void drink40_judge_window_v7(void)
{
	float d;
	float ad;
	uint8_t i_prev;
	uint8_t i_last;

	/* 与主循环门控一致：清洗/校准不累加、不结算 */
	if(Calc_flag != _Cali_Null) {
		return;
	}
	if(clean_state != WATERPUR_IDLE) {
		return;
	}

#if (DRINK_ALG_VER == 8)
	/* V8：滤芯不在位清 drink 残留；加减水仍可静稳 */
	if(v7_filter_present() == 0u) {
		v7_drink_clear();
	}
#endif

	v7_session_timeout_poll();

	if(s_win_n < 2u) {
		return;
	}

	i_last = (uint8_t)(s_win_n - 1u);
	i_prev = (uint8_t)(s_win_n - 2u);
	/* 正=变轻（取水/喝水），负=变重（加水） */
	d = drink_adc_to_g(s_win_adc[i_prev]) - drink_adc_to_g(s_win_adc[i_last]);
	ad = d;
	if(ad < 0.0f) {
		ad = -ad;
	}

	if(ad < V7_DEADBAND_G) {
		if(s_v7_dead_n < 255u) {
			s_v7_dead_n++;
		}
#if DBG_DRINK_EVT
		printf("[D] d=%d st=%u/%u dk=%d ch=%d a=%lu i=%d R=%u\r\n",
		       (int)d, (unsigned)s_v7_dead_n, (unsigned)V7_STABLE_NEED,
		       (int)s_v7_drink_water, (int)s_v7_change_water,
		       (unsigned long)s_win_adc[i_last],
		       (int)water_total_weight_g, (unsigned)s_is_stable);
#endif
		if(s_v7_dead_n >= V7_STABLE_NEED) {
			v7_settle_stable();
		}
		return;
	}

	/* 非死区：打断静稳，按档累加 */
	s_v7_dead_n = 0u;
	if(ad <= V7_SIP_MAX_G) {
#if (DRINK_ALG_VER == 8)
		/* V8：滤芯不在位不进 drink */
		if(v7_filter_present() != 0u) {
			s_v7_drink_water += d;
		}
#else
		/* V9：过程可累加，上报时再查滤芯 */
		s_v7_drink_water += d;
#endif
	} else {
		s_v7_change_water += d;
	}
	if((s_v7_session_ms == 0u) && (v7_has_residual() != 0u)) {
		s_v7_session_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
	}
#if DBG_DRINK_EVT
	printf("[D] d=%d st=0/%u dk=%d ch=%d a=%lu i=%d R=%u\r\n",
	       (int)d, (unsigned)V7_STABLE_NEED,
	       (int)s_v7_drink_water, (int)s_v7_change_water,
	       (unsigned long)s_win_adc[i_last],
	       (int)water_total_weight_g, (unsigned)s_is_stable);
#endif
}
/* ===== 饮水统计判决结束 ===== */

/*
 * 滤芯霍尔缺失（PA4 非低），由 alarm_poll 即时调用（不等 3 次确认）。
 * V8：清 drink 累加；V9：空操作（仅 v7_drink_can_report 时查滤芯）。
 */
void drink_on_filter_absent(void)
{
#if (DRINK_ALG_VER == 8)
	v7_drink_clear();
#else
	(void)0;
#endif
}

void drink_detection_reset(void)
{
#if DBG_DRINK_EVT
	printf("[CLR] det dk=%d ch=%d i=%d\r\n",
	       (int)s_v7_drink_water, (int)s_v7_change_water,
	       (int)water_total_weight_g);
#endif
	drink_win_reset();
	s_last_sample_ms = 0;
	bucket_off_clear();
	v7_accum_clear();
}

/*
 * 间歇/感应：跟踪 PA12。
 * 边沿 → 清饮水窗并进入禁采；禁采期内不采样。
 * 另：PA12 需连续不变满 STABLE_MS 才允许采（与禁采叠加，取更严）。
 */
static uint8_t drink_pump_gate_ok(uint32_t now_ms)
{
	static uint8_t s_last_pump = 0xFFu;
	static uint32_t s_edge_ms = 0u;
	static uint32_t s_stable_since_ms = 0u;
	uint8_t pump_on;
	uint8_t gated;

	gated = ((key_mach_flag == interval_Mode) ||
	         (key_mach_flag == induction_Mode)) ? 1u : 0u;
	if(gated == 0u) {
		s_last_pump = 0xFFu;
		return 1u;
	}

	pump_on = (GPIO_ReadInputBit(GPIOA, GPIO_PIN_12) != Bit_RESET) ? 1u : 0u;
	if(s_last_pump == 0xFFu) {
		s_last_pump = pump_on;
		s_edge_ms = now_ms;
		s_stable_since_ms = now_ms;
		drink_detection_reset();
#if DBG_DRINK_EVT
		printf("[DRINK] pump gate init on=%u\r\n", (unsigned)pump_on);
#endif
		return 0u;
	}
	if(pump_on != s_last_pump) {
		s_last_pump = pump_on;
		s_edge_ms = now_ms;
		s_stable_since_ms = now_ms;
		drink_detection_reset();
#if DBG_DRINK_EVT
		printf("[DRINK] pump edge on=%u blank\r\n", (unsigned)pump_on);
#endif
		return 0u;
	}

	if((now_ms - s_edge_ms) < DRINK_PUMP_BLANK_MS) {
		return 0u;
	}
	if((now_ms - s_stable_since_ms) < DRINK_PUMP_STABLE_MS) {
		return 0u;
	}
	return 1u;
}

void new_drink_detection(void)
{
	uint32_t now_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
	uint32_t elapsed;
	uint32_t point_adc;

	if(drink_pump_gate_ok(now_ms) == 0u) {
		return;
	}

	elapsed = now_ms - s_last_sample_ms;
	if((s_last_sample_ms != 0u) && (elapsed < DRINK40_POINT_PERIOD_MS)) {
		return;
	}

#if DBG_DRINK_PRINT
	printf("[DRINK] sample..\r\n");
#endif
	if(!read_drink_point_adc(&point_adc)) {
#if DBG_DRINK_PRINT
		printf("[DRINK] sample fail\r\n");
#endif
		return;
	}
	s_last_sample_ms = now_ms;

	if(s_win_n == 0u) {
		drink_win_fill(point_adc);
		return;
	}
	drink_win_push(point_adc);
	drink40_judge_window_v7();
}

void alarm_recovery_weight()
{
	/* CHANGE：消警不用 ADC 改库存、不写 Flash；稳定后由饮水/加水事件更新水位 */
	reset_device_stable();
}
