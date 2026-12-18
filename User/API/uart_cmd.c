#include "uart_cmd.h"
#include "HX710C.h"
#include "stdio.h"

#define UART_CMD_LINE_MAX  32u

static char s_line[UART_CMD_LINE_MAX];
static uint8_t s_len = 0u;
static volatile uint8_t s_line_ready = 0u;
static char s_ready_line[UART_CMD_LINE_MAX];

static uint8_t cmd_eq(const char *a, const char *b)
{
	while(*a && *b) {
		char ca = *a;
		char cb = *b;
		if((ca >= 'a') && (ca <= 'z')) {
			ca = (char)(ca - 'a' + 'A');
		}
		if((cb >= 'a') && (cb <= 'z')) {
			cb = (char)(cb - 'a' + 'A');
		}
		if(ca != cb) {
			return 0u;
		}
		a++;
		b++;
	}
	return (*a == '\0' && *b == '\0') ? 1u : 0u;
}

void uart_cmd_rx_byte(uint8_t ch)
{
	uint8_t i;

	if(s_line_ready != 0u) {
		return;
	}
	if((ch == '\r') || (ch == '\n')) {
		if(s_len == 0u) {
			return;
		}
		s_line[s_len] = '\0';
		for(i = 0u; i <= s_len; i++) {
			s_ready_line[i] = s_line[i];
		}
		s_len = 0u;
		s_line_ready = 1u;
		return;
	}
	if(s_len < (UART_CMD_LINE_MAX - 1u)) {
		s_line[s_len++] = (char)ch;
	} else {
		s_len = 0u;
	}
}

static void uart_cmd_dispatch(char *line)
{
	/* 跳过前导空格 */
	while((*line == ' ') || (*line == '\t')) {
		line++;
	}
	if(line[0] == '\0') {
		return;
	}

	if(cmd_eq(line, "CALI ENTER")) {
		(void)cali_uart_enter();
	} else if(cmd_eq(line, "CALI FULL")) {
		(void)cali_uart_full();
	} else if(cmd_eq(line, "CALI EMPTY")) {
		(void)cali_uart_empty();
	} else if(cmd_eq(line, "CALI COMMIT")) {
		(void)cali_uart_commit();
	} else if(cmd_eq(line, "CALI ABORT")) {
		(void)cali_uart_abort();
	} else if(cmd_eq(line, "CALI STATUS")) {
		cali_uart_status();
	} else {
		printf("CALI FAIL CMD\r\n");
	}
}

void uart_cmd_poll(void)
{
	if(s_line_ready == 0u) {
		return;
	}
	uart_cmd_dispatch(s_ready_line);
	s_line_ready = 0u;
}
