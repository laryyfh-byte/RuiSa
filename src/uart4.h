#ifndef UART4_H_
#define UART4_H_

#include <stdint.h>

void uart4_voice_init(void);
void uart4_send(const uint8_t *buf, uint8_t len);
void uart4_slave_task_start(void);

/* 安全发送函数（供其他模块调用） */
void uart4_safe_send(const uint8_t *buf, uint8_t len);

/* ???λ??????????? */
uint16_t uart4_rx_available(void);
int      uart4_rx_read(void);
void     uart4_rx_flush(void);

#endif


