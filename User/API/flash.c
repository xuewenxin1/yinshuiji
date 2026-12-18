#include "flash.h"

unsigned char nbuff_5555[] = {0x55,0x55,0x55,0x55};
unsigned char nbuff_AAAA[] = {0xAA,0xAA,0xAA,0xAA};

/**
* @brief  写入Flash
* @waing  
* @param  address  写入的地址
* @param  pBuffer  写入的数据
* @param  Numlengh 写入的长度
* @example 
**/
void WriteFlash(uint32_t address,uint8_t *pBuffer,uint32_t Numlengh)
{
	uint32_t i ,temp;

	FMC_Unlock();
	
	for(i = 0; i < Numlengh;i+= 4)
	{
		temp =  (uint32_t)pBuffer[i+3]<<24;
		temp |=  (uint32_t)pBuffer[i+2]<<16;
		temp |=  (uint32_t)pBuffer[i+1]<<8;
		temp |=  (uint32_t)pBuffer[i];

		FMC_ProgramWord(address+i,temp);//将数据按字节写入flash

	}
  FMC_Lock();
}



//void Write_Flash(uint32_t address,uint8_t *pBuffer,uint32_t Numlengh)
//{
//	uint32_t i ,temp;

//	FMC_Unlock();
//	
//	for(i = 0; i < Numlengh;i+= 4)
//	{
//		temp =  (uint32_t)pBuffer[i+3]<<24;
//		temp |=  (uint32_t)pBuffer[i+2]<<16;
//		temp |=  (uint32_t)pBuffer[i+1]<<8;
//		temp |=  (uint32_t)pBuffer[i];

//		FMC_ProgramWord(address+i,*(volatile uint32_t *)&temp);//将数据按字节写入flash

//	}
//  FMC_Lock();
//}




//unsigned int Updater_copyFlash(void *dest,void *src,unsigned int size) {
//    volatile uint32_t dest_hw = (uint32_t)dest;
//    volatile uint32_t src_hw = (uint32_t)src;
//    uint32_t nhw = (size % 2 == 0) ? (size / 2) : (size / 2 + 1);   /* Half words need to be copy. */
//    volatile FMC_STATE_T flash_status = FMC_STATE_COMPLETE;
//    uint16_t data = 0;
//    for ( int nword = 0; nword < nhw; nword++ ){
//        data = *(uint16_t*)src_hw;
//        flash_status = FMC_ProgramHalfWord(dest_hw,data);
//        if ( flash_status != FMC_STATE_COMPLETE ){
//            printf("Error occured\r\n");
//            switch ((uint8_t) flash_status ){
//                case FMC_STATE_BUSY: printf("Error occured:BUSY\r\n"); break;
//                case FMC_STATE_PG_ERR: printf("Error occured:ERROR PG\r\n"); break;
//                case FMC_STATE_WRP_ERR: printf("Error occured:ERROR WRP\r\n"); break;
//                case FMC_STATE_TIMEOUT: printf("Error occured:TIMEOUT\r\n"); break;

//            }
//            break;
//        }
//        src_hw += 2;
//        dest_hw += 2;
//    }
//    return size;
//}

/**
* @brief  读取Flash测试程序
* @waing  
* @param  address  读取的地址
* @example 
**/
uint32_t ReadFlashTest(uint32_t addr)
{
	uint32_t temp = *(__IO uint32_t*)(addr);
	return temp;
}

float ReadFlash(uint32_t addr)    /**********读浮点数********/
{
	float temp = *(__IO float*)(addr);
	return temp;
}


/**
* @brief  擦除1K大小的Flash
* @waing  
* @param  address  擦除的地址
* @example 
**/
int EarseFlash_1K(uint32_t address)
{

  FMC_Unlock();
	//检验输入的地址是不是1K的倍数
	if(address % 1024 == 0)
	{
		FMC_ErasePage(address);
	}
	else
	{
		return 0;
	}
  FMC_Lock();
	return 1;
}
