#include "new_thread0.h"
#include "uart_voice.h"
#include "uart_display.h"
#include "uart4.h"
#include "ppg_task.h"

void new_thread0_entry(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    uart9_voice_init();
    uart5_voice_init();
    uart4_voice_init();

    /* 创建串口屏任务 */
    printf("[Thread0] Creating display tasks...\r\n");
    uart5_display_task_start();
    uart4_slave_task_start();

    /* 创建 PPG 心率采集任务 */
    printf("[Thread0] Creating PPG task...\r\n");
    new_thread_ppg_entry(NULL);

    vTaskDelete(NULL);
}
