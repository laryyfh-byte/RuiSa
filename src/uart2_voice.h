/**
 * @file uart2_voice.h
 * @brief 智能公元 SU-03T/SU-03T1 离线语音模块驱动接口
 *
 * @description
 * 原 SYN6288 语音合成模块已替换为 SU-03T 离线语音识别模块
 *
 * ┌─────────────────────────────────────────────────────────────────┐
 * │  协议1：MCU ← SU-03T（单字节指令，语音识别触发）                   │
 * │  0x01 → "救命"     ：sos=1 + 触发 s_sos_event_sem 信号量          │
 * │  0x02 → "帮我测量心率"：开启30秒非阻塞倒计时，到时发送心率帧        │
 * │  0x03 → "帮我查看环境气体"：立即发送气体数据帧                    │
 * │                                                                 │
 * │  协议2：MCU → SU-03T（串口输入，MCU 推送数据给模块 TTS 播报）    │
 * │  心率帧 Message ID 0x01: AA 55 01 [heart_rate:int32 LE] 55 AA   │
 * │  气体帧 Message ID 0x02: AA 55 02 [co2:int32 LE]                │
 * │                           [tvoc:double LE]                      │
 * │                           [hcho:double LE] 55 AA                │
 * │                                                                 │
 * │  协议3：MCU ← SU-03T（全帧格式，通用识别结果/状态通知）            │
 * │  帧格式: AA 55 [类型] [长度] [数据] [校验] AA                    │
 * │  类型: 01=识别结果, 02=状态通知, 03=GPIO事件                      │
 * │       10=开始识别, 11=停止识别, 12=播放音频                       │
 * └─────────────────────────────────────────────────────────────────┘
 */

#ifndef UART2_VOICE_H_
#define UART2_VOICE_H_

#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  供其他模块使用 UART2 TX 完成标志                                    */
/* ------------------------------------------------------------------ */
extern volatile int g_uart2_tx_complete;
/* UART2 已初始化标志（fputc 用于判断是否可以发送） */
extern volatile uint8_t s_uart2_ready;

/* ------------------------------------------------------------------ */
/*  底层收发与环形缓冲区接口                                             */
/* ------------------------------------------------------------------ */
void uart2_voice_init(void);
void uart2_send(const uint8_t *buf, uint8_t len);

/* 环形缓冲区接收接口 */
uint16_t uart2_rx_available(void);
int      uart2_rx_read(void);
void     uart2_rx_flush(void);

/* ------------------------------------------------------------------ */
/*  SU-03T 播放的音频索引 (需要根据固件配置)                            */
/* ------------------------------------------------------------------ */
typedef enum {
    SU03T_AUDIO_WELCOME     = 1,    /* 欢迎词 */
    SU03T_AUDIO_FALL_ALARM  = 2,    /* 跌倒报警 */
    SU03T_AUDIO_BPM_HIGH    = 3,    /* 心率过高 */
    SU03T_AUDIO_BPM_LOW     = 4,    /* 心率过低 */
    SU03T_AUDIO_HELP        = 5,    /* 求救 */
    SU03T_AUDIO_CALL_110    = 6,    /* 是否拨打110 */
    SU03T_AUDIO_COUNT
} su03t_audio_t;

/* ------------------------------------------------------------------ */
/*  SU-03T 驱动函数（协议3：全帧格式）                                  */
/* ------------------------------------------------------------------ */
void su03t_send_cmd(uint8_t type, const uint8_t *data, uint8_t len);
void su03t_start_listen(void);
void su03t_stop_listen(void);
void su03t_play_audio(uint8_t index);
void su03t_set_volume(uint8_t volume);
void su03t_send_heart_rate(uint16_t bpm);
void su03t_query_status(void);
void su03t_parse_byte(uint8_t byte);
uint8_t su03t_has_result(void);
uint8_t* su03t_get_result(void);
uint8_t su03t_get_result_len(void);
uint8_t su03t_is_sos_detected(void);
void su03t_clear_sos_detected(void);

/* ------------------------------------------------------------------ */
/*  SU-03T 驱动函数（协议2：串口输入，MCU 推数据给模块）                 */
/* ------------------------------------------------------------------ */
/**
 * @brief 向 SU-03T 发送气体数据帧（串口输入协议，Message ID 0x02）
 * @note 帧格式: AA 55 02 [co2:int32 LE][tvoc:double LE][hcho:double LE] 55 AA
 *       模块固件需配置：消息号 2，播放「当前环境二氧化碳浓度为xxx ppm，
 *       TVOC浓度为xxx毫克每立方米，甲醛浓度为xxx毫克每立方米」
 */
void su03t_send_gas_frame(void);

/* ------------------------------------------------------------------ */
/*  兼容层: 保留原有 API以便其他模块调用                                */
/* ------------------------------------------------------------------ */

/* SYN6288 语音合成 (兼容旧接口) */
void syn6288_speak(const char *text, uint8_t text_len);

typedef enum {
    SYN_MSG_WELCOME,
    SYN_MSG_FALL_ALARM,
    SYN_MSG_BPM_LOW,     /* 心率过低报警 */
    SYN_MSG_BPM_HIGH,    /* 心率过高报警 */
    SYN_MSG_HELP,        /* 求救 */
    SYN_MSG_COUNT
} syn6288_msg_t;

void syn6288_play(syn6288_msg_t msg);
void syn6288_stop(void);
void syn6288_wait_done(void);

#endif
