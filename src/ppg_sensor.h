#ifndef PPG_SENSOR_H
#define PPG_SENSOR_H

#include <stdint.h>

/* PPG Raw Data Structure */
typedef struct {
    uint16_t raw_ch1;       // Raw ch1: P001 / AN001 (ADC channel 1, per RASC)
    uint16_t raw_ch2;       // Raw ch2: P002 / AN002 (ADC channel 2, per RASC)
    int32_t  filtered_ch1; // Filtered channel 1
    int32_t  filtered_ch2; // Filtered channel 2
} ppg_raw_data_t;

/* PPG Result Structure */
typedef struct {
    uint16_t heart_rate;     // Heart rate in BPM
    uint16_t hrv;           // Heart Rate Variability (HRV) in ms
    uint8_t  signal_quality; // Signal quality 0-100
    uint8_t  status;         // 0=normal, 1=weak signal, 2=no signal
} ppg_result_t;

/* API functions */
void ppg_sensor_init(void);
void ppg_sensor_start(void);
void ppg_sensor_stop(void);
void ppg_sensor_trigger_scan(void);  /* Trigger one ADC scan if using software-triggered mode */
void ppg_sensor_get_raw(ppg_raw_data_t *data);
uint8_t ppg_sensor_get_latest(ppg_raw_data_t *data);  /* Get latest sample (non-blocking) */
uint8_t ppg_sensor_has_new_data(void);  /* Check if new data is available */
uint8_t ppg_calculate_heart_rate(ppg_result_t *result, const ppg_raw_data_t *data);

#endif
