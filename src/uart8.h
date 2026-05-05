#ifndef UART8_H_
#define UART8_H_

#include <stdint.h>
#include "FreeRTOS.h"
#include "queue.h"

/* ------------------------------------------------------------------ */
/*  帧协议定义                                                          */
/*  字节:  [1]     [2]    [3]    [4]                                    */
/*        0x2C   0x00   data   0x5B   — 固定4字节帧                     */
/*  data: 0x00=正常, 0x01=跌倒检测                                      */
/* ------------------------------------------------------------------ */
#define CAM_FRAME_HEADER   0x2C
#define CAM_FRAME_TAIL     0x5B
#define CAM_DATA_LEN       2       /* 中间2字节: [0x00][data] */
#define CAM_FRAME_LEN      4

/* 解析结果 */
typedef struct {
    uint8_t  value;   /* 摄像头数据值: 0=正常, 1=跌倒（取第3字节） */
    uint8_t  valid;   /* 1=有效帧, 0=无效 */
} cam_frame_t;

/* UART8 RX 队列（供摄像头帧解析任务使用） */
extern QueueHandle_t g_uart8_rx_queue;

/* 初始化 UART8 */
void uart8_init(void);

/* 摄像头帧解析任务入口（由 new_thread1_entry 创建） */
void camera_task(void *pvParameters);

/* 跌倒检测接口 */
uint8_t camera_get_fall_status(void);
void     camera_clear_fall_status(void);

#endif /* UART8_H_ */
