#ifndef SHARED_DATA_H_
#define SHARED_DATA_H_

#include <stdint.h>
#include "FreeRTOS.h"
#include "semphr.h"

/* ------------------------------------------------------------------ */
/*  SOS 事件信号量（跨任务：UART4 检测 → UART5 主屏响应）                 */
/* ------------------------------------------------------------------ */
extern SemaphoreHandle_t  s_sos_event_sem;
extern StaticSemaphore_t  s_sos_event_sem_buf;

/* ------------------------------------------------------------------ */
/*  共享生命体征数据结构                                                 */
/* ------------------------------------------------------------------ */
typedef struct {
    uint16_t tvoc;       // TVOC µg/m³
    int32_t  co2;        // CO₂ ppm
    uint16_t hcho;       // 甲醛 µg/m³
    uint16_t heart_rate; // 心率 BPM
    uint16_t hrv;        // HRV ms
    uint8_t  fall;       // 0=正常, 1=跌倒
    uint8_t  sos;        // 0=正常, 1=SOS求救
    uint8_t  valid;      // 数据有效标志
} vitals_data_t;

/* ------------------------------------------------------------------ */
/*  全局共享变量声明                                                    */
/* ------------------------------------------------------------------ */
extern vitals_data_t g_vitals_data;

#endif
