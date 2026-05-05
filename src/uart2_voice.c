/**
 * @file uart2_voice.c
 * @brief SU-03T/SU-03T1 离线语音模块驱动
 *
 * @description
 * 原 SYN6288 语音合成模块已替换为 SU-03T 离线语音识别模块
 *
 * ┌─────────────────────────────────────────────────────────────────┐
 * │  协议1：MCU ← SU-03T（单字节指令，语音识别触发）                   │
 * │  0x01 → "救命"       ：sos=1，触发 s_sos_event_sem               │
 * │  0x02 → "帮我测量心率"：开启30秒非阻塞倒计时，到时发送心率帧       │
 * │  0x03 → "帮我查看环境气体"：立即发送气体数据帧                    │
 * │                                                                 │
 * │  协议2：MCU → SU-03T（串口输入，MCU 推送数据给模块 TTS 播报）    │
 * │  心率帧 Message ID 0x01: AA 55 01 [heart_rate:int32 LE] 55 AA  │
 * │  气体帧 Message ID 0x02: AA 55 02 [co2][tvoc][hcho] 55 AA       │
 * │                                                                 │
 * │  协议3：MCU ← SU-03T（全帧格式，通用识别结果/状态通知）            │
 * │  帧格式: AA 55 [类型] [长度] [数据...] [校验] AA                  │
 * └─────────────────────────────────────────────────────────────────┘
 */

#include "uart2_voice.h"
#include "hal_data.h"
#include "shared_data.h"
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/* ------------------------------------------------------------------ */
/*  环形缓冲区（UART2 RX）                                              */
/* ------------------------------------------------------------------ */
#define UART2_RX_BUF_SIZE  64

static uint8_t  s_uart2_rx_buf[UART2_RX_BUF_SIZE];
static uint16_t s_uart2_rx_head = 0;   /* 写指针（中断写） */
static uint16_t s_uart2_rx_tail = 0;   /* 读指针（任务读） */

volatile int g_uart2_tx_complete = 0;
volatile uint8_t s_uart2_ready = 0;

/* ------------------------------------------------------------------ */
/*  环形缓冲区操作                                                      */
/* ------------------------------------------------------------------ */
static inline uint16_t uart2_rx_next(uint16_t idx)
{
    return (uint16_t)((idx + 1U) % UART2_RX_BUF_SIZE);
}

/* 可读字节数 */
uint16_t uart2_rx_available(void)
{
    return (uint16_t)((s_uart2_rx_head - s_uart2_rx_tail + UART2_RX_BUF_SIZE) % UART2_RX_BUF_SIZE);
}

/* 读取 1 字节，无数据返回 -1 */
int uart2_rx_read(void)
{
    if (s_uart2_rx_head == s_uart2_rx_tail)
        return -1;
    uint8_t ch = s_uart2_rx_buf[s_uart2_rx_tail];
    s_uart2_rx_tail = uart2_rx_next(s_uart2_rx_tail);
    return (int)ch;
}

/* 清空接收缓冲区 */
void uart2_rx_flush(void)
{
    s_uart2_rx_tail = s_uart2_rx_head;
}

/* ------------------------------------------------------------------ */
/*  协议1常量（MCU ← SU-03T：单字节指令）                              */
/* ------------------------------------------------------------------ */
#define SU03T_CMD_SOS           0x01   /* "救命" */
#define SU03T_CMD_MEASURE_HR    0x02   /* "帮我测量心率" */
#define SU03T_CMD_CHECK_GAS     0x03   /* "帮我查看环境气体" */

/* ------------------------------------------------------------------ */
/*  协议2常量（MCU → SU-03T：串口输入帧）                              */
/* ------------------------------------------------------------------ */
#define SU03T_RX_FRAME_HEAD   0xAA
#define SU03T_RX_FRAME_HEAD2  0x55
#define SU03T_RX_FRAME_TAIL   0x55
#define SU03T_RX_FRAME_TAIL2  0xAA
#define SU03T_MSG_ID_HEART_RATE  0x01   /* 心率播报帧 */
#define SU03T_MSG_ID_GAS         0x02   /* 气体数据播报帧 */

/* ------------------------------------------------------------------ */
/*  协议3常量（MCU ← SU-03T：全帧格式）                                */
/* ------------------------------------------------------------------ */
#define SU03T_FRAME_HEAD     0xAA
#define SU03T_FRAME_HEAD2    0x55
#define SU03T_FRAME_TAIL    0xAA

