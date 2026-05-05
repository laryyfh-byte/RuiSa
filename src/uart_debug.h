#ifndef UART_DEBUG_H_
#define UART_DEBUG_H_

#include "FreeRTOS.h"
#include "queue.h"

/* TX 队列容量（字节），队列满时 printf 字符被丢弃 */
#define DEBUG_TX_QUEUE_LEN   256
/* RX 队列容量（字节） */
#define DEBUG_RX_QUEUE_LEN   64

/* 供 fputc/fgetc 访问的队列句柄 */
extern QueueHandle_t g_uart7_tx_queue;
extern QueueHandle_t g_uart7_rx_queue;

/* 初始化 UART7：创建队列/信号量，打开外设 */
void uart_debug_init(void);

/* 调试发送任务入口，由 new_thread1_entry 创建 */
void debug_uart_task(void *pvParameters);

#endif /* UART_DEBUG_H_ */
