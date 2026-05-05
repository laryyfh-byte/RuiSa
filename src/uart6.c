#include "uart6.h"
#include "hal_data.h"
#include <stdio.h>
#include <string.h>

/*RX505  TX506*/
/* ------------------------------------------------------------------ */
/*  队列与同步对象（静态分配）                                          */
/* ------------------------------------------------------------------ */
QueueHandle_t g_uart6_tx_queue = NULL;
QueueHandle_t g_uart6_rx_queue = NULL;

static SemaphoreHandle_t s_tx_done_sem = NULL;

static StaticQueue_t     s_tx_queue_struct;
static uint8_t           s_tx_queue_buf[WIFI_UART6_TX_QUEUE_LEN];
static StaticQueue_t     s_rx_queue_struct;
static uint8_t           s_rx_queue_buf[WIFI_UART6_RX_QUEUE_LEN];
static StaticSemaphore_t s_tx_sem_struct;

/* ------------------------------------------------------------------ */
/*  环形缓冲区（用于WiFi模块接收）                                      */
/* ------------------------------------------------------------------ */
static wifi_ringbuf_t s_wifi_rx_buf;

/* ------------------------------------------------------------------ */
/*  串口状态标志                                                       */
/* ------------------------------------------------------------------ */
static volatile int g_uart6_tx_complete = 0;

/* ------------------------------------------------------------------ */
/*  uart6_wifi_init                                                    */
/*  WiFi模块专用初始化函数                                             */
/* ------------------------------------------------------------------ */
void uart6_wifi_init(void)
{
    /* 初始化环形缓冲区 */
    memset(&s_wifi_rx_buf, 0, sizeof(wifi_ringbuf_t));

    /* 创建TX队列 */
    g_uart6_tx_queue = xQueueCreateStatic(WIFI_UART6_TX_QUEUE_LEN,
                                          sizeof(uint8_t),
                                          s_tx_queue_buf,
                                          &s_tx_queue_struct);

    /* 创建RX队列 */
    g_uart6_rx_queue = xQueueCreateStatic(WIFI_UART6_RX_QUEUE_LEN,
                                          sizeof(uint8_t),
                                          s_rx_queue_buf,
                                          &s_rx_queue_struct);

    /* 初始Give，使第一次发送无需等待 */
    s_tx_done_sem = xSemaphoreCreateBinaryStatic(&s_tx_sem_struct);
    xSemaphoreGive(s_tx_done_sem);

    /* 打开UART6外设 */
    fsp_err_t err = R_SCI_UART_Open(g_uart6.p_ctrl, g_uart6.p_cfg);
    assert(FSP_SUCCESS == err);
}

/* ------------------------------------------------------------------ */
/*  uart6_send                                                         */
/*  阻塞发送一帧数据                                                   */
/* ------------------------------------------------------------------ */
int uart6_send(const uint8_t *data, uint32_t len)
{
    if (NULL == data || 0 == len)
        return -1;

    for (uint32_t i = 0; i < len; i++)
    {
        /* 等待上一字节发送完成 */
        if (xSemaphoreTake(s_tx_done_sem, portMAX_DELAY) != pdTRUE)
            return -1;

        /* 发送一个字节 */
        g_uart6_tx_complete = 0;
        fsp_err_t err = R_SCI_UART_Write(g_uart6.p_ctrl, &data[i], 1);
        if (FSP_SUCCESS != err)
            return -1;
    }

    return (int)len;
}

/* ------------------------------------------------------------------ */
/*  环形缓冲区操作函数                                                 */
/* ------------------------------------------------------------------ */
static void ringbuf_put(uint8_t ch)
{
    if (s_wifi_rx_buf.count >= WIFI_UART6_RX_BUF_SIZE)
    {
        /* 缓冲区满，丢弃最旧的数据 */
        s_wifi_rx_buf.head = (s_wifi_rx_buf.head + 1) % WIFI_UART6_RX_BUF_SIZE;
        s_wifi_rx_buf.count--;
    }

    s_wifi_rx_buf.buffer[s_wifi_rx_buf.tail] = ch;
    s_wifi_rx_buf.tail = (s_wifi_rx_buf.tail + 1) % WIFI_UART6_RX_BUF_SIZE;
    s_wifi_rx_buf.count++;
}

/* ------------------------------------------------------------------ */
/*  uart6_rx_available                                                 */
/* ------------------------------------------------------------------ */
uint16_t uart6_rx_available(void)
{
    return s_wifi_rx_buf.count;
}

/* ------------------------------------------------------------------ */
/*  uart6_rx_read                                                      */
/* ------------------------------------------------------------------ */
int uart6_rx_read(uint8_t *ch)
{
    if (s_wifi_rx_buf.count == 0)
        return -1;

    *ch = s_wifi_rx_buf.buffer[s_wifi_rx_buf.head];
    s_wifi_rx_buf.head = (s_wifi_rx_buf.head + 1) % WIFI_UART6_RX_BUF_SIZE;
    s_wifi_rx_buf.count--;

    return 0;
}

/* ------------------------------------------------------------------ */
/*  uart6_rx_flush                                                     */
/* ------------------------------------------------------------------ */
void uart6_rx_flush(void)
{
    s_wifi_rx_buf.head = 0;
    s_wifi_rx_buf.tail = 0;
    s_wifi_rx_buf.count = 0;
}

/* ------------------------------------------------------------------ */
/*  uart6_rx_find_str                                                  */
/*  在环形缓冲区中查找字符串                                           */
/* ------------------------------------------------------------------ */
char *uart6_rx_find_str(const char *str)
{
    if (NULL == str || s_wifi_rx_buf.count == 0)
        return NULL;

    /* 快照复制，禁止修改 head/tail/count，避免破坏接收状态 */
    uint8_t temp[WIFI_UART6_RX_BUF_SIZE + 1U];
    uint16_t n = s_wifi_rx_buf.count;
    uint16_t i = s_wifi_rx_buf.head;
    uint16_t idx = 0U;
    while (idx < n && idx < WIFI_UART6_RX_BUF_SIZE)
    {
        temp[idx++] = s_wifi_rx_buf.buffer[i];
        i = (uint16_t)((i + 1U) % WIFI_UART6_RX_BUF_SIZE);
    }
    temp[idx] = '\0';

    return strstr((char *)temp, str) ? (char *)1 : NULL; /* 返回值仅表示是否找到，指针无效勿解引用 */
}

/* ------------------------------------------------------------------ */
/*  uart6_callback                                                     */
/*  函数名由RASC hal_data.h固定声明                                    */
/* ------------------------------------------------------------------ */
void uart6_callback(uart_callback_args_t *p_args)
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
            /* 每收到1字节触发此事件，数据在p_args->data */
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            ringbuf_put(ch);
            break;
        }

        default:
            break;
    }

    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* ------------------------------------------------------------------ */
/*  保留原有的语音初始化函数（兼容性）                                  */
/* ------------------------------------------------------------------ */
void uart6_voice_init(void)
{
    fsp_err_t err = FSP_SUCCESS;

    err = R_SCI_UART_Open(g_uart6.p_ctrl, g_uart6.p_cfg);
    assert(FSP_SUCCESS == err);
}
