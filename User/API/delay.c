#include "delay.h"




void delay_us(u32 xus)
{
	while(xus--)
	{
			__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();
			__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();
			__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();
			__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();
			__nop();__nop();__nop();__nop();__nop();__nop();__nop();__nop();
	}
}





  





