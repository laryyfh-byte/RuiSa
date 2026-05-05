#include "uart_display.h"
#include "hal_data.h"
#include "shared_data.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>

/*RX502   TX501*/
/* ------------------------------------------------------------------ */
/*  环形缓冲区（UART5 RX）                                              */
/* ------------------------------------------------------------------ */
#define UART5_RX_BUF_SIZE  64

static uint8_t  s_uart5_rx_buf[UART5_RX_BUF_SIZE];
static uint16_t s_uart5_rx_head = 0;
static uint16_t s_uart5_rx_tail = 0;

/* UART5 互斥锁和 TX 完成信号量 */
static StaticSemaphore_t s_uart5_mutex_buf;
static SemaphoreHandle_t  s_uart5_mutex;
static StaticSemaphore_t s_uart5_tx_sem_buf;
static SemaphoreHandle_t  s_uart5_tx_sem;

/* UART4 互斥锁和 TX 完成信号量（供 uart4.c 使用，非 static） */
StaticSemaphore_t s_uart4_mutex_buf;
StaticSemaphore_t s_uart4_tx_sem_buf;
SemaphoreHandle_t s_uart4_mutex;
SemaphoreHandle_t s_uart4_tx_sem;

static inline uint16_t uart5_rx_next(uint16_t idx)
{
    return (uint16_t)((idx + 1U) % UART5_RX_BUF_SIZE);
}

uint16_t uart5_rx_available(void)
{
    return (uint16_t)((s_uart5_rx_head - s_uart5_rx_tail + UART5_RX_BUF_SIZE) % UART5_RX_BUF_SIZE);
}

int uart5_rx_read(void)
{
    if (s_uart5_rx_head == s_uart5_rx_tail)
        return -1;
    uint8_t ch = s_uart5_rx_buf[s_uart5_rx_tail];
    s_uart5_rx_tail = uart5_rx_next(s_uart5_rx_tail);
    return (int)ch;
}

void uart5_rx_flush(void)
{
    s_uart5_rx_tail = s_uart5_rx_head;
}

/* ------------------------------------------------------------------ */
/*  初始化                                                              */
/* ------------------------------------------------------------------ */
void uart5_voice_init(void)
{
    fsp_err_t err = FSP_SUCCESS;
    err = R_SCI_UART_Open(g_uart5.p_ctrl, g_uart5.p_cfg);
    assert(FSP_SUCCESS == err);

    /* 初始化 UART5 互斥锁 */
    s_uart5_mutex = xSemaphoreCreateMutexStatic(&s_uart5_mutex_buf);
    /* 初始化 UART5 TX 完成信号量（Binary Semaphore，初始为空） */
    s_uart5_tx_sem = xSemaphoreCreateBinaryStatic(&s_uart5_tx_sem_buf);

    /* 初始化 UART4 互斥锁（供 uart4.c 使用） */
    s_uart4_mutex = xSemaphoreCreateMutexStatic(&s_uart4_mutex_buf);
    /* 初始化 UART4 TX 完成信号量（供 uart4.c 使用） */
    s_uart4_tx_sem = xSemaphoreCreateBinaryStatic(&s_uart4_tx_sem_buf);

    /* 初始化 SOS 事件信号量（Binary Semaphore，初始为空） */
    s_sos_event_sem = xSemaphoreCreateBinaryStatic(&s_sos_event_sem_buf);
}

