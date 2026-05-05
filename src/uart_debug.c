#include "uart_debug.h"
#include "hal_data.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"
#include <stdio.h>
/*RX614   TX613*/
/* ------------------------------------------------------------------ */
/*  队列与同步对象（静态分配，与项目风格一致）                          */
/* ------------------------------------------------------------------ */
QueueHandle_t g_uart7_tx_queue = NULL;
QueueHandle_t g_uart7_rx_queue = NULL;

static SemaphoreHandle_t s_tx_done_sem = NULL;

static StaticQueue_t     s_tx_queue_struct;
static uint8_t           s_tx_queue_buf[DEBUG_TX_QUEUE_LEN];
static StaticQueue_t     s_rx_queue_struct;
static uint8_t           s_rx_queue_buf[DEBUG_RX_QUEUE_LEN];
static StaticSemaphore_t s_tx_sem_struct;

/* 注意: g_fsp_common_initialized 在 ra_gen/main.c 中定义 */
extern bool g_fsp_common_initialized;

/* 注意: g_uart2_tx_complete 在 uart2_voice.c 中定义，这里直接引用 */

/* ------------------------------------------------------------------ */
/*  uart_debug_init                                                     */
/*  在第一个任务入口最开始调用一次                                      */
/* ------------------------------------------------------------------ */
void uart_debug_init(void)
{
    /* 等待 HAL 层初始化完成，确保 g_uart7 硬件描述符就绪 */
    while (g_fsp_common_initialized == false) {}

    g_uart7_tx_queue = xQueueCreateStatic(DEBUG_TX_QUEUE_LEN,
                                          sizeof(uint8_t),
                                          s_tx_queue_buf,
                                          &s_tx_queue_struct);

    g_uart7_rx_queue = xQueueCreateStatic(DEBUG_RX_QUEUE_LEN,
                                          sizeof(uint8_t),
                                          s_rx_queue_buf,
                                          &s_rx_queue_struct);

    /* 初始 Give，使第一次发送无需等待 */
    s_tx_done_sem = xSemaphoreCreateBinaryStatic(&s_tx_sem_struct);
    xSemaphoreGive(s_tx_done_sem);

    fsp_err_t err = R_SCI_UART_Open(g_uart7.p_ctrl, g_uart7.p_cfg);
    assert(FSP_SUCCESS == err);
}

/* ------------------------------------------------------------------ */
/*  uart7_callback                                                      */
/*  函数名由 RASC hal_data.h 固定声明，不可改名                        */
/* ------------------------------------------------------------------ */
void uart7_callback(uart_callback_args_t *p_args)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    switch (p_args->event)
    {
        case UART_EVENT_TX_COMPLETE:
            if (s_tx_done_sem != NULL)
                xSemaphoreGiveFromISR(s_tx_done_sem, &xHigherPriorityTaskWoken);
            break;

        case UART_EVENT_RX_CHAR:
        {
            /* 无 DMA 时每收到 1 字节触发此事件，数据在 p_args->data */
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            if (g_uart7_rx_queue != NULL)
                xQueueSendFromISR(g_uart7_rx_queue, &ch, &xHigherPriorityTaskWoken);
            break;
        }

        default:
            break;
    }

    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* ------------------------------------------------------------------ */
/*  debug_uart_task                                                     */
/*  专用发送任务：从 TX 队列逐字节通过 UART7 发出                       */
/* ------------------------------------------------------------------ */
void debug_uart_task(void *pvParameters)
{
    (void)pvParameters;
    uint8_t ch;

    for (;;)
    {
        if (xQueueReceive(g_uart7_tx_queue, &ch, portMAX_DELAY) == pdTRUE)
        {
            /* 等待上一字节发送完成后再发下一字节 */
            xSemaphoreTake(s_tx_done_sem, portMAX_DELAY);
            R_SCI_UART_Write(g_uart7.p_ctrl, &ch, 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  vApplicationStackOverflowHook                                        */
/*  FreeRTOS configCHECK_FOR_STACK_OVERFLOW=2 时调用                    */
/*  注意：此回调中禁止调用 printf，避免双重栈溢出                        */
/* ------------------------------------------------------------------ */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;

    /* 用 __BKPT 让调试器在此停下，定位溢出的任务名(pcTaskName) */
    __BKPT(0xEE);

    /* 如果没有调试器连接，触发系统复位 */
    volatile uint32_t *pAIRCR = (volatile uint32_t *)(0xE000ED0CU);
    *pAIRCR = 0x05FA0004U;  /* AIRCR = VECTKEY | SYSRESETREQ */
    while (1) { __NOP(); }
}

/* ------------------------------------------------------------------ */
/*  Keil AC6 MicroLIB 重定向                                           */
/*  需在 Keil: Project -> Options -> Target -> 勾选 Use MicroLIB       */
/* ------------------------------------------------------------------ */
#if defined(__ARMCC_VERSION)

int fputc(int ch, FILE *f)
{
    (void)f;
    if (g_uart7_tx_queue == NULL)
        return ch;   /* 队列未初始化，丢弃 */
    uint8_t byte = (uint8_t)ch;
    xQueueSend(g_uart7_tx_queue, &byte, pdMS_TO_TICKS(10));
    return ch;
}

int fgetc(FILE *f)
{
    (void)f;
    uint8_t ch = 0;
    /* UART7 现在是调试串口，不用于输入 */
    return (int)ch;
}

#endif /* __ARMCC_VERSION */