/* SU-03T 发送命令类型（协议3：MCU → 模块） */
#define SU03T_CMD_START_RECOG   0x10    /* 开始识别 */
#define SU03T_CMD_STOP_RECOG    0x11    /* 停止识别 */
#define SU03T_CMD_PLAY_AUDIO    0x12    /* 播放音频 */
#define SU03T_CMD_SET_VOLUME    0x13    /* 设置音量 */
#define SU03T_CMD_QUERY_STATUS  0x14    /* 查询状态 */

/* SU-03T 接收数据类型（协议3：MCU ← 模块） */
#define SU03T_DATA_RECOG_RESULT 0x01    /* 识别结果 */
#define SU03T_DATA_STATUS       0x02    /* 状态通知 */
#define SU03T_DATA_GPIO         0x03    /* GPIO事件 */

/* ------------------------------------------------------------------ */
/*  协议3解析状态机                                                     */
/* ------------------------------------------------------------------ */
typedef enum {
    SU03T_STATE_IDLE,
    SU03T_STATE_HEAD,
    SU03T_STATE_TYPE,
    SU03T_STATE_LENGTH,
    SU03T_STATE_DATA,
    SU03T_STATE_CHECKSUM,
    SU03T_STATE_TAIL
} su03t_parse_state_t;

static su03t_parse_state_t s_su03t_state = SU03T_STATE_IDLE;
static uint8_t s_su03t_rx_buf[64];
static uint8_t s_su03t_rx_idx = 0;
static uint8_t s_su03t_rx_len = 0;
static uint8_t s_su03t_calc_xor = 0;

/* 识别结果缓存（协议3） */
static uint8_t s_su03t_result[32];
static uint8_t s_su03t_result_len = 0;
static uint8_t s_su03t_result_ready = 0;

/* SOS 救命检测标志 */
static uint8_t s_su03t_sos_detected = 0;

/* ------------------------------------------------------------------ */
/*  心率测量非阻塞定时状态（协议1：0x02 命令）                          */
/* ------------------------------------------------------------------ */
typedef enum {
    HR_STATE_IDLE,
    HR_STATE_WAITING
} hr_measure_state_t;

#define HR_MEASURE_TIMEOUT_MS   30000U   /* 30秒测量倒计时 */

static hr_measure_state_t s_hr_state = HR_STATE_IDLE;
static TickType_t         s_hr_start_tick = 0;

/* 前向声明（voice_task 供 xTaskCreateStatic 调用，必须声明） */
static void voice_task(void *pvParameters);
static void su03t_process_frame(const uint8_t *frame, uint8_t len);
static void su03t_send_heart_rate_frame(void);

/* ------------------------------------------------------------------ */
/*  语音处理任务栈和 TCB（静态分配）                                    */
/* ------------------------------------------------------------------ */
#define VOICE_TASK_STACK_WORDS  512U
static StackType_t  s_voice_task_stack[VOICE_TASK_STACK_WORDS];
static StaticTask_t s_voice_task_tcb;

/* ------------------------------------------------------------------ */
/*  串口发送（逐字节，等待 TX 完成）                                    */
/* ------------------------------------------------------------------ */
void uart2_send(const uint8_t *buf, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++)
    {
        g_uart2_tx_complete = 0;
        R_SCI_UART_Write(g_uart2.p_ctrl, &buf[i], 1);
        while (!g_uart2_tx_complete) {}
    }
}

/* ------------------------------------------------------------------ */
/*  初始化                                                              */
/* ------------------------------------------------------------------ */
void uart2_voice_init(void)
{
    fsp_err_t err = R_SCI_UART_Open(g_uart2.p_ctrl, g_uart2.p_cfg);
    assert(FSP_SUCCESS == err);
    s_uart2_ready = 1;

    xTaskCreateStatic(
        voice_task,
        "VoiceTask",
        VOICE_TASK_STACK_WORDS,
        NULL,
        2,
        s_voice_task_stack,
        &s_voice_task_tcb
    );
}

