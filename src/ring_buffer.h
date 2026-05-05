/**
 * @file ring_buffer.h
 * @brief 通用环形缓冲区模块 - 用于UART和ADC数据缓存
 */

#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>
#include <stdbool.h>
#include "FreeRTOS.h"
#include "queue.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 环形缓冲区结构体 */
typedef struct {
    uint8_t *buffer;           /* 缓冲区指针 */
    uint16_t size;             /* 缓冲区大小 */
    volatile uint16_t head;    /* 写入位置 */
    volatile uint16_t tail;     /* 读取位置 */
    bool is_full;              /* 缓冲区是否已满 */
} ring_buffer_t;

/* 数据包结构 - 用于FreeRTOS队列传输 */
typedef struct {
    uint8_t *data;             /* 数据指针 */
    uint16_t length;           /* 数据长度 */
    uint32_t timestamp;        /* 时间戳（可选） */
} data_packet_t;

/**
 * @brief 初始化环形缓冲区
 * @param rb 环形缓冲区指针
 * @param buffer 缓冲区内存指针
 * @param size 缓冲区大小
 */
void ring_buffer_init(ring_buffer_t *rb, uint8_t *buffer, uint16_t size);

/**
 * @brief 向环形缓冲区写入一个字节
 * @param rb 环形缓冲区指针
 * @param data 要写入的字节
 * @return true 成功, false 缓冲区已满
 */
bool ring_buffer_put(ring_buffer_t *rb, uint8_t data);

/**
 * @brief 从环形缓冲区读取一个字节
 * @param rb 环形缓冲区指针
 * @param data 读取的字节指针
 * @return true 成功, false 缓冲区为空
 */
bool ring_buffer_get(ring_buffer_t *rb, uint8_t *data);

/**
 * @brief 获取可读字节数
 * @param rb 环形缓冲区指针
 * @return 可读字节数
 */
uint16_t ring_buffer_available(ring_buffer_t *rb);

/**
 * @brief 获取可写空间
 * @param rb 环形缓冲区指针
 * @return 可写字节数
 */
uint16_t ring_buffer_space(ring_buffer_t *rb);

/**
 * @brief 清空环形缓冲区
 * @param rb 环形缓冲区指针
 */
void ring_buffer_flush(ring_buffer_t *rb);

/**
 * @brief 从环形缓冲区读取多个字节（不移动tail指针，用于查看）
 * @param rb 环形缓冲区指针
 * @param data 输出缓冲区
 * @param max_len 最大读取长度
 * @param offset 从tail开始的偏移量
 * @return 实际读取的字节数
 */
uint16_t ring_buffer_peek(ring_buffer_t *rb, uint8_t *data, uint16_t max_len, uint16_t offset);

/**
 * @brief 跳过指定数量的字节
 * @param rb 环形缓冲区指针
 * @param count 要跳过的字节数
 */
void ring_buffer_skip(ring_buffer_t *rb, uint16_t count);

#ifdef __cplusplus
}
#endif

#endif /* RING_BUFFER_H */
