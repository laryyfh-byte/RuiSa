#include "uart8.h"
#include "shared_data.h"
#include "uart_display.h"
#include "hal_data.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>

/* ------------------------------------------------------------------ */
/*  UART8 RX 队列（摄像头原始字节流）                                   */
/* ------------------------------------------------------------------ */
#define CAM_RX_QUEUE_LEN  64

QueueHandle_t g_uart8_rx_queue = NULL;

static StaticQueue_t s_rx_queue_struct;
static uint8_t       s_rx_queue_buf[CAM_RX_QUEUE_LEN];

/* ------------------------------------------------------------------ */
/*  跌倒检测状态                                                        */
/* ------------------------------------------------------------------ */
static volatile uint8_t s_fall_detected = 0;

/* ------------------------------------------------------------------ */
/*  跌倒检测接口                                                        */
/* ------------------------------------------------------------------ */
uint8_t camera_get_fall_status(void)
{
    return s_fall_detected;
}

void camera_clear_fall_status(void)
{
    s_fall_detected = 0;
}

/* ------------------------------------------------------------------ */
/*  初始化                                                              */
/* ------------------------------------------------------------------ */
void uart8_init(void)
{
    g_uart8_rx_queue = xQueueCreateStatic(CAM_RX_QUEUE_LEN,
                                          sizeof(uint8_t),
                                          s_rx_queue_buf,
                                          &s_rx_queue_struct);

    fsp_err_t err = R_SCI_UART_Open(g_uart8.p_ctrl, g_uart8.p_cfg);
    assert(FSP_SUCCESS == err);
}

/* ------------------------------------------------------------------ */
/*  回调（中断上下文）                                                  */
/* ------------------------------------------------------------------ */
void uart8_callback(uart_callback_args_t *p_args)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (p_args->event == UART_EVENT_RX_CHAR)
    {
        uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
        if (g_uart8_rx_queue != NULL)
            xQueueSendFromISR(g_uart8_rx_queue, &ch, &xHigherPriorityTaskWoken);
    }

    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* ------------------------------------------------------------------ */
/*  帧解析：阻塞等待一个完整帧                                          */
/*  格式: [0x2C] [0x00] [data] [0x5B]   — data: 0x00=正常, 0x01=跌倒   */
/* ------------------------------------------------------------------ */
static int recv_frame(cam_frame_t *frame)
{
    uint8_t ch;

    /* 等待帧头 0x2C */
    do {
        if (xQueueReceive(g_uart8_rx_queue, &ch, portMAX_DELAY) != pdTRUE)
            return 0;
    } while (ch != CAM_FRAME_HEADER);

    /* 读取中间 2 字节: [0x00] [data] */
    uint8_t header_dummy;   /* 固定为 0x00 */
    if (xQueueReceive(g_uart8_rx_queue, &header_dummy, pdMS_TO_TICKS(100)) != pdTRUE)
        return 0;   /* 超时，丢弃此帧 */
    if (xQueueReceive(g_uart8_rx_queue, &frame->value, pdMS_TO_TICKS(100)) != pdTRUE)
        return 0;   /* 超时，丢弃此帧 */

    /* 验证帧尾 0x5B */
    if (xQueueReceive(g_uart8_rx_queue, &ch, pdMS_TO_TICKS(100)) != pdTRUE)
        return 0;
    if (ch != CAM_FRAME_TAIL)
        return 0;

    frame->valid = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/*  摄像头帧解析任务                                                    */
/* ------------------------------------------------------------------ */
static void screen_send_fall_status(void)
{
    char cmd[24];
    const char *fall_str = g_vitals_data.fall ? "是" : "否";
    snprintf(cmd, sizeof(cmd), "A.g_play.txt=\"%s\"\xff\xff\xff", fall_str);
    /* 直接通过 UART5 发送，不依赖 uart5_display_task 的 50ms 轮询 */
    uart5_safe_send((const uint8_t *)cmd, (uint8_t)strlen(cmd));
}

void camera_task(void *pvParameters)
{
    (void)pvParameters;
    cam_frame_t frame;

    printf("[Camera] Task started, waiting for frames...\r\n");

    for (;;)
    {
        if (!recv_frame(&frame))
            continue;

        printf("[Camera] Frame received: value=%u\r\n", (unsigned)frame.value);

        /* 跌倒检测: value=1 跌倒, value=0 正常 */
        if (frame.value == 1)
        {
            s_fall_detected = 1;
            g_vitals_data.fall = 1;

            /* 直接发送跌倒状态到主屏（A.g_play 组件） */
            screen_send_fall_status();
            printf("[Camera] Sent fall status to screen\r\n");

            /* 触发 SOS：跳转到紧急页面 + 信号量联动 */
            g_vitals_data.sos = 1;

            /* 直接发送 page 29 跳转命令（双保险，确保屏幕立即响应） */
            const char jump_cmd[] = "page 29\xff\xff\xff";
            uart5_safe_send((const uint8_t *)jump_cmd, sizeof(jump_cmd) - 1);
            printf("[Camera] Sent page jump command\r\n");

            /* 信号量触发 uart5_display_task 中的备用联动路径 */
            if (s_sos_event_sem != NULL)
            {
                BaseType_t higherPrioTaskWoken = pdFALSE;
                xSemaphoreGiveFromISR(s_sos_event_sem, &higherPrioTaskWoken);
                portYIELD_FROM_ISR(higherPrioTaskWoken);
                printf("[Camera] Fall detected — SOS semaphore triggered\r\n");
            }
        }
        else if (frame.value == 0)
        {
            s_fall_detected = 0;
            g_vitals_data.fall = 0;
            /* 恢复正常状态时也更新屏幕 */
            screen_send_fall_status();
        }
    }
}
