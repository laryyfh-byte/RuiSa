# -*- coding: utf-8 -*-
# 将 uart_voice.c 的内容重写为正确的 UTF-8 编码

content = r'''#include "uart_voice.h"
#include "hal_data.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/*  UART9 RX环形缓冲区                                                  */
/* ------------------------------------------------------------------ */
#define UART9_RX_BUF_SIZE  64

static uint8_t  s_uart9_rx_buf[UART9_RX_BUF_SIZE];
static uint16_t s_uart9_rx_head = 0;
static uint16_t s_uart9_rx_tail = 0;

static volatile int g_uart9_tx_complete = 0;

static inline uint16_t uart9_rx_next(uint16_t idx)
{
    return (uint16_t)((idx + 1U) % UART9_RX_BUF_SIZE);
}

uint16_t uart9_rx_available(void)
{
    return (uint16_t)((s_uart9_rx_head - s_uart9_rx_tail + UART9_RX_BUF_SIZE) % UART9_RX_BUF_SIZE);
}

int uart9_rx_read(void)
{
    if (s_uart9_rx_head == s_uart9_rx_tail)
        return -1;
    uint8_t ch = s_uart9_rx_buf[s_uart9_rx_tail];
    s_uart9_rx_tail = uart9_rx_next(s_uart9_rx_tail);
    return (int)ch;
}

void uart9_rx_flush(void)
{
    s_uart9_rx_tail = s_uart9_rx_head;
}

/* ------------------------------------------------------------------ */
/*  回调函数                                                            */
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
            uint16_t next = uart9_rx_next(s_uart9_rx_head);
            if (next != s_uart9_rx_tail)
            {
                s_uart9_rx_buf[s_uart9_rx_head] = ch;
                s_uart9_rx_head = next;
            }
            break;
        }

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  发送函数                                                            */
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
/*  FS00602 TVOC 传感器串口驱动                                         */
/* ------------------------------------------------------------------ */

/* FS00602 数据帧 (9 字节):
 * [0] 0xFF        起始
 * [1] 数据类型    0x18/0x17 (主动上报)
 * [2] CO2 高字节
 * [3] CO2 低字节
 * [4] TVOC 高字节
 * [5] TVOC 低字节
 * [6] 甲醛 高字节
 * [7] 甲醛 低字节
 * [8] 校验和
 */

/* 校验: 对字节 1~7 求和后取反+1 */
static uint8_t fs00602_checksum(const uint8_t *buf)
{
    uint8_t sum = 0;
    for (uint8_t i = 1; i < 8; i++)
    {
        sum += buf[i];
    }
    return (uint8_t)(~sum + 1);
}

/* 解析状态机 */
typedef enum {
    FS00602_WAIT_START,   /* 等待 0xFF */
    FS00602_WAIT_TYPE,    /* 等待数据类型 */
    FS00602_WAIT_DATA,    /* 等待数据字节 2~8 */
    FS00602_FRAME_READY   /* 帧接收完成 */
} fs00602_state_t;

/* 最新数据存储 */
static uint16_t s_fs00602_tvoc_ug_m3 = 0;   /* TVOC, ug/m3 */
static int32_t  s_fs00602_co2_ppm = 0;      /* CO2, ppm */
static uint16_t s_fs00602_hcho_ug_m3 = 0;   /* 甲醛, ug/m3 */
static uint8_t  s_fs00602_valid = 0;         /* 数据有效标志 */

/* 帧缓冲区 */
static uint8_t  s_fs00602_frame[9];
static uint8_t  s_fs00602_frame_idx = 0;
static fs00602_state_t s_fs00602_state = FS00602_WAIT_START;

/* 任务栈和 TCB */
#define FS00602_TASK_STACK_WORDS  256U
static StackType_t  s_fs00602_task_stack[FS00602_TASK_STACK_WORDS];
static StaticTask_t s_fs00602_task_tcb;

/**
 * @brief 解析单个字节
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
 * @brief 处理完整帧
 */
static void fs00602_process_frame(void)
{
    if (s_fs00602_frame_idx != 9)
        goto reset;

    /* 校验 */
    if (s_fs00602_frame[8] != fs00602_checksum(s_fs00602_frame))
    {
        printf("[FS00602] Checksum error\r\n");
        goto reset;
    }

    /* 解析数据 (原始) */
    uint16_t tvoc_raw = (uint16_t)(s_fs00602_frame[4] << 8) | s_fs00602_frame[5];
    uint16_t co2_raw  = (uint16_t)(s_fs00602_frame[2] << 8) | s_fs00602_frame[3];
    uint16_t hcho_raw = (uint16_t)(s_fs00602_frame[6] << 8) | s_fs00602_frame[7];

    /* 单位转换: 原始 mg/m3, ×1000 转为 ug/m3 */
    s_fs00602_tvoc_ug_m3 = tvoc_raw * 1000;
    s_fs00602_co2_ppm = (int32_t)co2_raw;
    s_fs00602_hcho_ug_m3 = hcho_raw * 1000;
    s_fs00602_valid = 1;

    printf("[FS00602] TVOC=%u ug/m3, CO2=%ld ppm, HCHO=%u ug/m3\r\n",
           (unsigned)s_fs00602_tvoc_ug_m3,
           (long)s_fs00602_co2_ppm,
           (unsigned)s_fs00602_hcho_ug_m3);

reset:
    s_fs00602_state = FS00602_WAIT_START;
    s_fs00602_frame_idx = 0;
}

/**
 * @brief FS00602 任务: 从串口接收并解析数据
 */
static void fs00602_task(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    while (1)
    {
        /* 从缓冲区读取数据 */
        while (uart9_rx_available() > 0)
        {
            int ch = uart9_rx_read();
            if (ch < 0)
                break;

            fs00602_parse_byte((uint8_t)ch);

            /* 帧接收完成则处理 */
            if (s_fs00602_state == FS00602_FRAME_READY)
            {
                fs00602_process_frame();
            }
        }

        /* 任务延时 */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/**
 * @brief 获取最新 TVOC 传感器数据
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
/*  初始化函数                                                          */
/* ------------------------------------------------------------------ */
void uart9_voice_init(void)
{
    fsp_err_t err = FSP_SUCCESS;
    err = R_SCI_UART_Open(g_uart9.p_ctrl, g_uart9.p_cfg);
    assert(FSP_SUCCESS == err);

    /* 创建 FS00602 任务 */
    xTaskCreateStatic(
        fs00602_task,
        "FS00602Task",
        FS00602_TASK_STACK_WORDS,
        NULL,
        2,  /* 优先级 */
        s_fs00602_task_stack,
        &s_fs00602_task_tcb
    );
}
'''

# 写入文件为UTF-8编码
output_path = r'D:\RA_project\RA_Health_System_RTOS 1.8+qiti\src\uart_voice.c'
with open(output_path, 'w', encoding='utf-8') as f:
    f.write(content)

print('Done! File written successfully.')
