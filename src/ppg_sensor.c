#include "ppg_sensor.h"
#include "r_adc.h"
#include "hal_data.h"

/* 外部变量 - 由 RASC 生成的代码 */
extern const adc_instance_t g_adc0;
extern const adc_cfg_t g_adc0_cfg;
extern const adc_channel_cfg_t g_adc0_channel_cfg;

static int32_t filter_ch1 = -1;  /* -1 = not yet initialized */
static int32_t filter_ch2 = -1;

/* 使用静态变量存储最新ADC数据，避免ISR中频繁操作队列 */
static volatile ppg_raw_data_t s_latest_adc_data = {0};
static volatile uint8_t s_adc_data_ready = 0;

/*
 * 重要：RASC 中若 ADC Mode = Continuous Scan（连续扫描），则 R_ADC_ScanStart()
 * 一旦启动后，硬件会在每轮通道扫完后自动开始下一轮，Scan End 中断会以极高频率
 * 反复进入，导致 CPU 几乎一直在 adc0_callback 中，其它任务（串口等）无法运行。
 *
 * 处理方式（二选一，推荐优先改 RASC）：
 * 1) 在 RASC 中将 Mode 改为 Single Scan（单次扫描）—— 与“任务每 50ms ScanStart 一次”一致；
 * 2) 若暂时保持 Continuous Scan：在回调末尾 R_ADC_ScanStop()，由任务周期 ScanStart 控制采样率。
 *
 * 下面在回调中调用 ScanStop，对 Single Scan 模式下通常无害（本轮已结束）。
 */
void adc0_callback(adc_callback_args_t * p_args)
{
    if (p_args->event == ADC_EVENT_SCAN_COMPLETE)
    {
        uint16_t ch1_raw = 0;
        uint16_t ch2_raw = 0;

        /* 与 RASC 一致：AN001=P001 -> channel 1，AN002=P002 -> channel 2 */
        R_ADC_Read(g_adc0.p_ctrl, ADC_CHANNEL_1, &ch1_raw);
        R_ADC_Read(g_adc0.p_ctrl, ADC_CHANNEL_2, &ch2_raw);

        s_latest_adc_data.raw_ch1 = ch1_raw;
        s_latest_adc_data.raw_ch2 = ch2_raw;
        s_adc_data_ready = 1;

        /* 阻止连续扫描自动重启，把节奏交给任务里的 ppg_sensor_trigger_scan() */
        (void) R_ADC_ScanStop(g_adc0.p_ctrl);
    }
}

/* 初始化 PPG 传感器 */
void ppg_sensor_init(void)
{
    filter_ch1 = -1;
    filter_ch2 = -1;
    s_adc_data_ready = 0;
}

/* 启动 PPG 采集 - 由任务按需 ScanStart；勿在 Open 时启动连续扫描 */
void ppg_sensor_start(void)
{
    R_ADC_Open(g_adc0.p_ctrl, &g_adc0_cfg);
    R_ADC_ScanCfg(g_adc0.p_ctrl, &g_adc0_channel_cfg);
}

/* 停止 PPG 采集 */
void ppg_sensor_stop(void)
{
    R_ADC_ScanStop(g_adc0.p_ctrl);
    R_ADC_Close(g_adc0.p_ctrl);
}

/* 触发一次ADC扫描（在任务中调用，不在ISR中） */
void ppg_sensor_trigger_scan(void)
{
    if (g_adc0.p_ctrl != NULL)
    {
        (void) R_ADC_ScanStart(g_adc0.p_ctrl);
    }
}

/* 获取滤波后原始数据 - 从静态变量获取最新数据（非阻塞） */
void ppg_sensor_get_raw(ppg_raw_data_t *data)
{
    if (data == NULL)
    {
        return;
    }

    data->raw_ch1 = s_latest_adc_data.raw_ch1;
    data->raw_ch2 = s_latest_adc_data.raw_ch2;

    /* First sample: initialize filter to raw value (avoids startup transients) */
    if (filter_ch1 < 0)
        filter_ch1 = (int32_t)data->raw_ch1;
    else
        filter_ch1 = (filter_ch1 * 7 + data->raw_ch1) / 8;
    if (filter_ch2 < 0)
        filter_ch2 = (int32_t)data->raw_ch2;
    else
        filter_ch2 = (filter_ch2 * 7 + data->raw_ch2) / 8;
    data->filtered_ch1 = filter_ch1;
    data->filtered_ch2 = filter_ch2;
}

/* 获取最新数据（非阻塞） */
uint8_t ppg_sensor_get_latest(ppg_raw_data_t *data)
{
    if (data == NULL)
    {
        return 0;
    }

    if (s_adc_data_ready)
    {
        data->raw_ch1 = s_latest_adc_data.raw_ch1;
        data->raw_ch2 = s_latest_adc_data.raw_ch2;

        /* First sample: initialize filter to raw value (avoids startup transients) */
        if (filter_ch1 < 0)
            filter_ch1 = (int32_t)data->raw_ch1;
        else
            filter_ch1 = (filter_ch1 * 7 + data->raw_ch1) / 8;
        if (filter_ch2 < 0)
            filter_ch2 = (int32_t)data->raw_ch2;
        else
            filter_ch2 = (filter_ch2 * 7 + data->raw_ch2) / 8;
        data->filtered_ch1 = filter_ch1;
        data->filtered_ch2 = filter_ch2;

        s_adc_data_ready = 0;
        return 1;
    }

    return 0;
}

/* 检查是否有新数据（非阻塞） */
uint8_t ppg_sensor_has_new_data(void)
{
    return s_adc_data_ready;
}
