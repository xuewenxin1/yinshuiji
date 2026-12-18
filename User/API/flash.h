#ifndef __FLASH_H_
#define __FLASH_H_

#ifdef __cplusplus
extern "C" {
#endif
	
#include "Board.h"
#include "stdio.h"
#include "apm32f0xx_gpio.h"
#include "apm32f0xx_misc.h"
#include "apm32f0xx_fmc.h"


extern unsigned char nbuff_5555[];
extern unsigned char nbuff_AAAA[];

#define FLASH_BASE_ADDR 0x8000000 

#define APP1  0x1800
#define APP2  0x8C00
#define UPFLAG1 0x1000
#define USER_DATA 0x1400
/* 耗材独立页：bootloader 约到 0x0B24，UPFLAG 在 0x1000，中间 0x0C00 空闲 1K */
#define CONSUMABLE_DATA_OFF 0x0C00

#define APP1ADDR (FLASH_BASE_ADDR + APP1)    // 0x08001800
#define APP2ADDR (FLASH_BASE_ADDR + APP2)   // 0x08008C00
#define UPFLAGADDR   (FLASH_BASE_ADDR + UPFLAG1)   // 0x08001000
#define User_Data  (FLASH_BASE_ADDR + USER_DATA)  //0x08001400
#define Consumable_Data (FLASH_BASE_ADDR + CONSUMABLE_DATA_OFF) /* 0x08000C00 */



void WriteFlash(uint32_t address,uint8_t *pBuffer,uint32_t Numlengh);//FLASH的
int EarseFlash_1K(uint32_t address);//擦除1K大小的Flash
//unsigned int Updater_copyFlash(void *dest,void *src,unsigned int size);
uint32_t ReadFlashTest(uint32_t addr);
float ReadFlash(uint32_t addr);
//void Write_Flash(uint32_t address,uint8_t *pBuffer,uint32_t Numlengh);
#ifdef __cplusplus
}
#endif

#endif 
