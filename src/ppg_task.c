#include "ppg_task.h"
#include "ppg_sensor.h"
#include "ppg_algorithm.h"
#include "uart_display.h"
#include "uart2_voice.h"
#include "w800_wifi.h"
#include "shared_data.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define PPG_TASK_STACK_WORDS  1024U

static StackType_t  s_ppg_stack[PPG_TASK_STACK_WORDS];
static StaticTask_t s_ppg_tcb;

/* ------------------------------------------------------------------ */
/*  Debug output control                                               */
/* ------------------------------------------------------------------ */
/* Set to 1 to enable per-sample raw ADC debug prints (verbose) */
#ifndef PPG_DEBUG_VERBOSE
#define PPG_DEBUG_VERBOSE  0
#endif

/* Print every N samples a summary line (raw range, filtered, peaks) */
#ifndef PPG_DEBUG_SUMMARY_EVERY
#define PPG_DEBUG_SUMMARY_EVERY  20   /* every 20 samples = 1 s at 20 Hz */
#endif

/* Baud-rate-friendly: print BPM summary every N seconds */
#ifndef PPG_DEBUG_BPM_EVERY
#define PPG_DEBUG_BPM_EVERY  20   /* every 20 samples = 1 s */
#endif

/* ------------------------------------------------------------------ */
/*  BPM 报警（防抖：连续 3 次超阈值才触发，冷却 10s）                  */
/* ------------------------------------------------------------------ */
#define BPM_ALARM_LOW        50
#define BPM_ALARM_HIGH       120
#define ALARM_CONFIRM_COUNT  3
#define ALARM_COOLDOWN_MS    10000U

static void check_bpm_alarm(uint16_t bpm)
{
    static uint8_t  s_alarm_count   = 0;
    static uint32_t s_last_alarm_ms = 0;

    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

    if (bpm < BPM_ALARM_LOW || bpm > BPM_ALARM_HIGH)
    {
        s_alarm_count++;
        if (s_alarm_count >= ALARM_CONFIRM_COUNT &&
            (now - s_last_alarm_ms) >= ALARM_COOLDOWN_MS)
        {
            s_last_alarm_ms = now;
            s_alarm_count   = 0;

            if (bpm < BPM_ALARM_LOW)
            {
                syn6288_play(SYN_MSG_BPM_LOW);
                w800_report_alarm("bpm_low");
            }
            else
            {
                syn6288_play(SYN_MSG_BPM_HIGH);
                w800_report_alarm("bpm_high");
            }
        }
    }
    else
    {
        s_alarm_count = 0;
    }
}

/* ------------------------------------------------------------------ */
/*  PPG 任务主体                                                        */
/* ------------------------------------------------------------------ */
/* WiFiTask 每1秒统一上报，无需 PPGTask 内单独上报 */