/* ------------------------------------------------------------------ */
/*  回调（中断上下文）                                                  */
/* ------------------------------------------------------------------ */
void uart5_callback(uart_callback_args_t *p_args)
{
    switch (p_args->event)
    {
        case UART_EVENT_TX_COMPLETE:
        {
            BaseType_t higherPrioTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(s_uart5_tx_sem, &higherPrioTaskWoken);
            portYIELD_FROM_ISR(higherPrioTaskWoken);
            break;
        }

        case UART_EVENT_RX_CHAR:
        {
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            uint16_t next = uart5_rx_next(s_uart5_rx_head);
            if (next != s_uart5_rx_tail)
            {
                s_uart5_rx_buf[s_uart5_rx_head] = ch;
                s_uart5_rx_head = next;
            }
            break;
        }

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  安全发送（持锁 + SemaphoreTake + 超时）                              */
/* ------------------------------------------------------------------ */
#define UART_TX_TIMEOUT_MS  100   // 每字节超时上限

void uart5_safe_send(const uint8_t *buf, uint8_t len)
{
    if (pdTRUE != xSemaphoreTake(s_uart5_mutex, portMAX_DELAY))
        return;

    for (uint8_t i = 0; i < len; i++)
    {
        if (FSP_SUCCESS != R_SCI_UART_Write(g_uart5.p_ctrl, &buf[i], 1))
        {
            xSemaphoreGive(s_uart5_mutex);
            return;
        }

        if (pdTRUE != xSemaphoreTake(s_uart5_tx_sem, pdMS_TO_TICKS(UART_TX_TIMEOUT_MS)))
        {
            /* 超时：记录错误、释放互斥、退出 */
            printf("[UART5] TX timeout at byte %u\r\n", (unsigned)i);
            xSemaphoreGive(s_uart5_mutex);
            return;
        }
    }

    xSemaphoreGive(s_uart5_mutex);
}

void uart5_send(const uint8_t *buf, uint8_t len)
{
    uart5_safe_send(buf, len);
}

/* ------------------------------------------------------------------ */
/*  HRV 缩放到屏幕坐标范围 0~255（典型 HRV 范围 0~300ms → 0~255）       */
/* ------------------------------------------------------------------ */
static uint8_t map_hrv_to_screen(uint16_t raw_hrv)
{
    if (raw_hrv >= 300U)
        return 255;
    return (uint8_t)((raw_hrv * 255U) / 300U);
}

/* ------------------------------------------------------------------ */
/*  发送单条屏幕指令（统一封装的辅助函数）                                 */
/* ------------------------------------------------------------------ */
static void screen_send(const char *cmd)
{
    size_t len = strlen(cmd);
    /* 截断超过 64 字节的指令，避免缓冲区溢出 */
    if (len > 64U)
        len = 64U;
    uart5_safe_send((const uint8_t *)cmd, (uint8_t)len);
}

/* ------------------------------------------------------------------ */
/*  发送心率值到主屏 A 系列（无心率时发占位符）                           */
/* ------------------------------------------------------------------ */
static void send_heart_to_screen(void)
{
    char cmd[32];
    if (!g_vitals_data.valid || g_vitals_data.heart_rate == 0)
    {
        snprintf(cmd, sizeof(cmd), "A.g_heart.txt=\"--\"\xff\xff\xff");
    }
    else
    {
        snprintf(cmd, sizeof(cmd), "A.g_heart.txt=\"%u\"\xff\xff\xff",
                 (unsigned)g_vitals_data.heart_rate);
    }
    screen_send(cmd);
}

/* ------------------------------------------------------------------ */
/*  发送跌倒状态到主屏 EN 系列（UTF-8：是 / 否）                         */
/* ------------------------------------------------------------------ */
static void send_fall_to_screen(void)
{
    char cmd[24];
	const char *fall_str = g_vitals_data.fall ? "是" : "否";
    snprintf(cmd, sizeof(cmd), "A.g_play.txt=\"%s\"\xff\xff\xff", fall_str);
    screen_send(cmd);
}

/* ------------------------------------------------------------------ */
/*  发送 CO2 到主屏 EN 系列                                             */
/* ------------------------------------------------------------------ */
static void send_co2_to_screen(void)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "EN.g_CO.txt=\"%uppm\"\xff\xff\xff",
             (unsigned)g_vitals_data.co2);
    screen_send(cmd);
}

