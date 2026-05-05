#include "new_thread1.h"
#include "uart8.h"
#include "uart_debug.h"
#include "uart2_voice.h"

#define DEBUG_TASK_STACK_WORDS   1024U
#define CAMERA_TASK_STACK_WORDS  1024U

static StackType_t  s_debug_stack[DEBUG_TASK_STACK_WORDS];
static StaticTask_t s_debug_tcb;

static StackType_t  s_camera_stack[CAMERA_TASK_STACK_WORDS];
static StaticTask_t s_camera_tcb;

void new_thread1_entry(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    /* 初始化 UART2（语音）、UART7（调试）和 UART8（摄像头） */
    uart2_voice_init();   /* UART2 - 语音模块 */
    uart_debug_init();    /* UART7 - 调试串口 */
    uart8_init();         /* UART8 - 摄像头数据接收 */

    /* 调试发送任务，优先级 1 */
    xTaskCreateStatic(
        debug_uart_task,
        "DbgUART",
        DEBUG_TASK_STACK_WORDS,
        NULL,
        1,
        s_debug_stack,
        &s_debug_tcb
    );

    /* 摄像头帧解析任务，优先级 2 */
    xTaskCreateStatic(
        camera_task,
        "CameraTask",
        CAMERA_TASK_STACK_WORDS,
        NULL,
        2,
        s_camera_stack,
        &s_camera_tcb
    );

    /* 初始化完成，删除自身 */
    vTaskDelete(NULL);
}
