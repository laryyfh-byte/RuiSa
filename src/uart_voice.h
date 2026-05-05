#ifndef UART_VOICE_H_
#define UART_VOICE_H_

#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  UART9 接口 (原 BY8301, 现 FS00602 TVOC 传感器)                    */
/* ------------------------------------------------------------------ */
void uart9_voice_init(void);
void uart9_send(const uint8_t *buf, uint8_t len);

/* 环形缓冲区接收接口 */
uint16_t uart9_rx_available(void);
int      uart9_rx_read(void);
void     uart9_rx_flush(void);

/* ------------------------------------------------------------------ */
/*  FS00602 TVOC 异味传感器接口                                        */
/* ------------------------------------------------------------------ */

/**
 * @brief 获取最近一次有效的 TVOC 传感器数据
 * @param ptvoc_ug_m3 输出 TVOC 值，单位 µg/m³ (原数据 mg/m³ × 1000)
 * @param pco2_ppm    输出 CO2 值，单位 ppm
 * @param phcho_ug_m3 输出甲醛值，单位 µg/m³ (原数据 mg/m³ × 1000)
 * @note 若返回 false 表示尚未收到有效数据
 */
uint8_t fs00602_get_latest(uint16_t *ptvoc_ug_m3, int32_t *pco2_ppm, uint16_t *phcho_ug_m3);

#endif
