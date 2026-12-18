#ifndef __UART_CMD_H_
#define __UART_CMD_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* USART2 调试口：校准文本命令（9600 8N1，\r 或 \n 结尾） */
void uart_cmd_rx_byte(uint8_t ch);
void uart_cmd_poll(void);

#ifdef __cplusplus
}
#endif

#endif