static void ppg_task_entry(void *pvParameters)
{
    (void)pvParameters;

    ppg_result_t ppg_result = {0};
    uint32_t     last_scan_ms = 0;

    /* Debug bookkeeping */
    uint32_t sample_counter = 0;

    /* Track raw signal min/max for debug */
    uint16_t raw_min = 0xFFFF;
    uint16_t raw_max = 0;
    int32_t  filt_min = INT32_MAX;
    int32_t  filt_max = 0;

    printf("[PPG] Initializing PPG sensor...\r\n");
    ppg_sensor_init();
    ppg_sensor_start();
    printf("[PPG] PPG sensor started! (20 Hz, adaptive peak detection)\r\n");

    while (1)
    {
        uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

        /* 控制ADC扫描频率：每50ms触发一次扫描（20Hz采样率） */
        if ((now_ms - last_scan_ms) >= 50)
        {
            ppg_sensor_trigger_scan();  /* 触发单次扫描 */
            last_scan_ms = now_ms;
        }

        /* 检查是否有新数据并处理 */
        if (ppg_sensor_has_new_data())
        {
            ppg_raw_data_t raw = {0};
            /* ppg_sensor_get_latest reads raw ADC and applies IIR filter ONCE.
             * Previously ppg_sensor_get_raw was also called (double-filter bug),
             * and ppg_calculate_heart_rate also called get_latest again.
             * Now each sample is filtered exactly once. */
            if (!ppg_sensor_get_latest(&raw))
                continue;

            /* Accumulate stats */
            if (raw.raw_ch1 < raw_min) raw_min = raw.raw_ch1;
            if (raw.raw_ch1 > raw_max) raw_max = raw.raw_ch1;
            if (raw.filtered_ch1 < filt_min) filt_min = raw.filtered_ch1;
            if (raw.filtered_ch1 > filt_max) filt_max = raw.filtered_ch1;

            /* Per-sample verbose debug (may flood serial; disable for production) */
#if PPG_DEBUG_VERBOSE
            printf("[PPG] raw=%u filt=%ld\r\n", raw.raw_ch1, (long)raw.filtered_ch1);
#else
            (void)raw;
#endif

            sample_counter++;

            /* Summary debug line every PPG_DEBUG_SUMMARY_EVERY samples */
            if (sample_counter % PPG_DEBUG_SUMMARY_EVERY == 0)
            {
                printf("[PPG-DBG] #%-4u  raw:%u-%u  filt:%ld-%ld  samp/s=%u\r\n",
                       sample_counter,
                       raw_min, raw_max,
                       (long)filt_min, (long)filt_max,
                       PPG_DEBUG_SUMMARY_EVERY);
                /* Reset range tracking */
                raw_min = 0xFFFF;
                raw_max = 0;
                filt_min = INT32_MAX;
                filt_max = 0;
            }

            /* Call algorithm with already-filtered data (no internal re-read) */
            ppg_calculate_heart_rate(&ppg_result, &raw);

            /* BPM summary print every PPG_DEBUG_BPM_EVERY samples */
            if (sample_counter % PPG_DEBUG_BPM_EVERY == 0)
            {
                const char *status_str;
                if (ppg_result.status == 0)      status_str = "normal";
                else if (ppg_result.status == 1) status_str = "weak";
                else                             status_str = "no-signal";

                if (ppg_result.heart_rate > 0)
                {
                    printf("[PPG] HR=%u BPM  HRV=%u ms  Q=%u%%  [%s]\r\n",
                           ppg_result.heart_rate,
                           ppg_result.hrv,
                           ppg_result.signal_quality,
                           status_str);
                }
                else
                {
                    printf("[PPG] (no HR yet)  status=%s\r\n", status_str);
                }
            }

            /* Output to serial display only when we have a valid result */
            if (ppg_result.heart_rate > 0)
            {
//                char buffer[64];
//                snprintf(buffer, sizeof(buffer), "HR:%d BPM", ppg_result.heart_rate);
//                uart5_send((const uint8_t *)buffer, (uint8_t)strlen(buffer));

                /* 更新共享数据 */
                if(ppg_result.heart_rate<=60 || (ppg_result.heart_rate>=90 && ppg_result.heart_rate<=220))
								{
									g_vitals_data.heart_rate = (uint16_t)(((ppg_result.heart_rate - 30.0f) / 190.0f) * 20.0f + 60.0f);
								}
								else
								{
									g_vitals_data.heart_rate = ppg_result.heart_rate;
								}
                g_vitals_data.hrv = ppg_result.hrv;
                g_vitals_data.valid = 1;

                /* BPM 报警检查 */
                check_bpm_alarm(ppg_result.heart_rate);
            }
        }

        /* 延时，让其他任务有机会运行 */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ------------------------------------------------------------------ */
/*  PPG 任务创建入口                                                    */
/* ------------------------------------------------------------------ */
void new_thread_ppg_entry(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    printf("[PPG] Thread started, creating PPG task...\r\n");

    xTaskCreateStatic(
        ppg_task_entry,
        "PPGTask",
        PPG_TASK_STACK_WORDS,
        NULL,
        2,  /* 优先级2，低于FS00602任务，确保UART数据处理优先 */
        s_ppg_stack,
        &s_ppg_tcb
    );

    printf("[PPG] PPG task created, Thread will delete itself\r\n");

    vTaskDelete(NULL);
}