/* ------------------------------------------------------------------ */
/*  发送 TVOC 到主屏 EN 系列                                             */
/* ------------------------------------------------------------------ */
static void send_tvoc_to_screen(void)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "EN.g_TVOC.txt=\"%.2f\"\xff\xff\xff",
             g_vitals_data.tvoc / 1000.0f);
    screen_send(cmd);
}

/* ------------------------------------------------------------------ */
/*  发送甲醛到主屏 EN 系列                                               */
/* ------------------------------------------------------------------ */
static void send_hcho_to_screen(void)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "EN.g_HCHO.txt=\"%.2f\"\xff\xff\xff",
             g_vitals_data.hcho / 1000.0f);
    screen_send(cmd);
}

/* ------------------------------------------------------------------ */
/*  检测 HRV 波形请求（0x70 0x01）并发送 HRV 数据                         */
/* ------------------------------------------------------------------ */
static void check_hrv_request(void)
{
    uint16_t avail = uart5_rx_available();
    if (avail < 2)
        return;

    int ch1 = uart5_rx_read();
    if (ch1 < 0)
        return;
    int ch2 = uart5_rx_read();
    if (ch2 < 0)
    {
        /* 只有 1 字节，将 ch1 放回 */
        s_uart5_rx_head = (uint16_t)((s_uart5_rx_head + UART5_RX_BUF_SIZE - 1U) % UART5_RX_BUF_SIZE);
        return;
    }

    /* 匹配 0x70 0x01 序列 */
    if ((uint8_t)ch1 == 0x70 && (uint8_t)ch2 == 0x01)
    {
        uint8_t scaled = map_hrv_to_screen(g_vitals_data.hrv);
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "add s0.id,0,%u\xff\xff\xff", scaled);
        screen_send(cmd);
        printf("[UART5 Display] HRV request: raw=%u scaled=%u\r\n",
               (unsigned)g_vitals_data.hrv, (unsigned)scaled);
    }
    else
    {
        /* 未匹配，将两个字节放回环形缓冲区 */
        s_uart5_rx_head = (uint16_t)((s_uart5_rx_head + UART5_RX_BUF_SIZE - 2U) % UART5_RX_BUF_SIZE);
    }
}

/* ------------------------------------------------------------------ */
/*  UART5 串口屏主机任务 — SOS 联动 + 每 50ms 发送生命体征 + HRV 波形请求  */
/* ------------------------------------------------------------------ */
#define UART5_DISPLAY_STACK_WORDS  512U

static StackType_t  s_uart5_display_stack[UART5_DISPLAY_STACK_WORDS];
static StaticTask_t s_uart5_display_tcb;

static void uart5_display_task(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    printf("[UART5 Display] Task started\r\n");

    while (1)
    {
        /* 等待 SOS 信号量（跨设备联动） */
        if (xSemaphoreTake(s_sos_event_sem, pdMS_TO_TICKS(50)) == pdTRUE)
        {
            /* 收到 SOS，跳转到紧急页面 */
            screen_send("page 29\xff\xff\xff");
            printf("[UART5 Display] SOS received — switching to page 29\r\n");
            g_vitals_data.sos = 0;
        }

        /* 检测 HRV 波形请求 */
        check_hrv_request();

        /* 发送生命体征到主屏（A/EN 系列）— 屏幕指令格式 */
        send_heart_to_screen();
        send_fall_to_screen();
        send_co2_to_screen();
        send_tvoc_to_screen();
        send_hcho_to_screen();
    }
}

/* ------------------------------------------------------------------ */
/*  UART5 display task creation                                         */
/* ------------------------------------------------------------------ */
void uart5_display_task_start(void)
{
    xTaskCreateStatic(
        uart5_display_task,
        "UART5Display",
        UART5_DISPLAY_STACK_WORDS,
        NULL,
        3,  /* 优先级3，高于PPGTask */
        s_uart5_display_stack,
        &s_uart5_display_tcb
    );
}