/* ------------------------------------------------------------------ */
/*  UART2 回调（中断上下文）                                            */
/* ------------------------------------------------------------------ */
void uart2_callback(uart_callback_args_t *p_args)
{
    switch (p_args->event)
    {
        case UART_EVENT_TX_COMPLETE:
            g_uart2_tx_complete = 1;
            break;

        case UART_EVENT_RX_CHAR:
        {
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            uint16_t next = uart2_rx_next(s_uart2_rx_head);
            if (next != s_uart2_rx_tail)   /* 缓冲区未满才写入 */
            {
                s_uart2_rx_buf[s_uart2_rx_head] = ch;
                s_uart2_rx_head = next;
            }
            break;
        }

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  协议2发送：心率帧（Message ID 0x01）                               */
/*  帧格式: AA 55 01 [heart_rate:int32 LE] 55 AA                      */
/* ------------------------------------------------------------------ */
static void su03t_send_heart_rate_frame(void)
{
    uint8_t  frame[16];
    uint8_t  idx = 0;
    uint32_t heart_rate_int;
    uint16_t offset;

    frame[idx++] = SU03T_RX_FRAME_HEAD;
    frame[idx++] = SU03T_RX_FRAME_HEAD2;
    frame[idx++] = SU03T_MSG_ID_HEART_RATE;

    /* 从全局数据读取心率值，小端发送 */
    heart_rate_int = (uint32_t)g_vitals_data.heart_rate;
    printf("[Voice] → SU-03T HR frame: HR=%u\r\n", (unsigned)heart_rate_int);
    offset = idx;
    memcpy(frame + offset, &heart_rate_int, sizeof(uint32_t));
    idx += sizeof(uint32_t);

    frame[idx++] = SU03T_RX_FRAME_TAIL;
    frame[idx++] = SU03T_RX_FRAME_TAIL2;

    uart2_send(frame, idx);
}

/* ------------------------------------------------------------------ */
/*  协议2发送：气体数据帧（Message ID 0x02）                           */
/*  帧格式: AA 55 02 [co2:int32 LE][tvoc:double LE][hcho:double LE] 55 AA */
/* ------------------------------------------------------------------ */
void su03t_send_gas_frame(void)
{
    uint8_t   frame[32];
    uint8_t   idx = 0;
    int32_t   co2_val;
    double    tvoc_double;
    double    hcho_double;
    uint16_t  offset;

    frame[idx++] = SU03T_RX_FRAME_HEAD;
    frame[idx++] = SU03T_RX_FRAME_HEAD2;
    frame[idx++] = SU03T_MSG_ID_GAS;

    /* CO2：int32，小端 */
    co2_val = (int32_t)g_vitals_data.co2;
    /* TVOC：double，g_vitals_data.tvoc / 1000.0，小端，8字节 */
    tvoc_double = (double)g_vitals_data.tvoc / 1000.0;
    /* HCHO：double，g_vitals_data.hcho / 1000.0，小端，8字节 */
    hcho_double = (double)g_vitals_data.hcho / 1000.0;
    printf("[Voice] → SU-03T gas frame: CO2=%ld ppm, TVOC=%.3f, HCHO=%.3f mg/m³\r\n",
           (long)co2_val, tvoc_double, hcho_double);

    offset = idx;
    memcpy(frame + offset, &co2_val, sizeof(int32_t));
    idx += sizeof(int32_t);

    /* TVOC：double，g_vitals_data.tvoc / 1000.0，小端，8字节 */
    offset = idx;
    memcpy(frame + offset, &tvoc_double, sizeof(double));
    idx += sizeof(double);

    /* HCHO：double，g_vitals_data.hcho / 1000.0，小端，8字节 */
    offset = idx;
    memcpy(frame + offset, &hcho_double, sizeof(double));
    idx += sizeof(double);

    frame[idx++] = SU03T_RX_FRAME_TAIL;
    frame[idx++] = SU03T_RX_FRAME_TAIL2;

    uart2_send(frame, idx);
}

/* ------------------------------------------------------------------ */
/*  语音处理任务（协议1：单字节指令）                                   */
/* ------------------------------------------------------------------ */
static void voice_task(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    while (1)
    {
        /* 轮询环形缓冲区，处理所有可用的单字节指令 */
        while (uart2_rx_available() > 0)
        {
            int byte = uart2_rx_read();
            if (byte < 0)
                break;

            uint8_t cmd = (uint8_t)byte;

            switch (cmd)
            {
                /* 0x01 → "救命" */
                case SU03T_CMD_SOS:
                {
                    /* 设置 SOS 标志 + 触发串口屏紧急页面（纯异步，不打扰语音模块） */
                    g_vitals_data.sos = 1;
                    s_su03t_sos_detected = 1;
                    if (s_sos_event_sem != NULL)
                    {
                        xSemaphoreGive(s_sos_event_sem);
                    }
                    printf("[VoiceTask] SOS detected — sos=1, screen page 29\r\n");
                    break;
                }

                /* 0x02 → "帮我测量心率" */
                case SU03T_CMD_MEASURE_HR:
                {
                    /* 开启30秒非阻塞倒计时 */
                    if (s_hr_state == HR_STATE_IDLE)
                    {
                        s_hr_state = HR_STATE_WAITING;
                        s_hr_start_tick = xTaskGetTickCount();
                        printf("[VoiceTask] 'Measure HR' — starting 30s countdown\r\n");
                    }
                    break;
                }

                /* 0x03 → "帮我查看环境气体" */
                case SU03T_CMD_CHECK_GAS:
                {
                    /* 立即发送气体数据帧 */
                    printf("[VoiceTask] 'Check gas' — sending gas frame\r\n");
                    su03t_send_gas_frame();
                    break;
                }

                default:
                    break;
            }
        }

        /* 非阻塞心率倒计时检测（不使用 vTaskDelay 阻塞任务） */
        if (s_hr_state == HR_STATE_WAITING)
        {
            uint32_t elapsed = (uint32_t)((xTaskGetTickCount() - s_hr_start_tick) * 1000U / configTICK_RATE_HZ);

            if (elapsed >= HR_MEASURE_TIMEOUT_MS)
            {
                /* 30秒计时结束，从全局数据读取最新心率并发送播报帧 */
                printf("[VoiceTask] HR 30s timeout — sending HR frame (HR=%u)\r\n",
                       (unsigned)g_vitals_data.heart_rate);
                su03t_send_heart_rate_frame();
                s_hr_state = HR_STATE_IDLE;
            }
        }

        /* 让出 CPU，避免空转 */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ------------------------------------------------------------------ */
/*  协议3：发送命令帧（全帧格式，带 XOR 校验）                          */
/* ------------------------------------------------------------------ */
void su03t_send_cmd(uint8_t type, const uint8_t *data, uint8_t len)
{
    uint8_t frame[64];
    uint8_t idx = 0;
    uint8_t xor_val = 0;

    frame[idx++] = SU03T_FRAME_HEAD;
    frame[idx++] = SU03T_FRAME_HEAD2;

    frame[idx++] = type;
    xor_val ^= type;

    frame[idx++] = len;
    xor_val ^= len;

    for (uint8_t i = 0; i < len; i++)
    {
        frame[idx++] = data[i];
        xor_val ^= data[i];
    }

    frame[idx++] = xor_val;
    frame[idx++] = SU03T_FRAME_TAIL;

    uart2_send(frame, idx);
}

/* ------------------------------------------------------------------ */
/*  协议2发送：心率值（兼容接口）                                       */
/* ------------------------------------------------------------------ */
void su03t_send_heart_rate(uint16_t bpm)
{
    g_vitals_data.heart_rate = bpm;
    su03t_send_heart_rate_frame();
}

/* ------------------------------------------------------------------ */
/*  协议3：开始语音识别                                                 */
/* ------------------------------------------------------------------ */
void su03t_start_listen(void)
{
    uint8_t data[1] = {0x01};
    su03t_send_cmd(SU03T_CMD_START_RECOG, data, 1);
}

/* ------------------------------------------------------------------ */
/*  协议3：停止语音识别                                                 */
/* ------------------------------------------------------------------ */
void su03t_stop_listen(void)
{
    uint8_t data[1] = {0x00};
    su03t_send_cmd(SU03T_CMD_STOP_RECOG, data, 1);
}

/* ------------------------------------------------------------------ */
/*  播放指定音频索引（桩实现：SU-03T 固件通过串口输入协议自动处理 TTS）   */
/* ------------------------------------------------------------------ */
void su03t_play_audio(uint8_t index)
{
    (void)index;
}

/* ------------------------------------------------------------------ */
/*  协议3：设置音量                                                     */
/* ------------------------------------------------------------------ */
void su03t_set_volume(uint8_t volume)
{
    if (volume > 100) volume = 100;
    su03t_send_cmd(SU03T_CMD_SET_VOLUME, &volume, 1);
}

/* ------------------------------------------------------------------ */
/*  协议3：查询模块状态                                                 */
/* ------------------------------------------------------------------ */
void su03t_query_status(void)
{
    su03t_send_cmd(SU03T_CMD_QUERY_STATUS, NULL, 0);
}

/* ------------------------------------------------------------------ */
/*  协议3：解析字节（状态机，可在中断中调用）                           */
/* ------------------------------------------------------------------ */
void su03t_parse_byte(uint8_t byte)
{
    switch (s_su03t_state)
    {
        case SU03T_STATE_IDLE:
            if (byte == SU03T_FRAME_HEAD)
            {
                s_su03t_state = SU03T_STATE_HEAD;
                s_su03t_rx_idx = 0;
                s_su03t_calc_xor = 0;
            }
            break;

        case SU03T_STATE_HEAD:
            if (byte == SU03T_FRAME_HEAD2)
            {
                s_su03t_state = SU03T_STATE_TYPE;
            }
            else
            {
                s_su03t_state = SU03T_STATE_IDLE;
            }
            break;

        case SU03T_STATE_TYPE:
            s_su03t_rx_buf[s_su03t_rx_idx++] = byte;
            s_su03t_calc_xor ^= byte;
            s_su03t_state = SU03T_STATE_LENGTH;
            break;

        case SU03T_STATE_LENGTH:
            s_su03t_rx_len = byte;
            s_su03t_rx_buf[s_su03t_rx_idx++] = byte;
            s_su03t_calc_xor ^= byte;

            if (s_su03t_rx_len > 0)
                s_su03t_state = SU03T_STATE_DATA;
            else
                s_su03t_state = SU03T_STATE_CHECKSUM;
            break;

        case SU03T_STATE_DATA:
            s_su03t_rx_buf[s_su03t_rx_idx++] = byte;
            s_su03t_calc_xor ^= byte;
            if (--s_su03t_rx_len == 0)
                s_su03t_state = SU03T_STATE_CHECKSUM;
            break;

        case SU03T_STATE_CHECKSUM:
            if (byte == s_su03t_calc_xor)
            {
                s_su03t_state = SU03T_STATE_TAIL;
            }
            else
            {
                s_su03t_state = SU03T_STATE_IDLE;
            }
            break;

        case SU03T_STATE_TAIL:
            if (byte == SU03T_FRAME_TAIL)
            {
                su03t_process_frame(s_su03t_rx_buf, s_su03t_rx_idx);
            }
            s_su03t_state = SU03T_STATE_IDLE;
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  协议3：处理完整帧                                                   */
/* ------------------------------------------------------------------ */
static void su03t_process_frame(const uint8_t *frame, uint8_t len)
{
    if (len < 2) return;

    uint8_t type = frame[0];
    uint8_t data_len = frame[1];

    if (data_len > sizeof(s_su03t_result)) return;

    switch (type)
    {
        case SU03T_DATA_RECOG_RESULT:
            memcpy(s_su03t_result, &frame[2], data_len);
            s_su03t_result_len = data_len;
            s_su03t_result_ready = 1;
            break;

        case SU03T_DATA_STATUS:
            /* 状态通知，暂不处理 */
            break;

        case SU03T_DATA_GPIO:
            /* GPIO 事件，暂不处理 */
            break;

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  协议3：识别结果查询接口                                             */
/* ------------------------------------------------------------------ */
uint8_t su03t_has_result(void)
{
    return s_su03t_result_ready;
}

uint8_t* su03t_get_result(void)
{
    s_su03t_result_ready = 0;
    return s_su03t_result;
}

uint8_t su03t_get_result_len(void)
{
    return s_su03t_result_len;
}

/* ------------------------------------------------------------------ */
/*  SOS 检测接口                                                        */
/* ------------------------------------------------------------------ */
uint8_t su03t_is_sos_detected(void)
{
    return s_su03t_sos_detected;
}

void su03t_clear_sos_detected(void)
{
    s_su03t_sos_detected = 0;
}

/* ------------------------------------------------------------------ */
/*  兼容层：SYN6288 API（供 ppg_task 等其他模块调用）                   */
/* ------------------------------------------------------------------ */

/**
 * @brief 播放语音消息（兼容旧 API，桩实现）
 * @note 当前 SU-03T 固件配置为 MCU 推送数据（TTS 自动播报），
 *       报警类消息由 ppg_task 检测阈值后触发，voice_task 不单独处理
 */
void syn6288_play(syn6288_msg_t msg)
{
    (void)msg;
}

/**
 * @brief 停止播放（兼容旧 API）
 */
void syn6288_stop(void)
{
    uint8_t cmd[] = {0x00};
    su03t_send_cmd(SU03T_CMD_STOP_RECOG, cmd, 1);
}

/**
 * @brief 等待播放完成（兼容旧 API）
 *
 * @note SU-03T 没有 BUSY 引脚，通过延时估算
 */
void syn6288_wait_done(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
}

/**
 * @brief 直接发送文本合成（保留接口）
 * @note SU-03T 不支持文本合成，忽略
 */
void syn6288_speak(const char *text, uint8_t text_len)
{
    (void)text;
    (void)text_len;
}
