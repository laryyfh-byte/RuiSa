#include "uart_voice.h"
#include "ring_buffer.h"
#include "shared_data.h"
#include "hal_data.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/*  UART9 RX 环形缓冲区 - 使用统一的ring_buffer模块                  */
/* ------------------------------------------------------------------ */
#define UART9_RX_BUF_SIZE  128  /* 增大缓冲区以容纳更多数据 */

static uint8_t  s_uart9_rx_buf[UART9_RX_BUF_SIZE];
static ring_buffer_t s_uart9_rx_ring;

static volatile int g_uart9_tx_complete = 0;

uint16_t uart9_rx_available(void)
{
    return ring_buffer_available(&s_uart9_rx_ring);
}

int uart9_rx_read(void)
{
    uint8_t ch;
    if (ring_buffer_get(&s_uart9_rx_ring, &ch))
        return (int)ch;
    return -1;
}

void uart9_rx_flush(void)
{
    ring_buffer_flush(&s_uart9_rx_ring);
}

/* ------------------------------------------------------------------ */
/*  ????                                                            */
/* ------------------------------------------------------------------ */
void uart9_callback(uart_callback_args_t *p_args)
{
    switch (p_args->event)
    {
        case UART_EVENT_TX_COMPLETE:
            g_uart9_tx_complete = 1;
            break;

        case UART_EVENT_RX_CHAR:
        {
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            /* 使用环形缓冲区存储数据（如果缓冲区满，新数据会覆盖旧数据） */
            ring_buffer_put(&s_uart9_rx_ring, ch);
            break;
        }

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  ????                                                            */
/* ------------------------------------------------------------------ */
void uart9_send(const uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++)
    {
        g_uart9_tx_complete = 0;
        R_SCI_UART_Write(g_uart9.p_ctrl, &buf[i], 1);
        while (!g_uart9_tx_complete) {}
    }
}

/* ------------------------------------------------------------------ */
/*  FS00602 TVOC ???????                                         */
/* ------------------------------------------------------------------ */

/* FS00602 ??? (9 ??):
 * [0] 0xFF        ??
 * [1] ????    0x18/0x17 (????)
 * [2] CO2 ???
 * [3] CO2 ???
 * [4] TVOC ???
 * [5] TVOC ???
 * [6] ?? ???
 * [7] ?? ???
 * [8] ???
 */

/* ??: ??? 1~7 ?????+1 */
static uint8_t fs00602_checksum(const uint8_t *buf)
{
    uint8_t sum = 0;
    for (uint8_t i = 1; i < 8; i++)
    {
        sum += buf[i];
    }
    return (uint8_t)(~sum + 1);
}

/* ????? */
typedef enum {
    FS00602_WAIT_START,   /* ?? 0xFF */
    FS00602_WAIT_TYPE,    /* ?????? */
    FS00602_WAIT_DATA,    /* ?????? 2~8 */
    FS00602_FRAME_READY   /* ????? */
} fs00602_state_t;

/* ?????? */
static uint16_t s_fs00602_tvoc_ug_m3 = 0;   /* TVOC, ug/m3 */
static int32_t  s_fs00602_co2_ppm = 0;      /* CO2, ppm */
static uint16_t s_fs00602_hcho_ug_m3 = 0;   /* ??, ug/m3 */
static uint8_t  s_fs00602_valid = 0;         /* ?????? */

/* ???? */
static uint8_t  s_fs00602_frame[9];
static uint8_t  s_fs00602_frame_idx = 0;
static fs00602_state_t s_fs00602_state = FS00602_WAIT_START;

/* ???? TCB */
#define FS00602_TASK_STACK_WORDS  512U
static StackType_t  s_fs00602_task_stack[FS00602_TASK_STACK_WORDS];
static StaticTask_t s_fs00602_task_tcb;

/**
 * @brief ??????
 */
static void fs00602_parse_byte(uint8_t ch)
{
    switch (s_fs00602_state)
    {
        case FS00602_WAIT_START:
            if (ch == 0xFF)
            {
                s_fs00602_frame[0] = ch;
                s_fs00602_frame_idx = 1;
                s_fs00602_state = FS00602_WAIT_TYPE;
            }
            break;

        case FS00602_WAIT_TYPE:
            s_fs00602_frame[1] = ch;
            s_fs00602_frame_idx = 2;
            s_fs00602_state = FS00602_WAIT_DATA;
            break;

        case FS00602_WAIT_DATA:
            s_fs00602_frame[s_fs00602_frame_idx++] = ch;
            if (s_fs00602_frame_idx >= 9)
            {
                s_fs00602_state = FS00602_FRAME_READY;
            }
            break;

        default:
            s_fs00602_state = FS00602_WAIT_START;
            s_fs00602_frame_idx = 0;
            break;
    }
}

/**
 * @brief ?????
 */
static void fs00602_process_frame(void)
{
    if (s_fs00602_frame_idx != 9)
        goto reset;

    /* ?? */
    if (s_fs00602_frame[8] != fs00602_checksum(s_fs00602_frame))
    {
        printf("[FS00602] Checksum error\r\n");
        goto reset;
    }

    /* ?????? (??) */
    uint16_t tvoc_raw = (uint16_t)(s_fs00602_frame[4] << 8) | s_fs00602_frame[5];
    uint16_t co2_raw  = (uint16_t)(s_fs00602_frame[2] << 8) | s_fs00602_frame[3];
    uint16_t hcho_raw = (uint16_t)(s_fs00602_frame[6] << 8) | s_fs00602_frame[7];

    /* ???????: ???????? ug/m3 */
    s_fs00602_tvoc_ug_m3 = tvoc_raw;
    s_fs00602_co2_ppm = (int32_t)co2_raw;
    s_fs00602_hcho_ug_m3 = hcho_raw;
    s_fs00602_valid = 1;

    /* 更新共享数据 */
    g_vitals_data.tvoc = s_fs00602_tvoc_ug_m3;
    g_vitals_data.co2  = s_fs00602_co2_ppm;
    g_vitals_data.hcho = s_fs00602_hcho_ug_m3;

    printf("[FS00602] TVOC=%u ug/m3, CO2=%ld ppm, HCHO=%u ug/m3\r\n",
           (unsigned)s_fs00602_tvoc_ug_m3,
           (long)s_fs00602_co2_ppm,
           (unsigned)s_fs00602_hcho_ug_m3);

reset:
    s_fs00602_state = FS00602_WAIT_START;
    s_fs00602_frame_idx = 0;
}

/**
 * @brief FS00602 ??: ??????????
 */
static void fs00602_task(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    while (1)
    {
        /* 每次最多处理 64 字节，防止长时间占用 CPU */
        uint8_t max_bytes = 64;
        while (uart9_rx_available() > 0 && max_bytes-- > 0)
        {
            int ch = uart9_rx_read();
            if (ch < 0)
                break;

            fs00602_parse_byte((uint8_t)ch);

            /* ???????? */
            if (s_fs00602_state == FS00602_FRAME_READY)
            {
                fs00602_process_frame();
            }
        }

        /* ???? */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/**
 * @brief ???? TVOC ?????
 */
uint8_t fs00602_get_latest(uint16_t *ptvoc_ug_m3, int32_t *pco2_ppm, uint16_t *phcho_ug_m3)
{
    if (!s_fs00602_valid)
        return 0;

    if (ptvoc_ug_m3 != NULL)
        *ptvoc_ug_m3 = s_fs00602_tvoc_ug_m3;
    if (pco2_ppm != NULL)
        *pco2_ppm = s_fs00602_co2_ppm;
    if (phcho_ug_m3 != NULL)
        *phcho_ug_m3 = s_fs00602_hcho_ug_m3;

    return 1;
}

/* ------------------------------------------------------------------ */
/*  ?????                                                          */
/* ------------------------------------------------------------------ */
void uart9_voice_init(void)
{
    fsp_err_t err = FSP_SUCCESS;
    
    /* 初始化UART9接收环形缓冲区 */
    ring_buffer_init(&s_uart9_rx_ring, s_uart9_rx_buf, UART9_RX_BUF_SIZE);
    
    err = R_SCI_UART_Open(g_uart9.p_ctrl, g_uart9.p_cfg);
    assert(FSP_SUCCESS == err);

    /* 创建 FS00602 解析任务 */
    xTaskCreateStatic(
        fs00602_task,
        "FS00602Task",
        FS00602_TASK_STACK_WORDS,
        NULL,
        4,  /* 优先级4，高于PPG任务，确保UART数据处理及时 */
        s_fs00602_task_stack,
        &s_fs00602_task_tcb
    );
}
