
#ifndef __BSP_FLASH_H
#define __BSP_FLASH_H


#include "main.h"

extern unsigned char nbuff_5555[];
extern unsigned char nbuff_AAAA[];

#define FLASH_BASE_ADDR 0x8000000 

#define APP1  0x1800
#define APP2  0x8C00
#define UPFLAG1 0x1000

#define APP1ADDR (FLASH_BASE_ADDR + APP1)    //0x08001800
#define APP2ADDR (FLASH_BASE_ADDR + APP2)   // 0x08008C00
#define UPFLAGADDR   (FLASH_BASE_ADDR + UPFLAG1)   // 0x08001000

void ReadFlash(uint32_t address,uint8_t *Nbuffer ,uint32_t  length);//FLASH的8位的读取函数
void WriteFlash(uint32_t address,uint8_t *pBuffer,uint32_t Numlengh);//FLASH的8位的写入函数

int EarseFlash_1K(uint32_t address);//擦除1K大小的Flash
uint32_t ReadFlashTest(uint32_t addr);//读取目的地址的数据
void update_firmware(uint32_t SourceAddress,uint32_t TargetAddress);//固件升级函数



#endif
