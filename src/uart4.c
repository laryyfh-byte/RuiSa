#include "uart4.h"
#include "hal_data.h"
#include "shared_data.h"
#include "uart_display.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
/*RX511   TX512*/
/* ------------------------------------------------------------------ */
/*  ????????????UART4 RX??                                              */
/* ------------------------------------------------------------------ */
#define UART4_RX_BUF_SIZE  64

static uint8_t  s_uart4_rx_buf[UART4_RX_BUF_SIZE];
static uint16_t s_uart4_rx_head = 0;
static uint16_t s_uart4_rx_tail = 0;

static inline uint16_t uart4_rx_next(uint16_t idx)
{
    return (uint16_t)((idx + 1U) % UART4_RX_BUF_SIZE);
}

uint16_t uart4_rx_available(void)
{
    return (uint16_t)((s_uart4_rx_head - s_uart4_rx_tail + UART4_RX_BUF_SIZE) % UART4_RX_BUF_SIZE);
}

int uart4_rx_read(void)
{
    if (s_uart4_rx_head == s_uart4_rx_tail)
        return -1;
    uint8_t ch = s_uart4_rx_buf[s_uart4_rx_tail];
    s_uart4_rx_tail = uart4_rx_next(s_uart4_rx_tail);
    return (int)ch;
}

void uart4_rx_flush(void)
{
    s_uart4_rx_tail = s_uart4_rx_head;
}

/* ------------------------------------------------------------------ */
/*  ?????                                                              */
/* ------------------------------------------------------------------ */
void uart4_voice_init(void)
{
    fsp_err_t err = FSP_SUCCESS;
    err = R_SCI_UART_Open(g_uart4.p_ctrl, g_uart4.p_cfg);
    assert(FSP_SUCCESS == err);

    /* UART4 ?? mutex ?? semaphore ???? uart5_voice_init() ????????? */
}

/* ------------------------------------------------------------------ */
/*  ????????????????                                                  */
/* ------------------------------------------------------------------ */
void uart4_callback(uart_callback_args_t *p_args)
{
    switch (p_args->event)
    {
        case UART_EVENT_TX_COMPLETE:
        {
            BaseType_t higherPrioTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(s_uart4_tx_sem, &higherPrioTaskWoken);
            portYIELD_FROM_ISR(higherPrioTaskWoken);
            break;
        }

        case UART_EVENT_RX_CHAR:
        {
            uint8_t ch = (uint8_t)(p_args->data & 0xFFU);
            uint16_t next = uart4_rx_next(s_uart4_rx_head);
            if (next != s_uart4_rx_tail)
            {
                s_uart4_rx_buf[s_uart4_rx_head] = ch;
                s_uart4_rx_head = next;
            }
            break;
        }

        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  ???????????? + SemaphoreTake + ?????                              */
/* ------------------------------------------------------------------ */
#define UART_TX_TIMEOUT_MS  100   // ??????????

void uart4_safe_send(const uint8_t *buf, uint8_t len)
{
    if (pdTRUE != xSemaphoreTake(s_uart4_mutex, portMAX_DELAY))
        return;

    for (uint8_t i = 0; i < len; i++)
    {
        if (FSP_SUCCESS != R_SCI_UART_Write(g_uart4.p_ctrl, &buf[i], 1))
        {
            xSemaphoreGive(s_uart4_mutex);
            return;
        }

        if (pdTRUE != xSemaphoreTake(s_uart4_tx_sem, pdMS_TO_TICKS(UART_TX_TIMEOUT_MS)))
        {
            /* ????????????????????? */
            printf("[UART4] TX timeout at byte %u\r\n", (unsigned)i);
            xSemaphoreGive(s_uart4_mutex);
            return;
        }
    }

    xSemaphoreGive(s_uart4_mutex);
}

void uart4_send(const uint8_t *buf, uint8_t len)
{
    uart4_safe_send(buf, len);
}

/* ------------------------------------------------------------------ */
/*  UART4 ????????????? - ? 50ms ????????????? SOS ????               */
/* ------------------------------------------------------------------ */
#define UART4_SLAVE_STACK_WORDS  512U

static StackType_t  s_uart4_slave_stack[UART4_SLAVE_STACK_WORDS];
static StaticTask_t s_uart4_slave_tcb;

/* SOS ?????0x12???? ????????????????? */
static void uart4_check_sos(void)
{
    while (uart4_rx_available() > 0)
    {
        int ch = uart4_rx_read();
        if (ch < 0) break;
        if ((uint8_t)ch == 0x12)
        {
            g_vitals_data.sos = 1;
            BaseType_t higherPrioTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(s_sos_event_sem, &higherPrioTaskWoken);
            portYIELD_FROM_ISR(higherPrioTaskWoken);
            printf("[UART4 Slave] SOS 0x12 detected from slave screen\r\n");
        }
    }
}

static void uart4_slave_task(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    printf("[UART4 Slave] Task started\r\n");

    while (1)
    {
        /* ?????? SOS ????0x12??????????????????? */
        uart4_check_sos();

        /* ????????????????????H ??????? ???????? */
        char buffer[128];
        int len = snprintf(buffer, sizeof(buffer),
            "H.g_heart.txt=\"%u\"\xff\xff\xff"
            "H.g_CO.txt=\"%uppm\"\xff\xff\xff"
            "H.g_TVOC.txt=\"%.2f\"\xff\xff\xff"
            "H.g_HCHO.txt=\"%.2f\"\xff\xff\xff",
            (unsigned)g_vitals_data.heart_rate,
            (unsigned)g_vitals_data.co2,
            g_vitals_data.tvoc / 1000.0f,
            g_vitals_data.hcho / 1000.0f);

        if (len > 0)
        {
            uart4_safe_send((const uint8_t *)buffer, (uint8_t)len);
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ------------------------------------------------------------------ */
/*  UART4 slave task creation                                             */
/* ------------------------------------------------------------------ */
void uart4_slave_task_start(void)
{
    xTaskCreateStatic(
        uart4_slave_task,
        "UART4Slave",
        UART4_SLAVE_STACK_WORDS,
        NULL,
        3,  /* ?????3 */
        s_uart4_slave_stack,
        &s_uart4_slave_tcb
    );
}
