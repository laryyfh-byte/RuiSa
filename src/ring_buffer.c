/**
 * @file ring_buffer.c
 * @brief 通用环形缓冲区实现
 */

#include "ring_buffer.h"
#include <string.h>

void ring_buffer_init(ring_buffer_t *rb, uint8_t *buffer, uint16_t size)
{
    if (rb == NULL || buffer == NULL || size == 0)
        return;

    rb->buffer = buffer;
    rb->size = size;
    rb->head = 0;
    rb->tail = 0;
    rb->is_full = false;
}

bool ring_buffer_put(ring_buffer_t *rb, uint8_t data)
{
    if (rb == NULL || rb->buffer == NULL)
        return false;

    /* 检查缓冲区是否已满 */
    if (rb->is_full)
        return false;

    /* 写入数据 */
    rb->buffer[rb->head] = data;
    rb->head = (rb->head + 1) % rb->size;

    /* 检查是否已满 */
    if (rb->head == rb->tail)
        rb->is_full = true;

    return true;
}

bool ring_buffer_get(ring_buffer_t *rb, uint8_t *data)
{
    if (rb == NULL || rb->buffer == NULL || data == NULL)
        return false;

    /* 检查缓冲区是否为空 */
    if (!rb->is_full && rb->head == rb->tail)
        return false;

    /* 读取数据 */
    *data = rb->buffer[rb->tail];
    rb->tail = (rb->tail + 1) % rb->size;
    rb->is_full = false;

    return true;
}

uint16_t ring_buffer_available(ring_buffer_t *rb)
{
    if (rb == NULL)
        return 0;

    if (rb->is_full)
        return rb->size;

    if (rb->head >= rb->tail)
        return rb->head - rb->tail;
    else
        return rb->size - rb->tail + rb->head;
}

uint16_t ring_buffer_space(ring_buffer_t *rb)
{
    if (rb == NULL)
        return 0;

    return rb->size - ring_buffer_available(rb);
}

void ring_buffer_flush(ring_buffer_t *rb)
{
    if (rb == NULL)
        return;

    rb->head = 0;
    rb->tail = 0;
    rb->is_full = false;
}

uint16_t ring_buffer_peek(ring_buffer_t *rb, uint8_t *data, uint16_t max_len, uint16_t offset)
{
    if (rb == NULL || rb->buffer == NULL || data == NULL || max_len == 0)
        return 0;

    uint16_t available = ring_buffer_available(rb);
    if (offset >= available)
        return 0;

    uint16_t read_len = (available - offset < max_len) ? (available - offset) : max_len;
    uint16_t start_pos = (rb->tail + offset) % rb->size;

    for (uint16_t i = 0; i < read_len; i++)
    {
        data[i] = rb->buffer[(start_pos + i) % rb->size];
    }

    return read_len;
}

void ring_buffer_skip(ring_buffer_t *rb, uint16_t count)
{
    if (rb == NULL)
        return;

    uint16_t available = ring_buffer_available(rb);
    if (count > available)
        count = available;

    rb->tail = (rb->tail + count) % rb->size;
    rb->is_full = false;
}
