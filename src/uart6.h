#ifndef UART6_H_
#define UART6_H_

#include "hal_data.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"

/* ------------------------------------------------------------------ */
/*  配置参数                                                          */
/* ------------------------------------------------------------------ */
#define WIFI_UART6_TX_QUEUE_LEN    512     /* WiFi发送队列长度 */
#define WIFI_UART6_RX_QUEUE_LEN    512     /* WiFi接收队列长度 */
#define WIFI_UART6_RX_BUF_SIZE     256     /* 环形缓冲区大小 */

/* ------------------------------------------------------------------ */
/*  环形缓冲区结构体                                                   */
/* ------------------------------------------------------------------ */
typedef struct {
    uint8_t  buffer[WIFI_UART6_RX_BUF_SIZE];
    uint16_t head;
    uint16_t tail;
    uint16_t count;
} wifi_ringbuf_t;

/* ------------------------------------------------------------------ */
/*  队列与信号量句柄（外部声明）                                       */
/* ------------------------------------------------------------------ */
extern QueueHandle_t g_uart6_tx_queue;
extern QueueHandle_t g_uart6_rx_queue;

/* ------------------------------------------------------------------ */
/*  函数声明                                                           */
/* ------------------------------------------------------------------ */

/**
 * @brief UART6初始化（WiFi模块用）
 * @note 在WiFi任务入口最开始调用一次
 */
void uart6_wifi_init(void);

/**
 * @brief 发送一帧数据（阻塞直到发送完成）
 * @param data 数据指针
 * @param len  数据长度
 * @return 发送的字节数，或错误码
 */
int uart6_send(const uint8_t *data, uint32_t len);

/**
 * @brief 检查环形缓冲区是否有数据
 * @return 可读字节数
 */
uint16_t uart6_rx_available(void);

/**
 * @brief 从环形缓冲区读取一个字节
 * @param ch 存储读取数据的变量指针
 * @return 0:成功，-1:缓冲区空
 */
int uart6_rx_read(uint8_t *ch);

/**
 * @brief 清空环形缓冲区
 */
void uart6_rx_flush(void);

/**
 * @brief 在环形缓冲区快照中查找子串（不修改环形缓冲区状态）
 * @return 非NULL:找到，NULL:未找到
 */
char *uart6_rx_find_str(const char *str);

/**
 * @brief UART6回调函数（RASC固定声明）
 */
void uart6_callback(uart_callback_args_t *p_args);

#endif /* UART6_H_ */
