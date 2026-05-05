#ifndef PPG_ALGORITHM_H
#define PPG_ALGORITHM_H

#include <stdint.h>
#include "ppg_sensor.h"

/* Heart rate calculation function - peak detection based */
uint8_t ppg_calculate_heart_rate(ppg_result_t *result, const ppg_raw_data_t *data);

#endif
