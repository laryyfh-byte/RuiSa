#ifndef UART_DISPLAY_H_
#define UART_DISPLAY_H_

#include "FreeRTOS.h"
#include "semphr.h"
#include <stdint.h>

/* UART4 互斥锁和 TX 完成信号量（供 uart4.c 使用） */
extern SemaphoreHandle_t s_uart4_mutex;
extern SemaphoreHandle_t s_uart4_tx_sem;

/* SOS 事件信号量（供 uart4.c 触发，uart5 响应） */
extern SemaphoreHandle_t s_sos_event_sem;

void uart5_voice_init(void);
void uart5_send(const uint8_t *buf, uint8_t len);
void uart5_display_task_start(void);

/* 安全发送函数（供 uart4.c 等模块调用） */
void uart5_safe_send(const uint8_t *buf, uint8_t len);

/* 环形缓冲区接收接口 */
uint16_t uart5_rx_available(void);
int      uart5_rx_read(void);
void     uart5_rx_flush(void);

#endif


