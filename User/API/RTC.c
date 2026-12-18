#include "RTC.h"

void RTC_Init(void)
{
		RTC_Config_T Struct;
    /* Enable PMU periph clock */
    RCM_EnableAPB1PeriphClock(RCM_APB1_PERIPH_PMU);
    /* Enable Access Backup */
    PMU_EnableBackupAccess();
    /* Enable LSI */
    RCM_EnableLSI();
    /* wait until LSI is ready */
    while (RCM_ReadStatusFlag(RCM_FLAG_LSIRDY) == RESET);
    /* Select LSI as RTC clock */
    RCM_ConfigRTCCLK(RCM_RTCCLK_LSI);
    /* Enable RTC clock */
    RCM_EnableRTCCLK();
    RTC_DisableWriteProtection();
    RTC_WaitForSynchro();
    /* LSI */
    RTC_ConfigStructInit(&Struct);
    Struct.AsynchPrediv = 0X63;
    Struct.SynchPrediv  = 0X18F;
    RTC_Config(&Struct);
		/* 不再悬空停在 Init 模式，否则首次 ConfigDate 易失败、读回仍是 2000-01-01 */
}



void RTC_Cali(uint8_t time[])                //用来时间校准，放到涂鸦校准时间函数里面 
{
			RTC_DATE_T DateStruct;
			RTC_TIME_T TimeStruct;	
	
			RTC_ConfigTimeStructInit(&TimeStruct);
			RTC_ConfigDateStructInit(&DateStruct);

			TimeStruct.minutes = time[5];	
			TimeStruct.seconds = time[6];	
			DateStruct.year = time[1];		
			DateStruct.month = time[2];		
			DateStruct.date = time[3];	
			TimeStruct.hours = time[4];		
			DateStruct.weekday =time[7];
			RTC_ConfigTime(RTC_FORMAT_BIN, &TimeStruct); 
			RTC_ConfigDate(RTC_FORMAT_BIN, &DateStruct);
			(void)RTC_WaitForSynchro();
}

/*
 * 写完后连续读回 times 次：年月日须与云端 time[1..3] 一致。
 * 避免首次校时硬件未生效时把 2000-01-01 当今天。
 */
uint8_t RTC_Cali_Readback_OK(uint8_t time[], uint8_t times)
{
	RTC_DATE_T DateStruct;
	uint8_t i;

	if(time == 0 || times < 1u) {
		return 0u;
	}

	(void)RTC_WaitForSynchro();
	for(i = 0u; i < times; i++) {
		RTC_ReadDate(RTC_FORMAT_BIN, &DateStruct);
		if(DateStruct.year != time[1] ||
		   DateStruct.month != time[2] ||
		   DateStruct.date != time[3]) {
			return 0u;
		}
	}
	return 1u;
}
