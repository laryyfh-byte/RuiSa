#include "ppg_algorithm.h"
#include "ppg_sensor.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* ------------------------------------------------------------------------- */
/*  Sampling: 20 Hz (triggered every 50ms in ppg_task.c)                    */
/* ------------------------------------------------------------------------- */
#define SAMPLE_RATE_HZ       20U
#define SAMPLE_INTERVAL_MS  50U

/* Adaptive peak detection */
#define WINDOW_SIZE_SAMPLES  (SAMPLE_RATE_HZ * 3)   /* 3-second sliding window */
#define PEAK_MIN_INTERVAL_S  0.35                   /* min 0.35 s between peaks (max ~171 BPM) */
#define PEAK_MIN_SAMPLES     ((uint16_t)((PEAK_MIN_INTERVAL_S) * (SAMPLE_RATE_HZ)))

/* Signal quality thresholds */
#define QUALITY_PEAK_VARIANCE_MAX  800U
#define QUALITY_PEAK_COUNT_MIN     2U

/* ------------------------------------------------------------------------- */
/*  Ring buffer for raw samples                                             */
/* ------------------------------------------------------------------------- */
#define RING_CAP  256U
typedef struct {
    int32_t buf[RING_CAP];
    uint16_t head;
    uint16_t count;
} ringbuf_t;

static void ring_push(ringbuf_t *r, int32_t val)
{
    r->buf[(r->head + r->count) % RING_CAP] = val;
    if (r->count < RING_CAP)
        r->count++;
}

/* ------------------------------------------------------------------------- */
/*  Internal state                                                           */
/* ------------------------------------------------------------------------- */
static ringbuf_t s_samples;
static int32_t   s_smooth[WINDOW_SIZE_SAMPLES];
static uint16_t  s_smooth_idx = 0;
static uint16_t  s_smooth_count = 0;

static uint16_t s_sample_counter   = 0;
static uint8_t  s_no_signal_ticks  = 0;

static uint16_t s_valid_bpm = 0;
static uint16_t s_valid_hrv = 0;
static uint8_t  s_valid_quality = 0;
static uint8_t  s_valid_status = 2;

/* Unified event list: stores both peaks (+idx) and valleys (-idx) for IBI */
static int16_t   s_event_times[32];
static uint8_t   s_event_idx   = 0;
static uint8_t   s_event_count = 0;

/* Pre-compute squared values for RMSSD HRV (in sample-space) */
static int32_t s_rr_intervals[16];
static uint8_t s_rr_count = 0;

/* ------------------------------------------------------------------------- */
/*  Helpers                                                                  */
/* ------------------------------------------------------------------------- */

/* Simple moving average over the last n smoothed samples */
static int32_t moving_avg_last(uint16_t n)
{
    if (n == 0) return 0;
    int64_t sum = 0;
    uint16_t cnt = (n < s_smooth_count) ? n : s_smooth_count;
    uint16_t start = (s_smooth_idx + WINDOW_SIZE_SAMPLES - cnt) % WINDOW_SIZE_SAMPLES;
    for (uint16_t i = 0; i < cnt; i++)
    {
        uint16_t idx = (start + i) % WINDOW_SIZE_SAMPLES;
        sum += s_smooth[idx];
    }
    return (int32_t)(sum / cnt);
}

/* ------------------------------------------------------------------------- */
/*  Peak detection (adaptive threshold: mean + fraction of variance)       */
/* ------------------------------------------------------------------------- */
/* Returns:  1 = peak  (local max)
 *          -1 = valley (local min)
 *           0 = nothing */
static int8_t detect_peak_or_valley(int32_t current, int32_t threshold)
{
    static int32_t s_last_val = 0;
    static int8_t  s_last_dir = 0;

    int8_t cur_dir = (current > s_last_val) ? 1 : (current < s_last_val) ? -1 : 0;

    if (cur_dir != 0 && cur_dir != s_last_dir)
    {
        int32_t delta = (cur_dir > 0) ? (current - s_last_val) : (s_last_val - current);
        if (delta > threshold)
        {
            int8_t result = s_last_dir;
            s_last_dir = cur_dir;
            s_last_val = current;
            return result;
        }
    }

    if (cur_dir != 0)
        s_last_dir = cur_dir;
    s_last_val = current;
    return 0;
}

/* ------------------------------------------------------------------------- */
/*  HRV: RMSSD over recent RR intervals (converted to ms)                  */
/* ------------------------------------------------------------------------- */
static uint16_t compute_hrv_rmssd(void)
{
    if (s_rr_count < 2) return 0;
    int64_t sum_sq = 0;
    uint8_t n = (s_rr_count < 16U) ? s_rr_count : 16U;
    for (uint8_t i = 1; i < n; i++)
    {
        int32_t diff = s_rr_intervals[i] - s_rr_intervals[i - 1];
        sum_sq += (int64_t)diff * diff;
    }
    double rmssd = sqrt((double)sum_sq / (n - 1));
    if (rmssd > 300.0) rmssd = 300.0;
    return (uint16_t)(rmssd + 0.5);
}

/* ------------------------------------------------------------------------- */
/*  Signal quality: based on peak variance and regularity                   */
/* ------------------------------------------------------------------------- */
static uint8_t assess_quality(void)
{
    if (s_event_count < QUALITY_PEAK_COUNT_MIN + 1)
        return 0;

    uint8_t n = (s_event_count < 16U) ? s_event_count : 16U;
    if (n < 3) return 0;

    /* Compute interval variance between consecutive events */
    int32_t sum = 0;
    for (uint8_t i = 1; i < n; i++)
    {
        int32_t iv = (int32_t)s_event_times[i] - (int32_t)s_event_times[i - 1];
        if (iv < 0) iv = -iv;
        s_rr_intervals[s_rr_count % 16] = iv;
        s_rr_count++;
        sum += iv;
    }
    int32_t mean_iv = sum / (n - 1);
    if (mean_iv <= 0) return 0;

    int64_t var_sum = 0;
    for (uint8_t i = 1; i < n; i++)
    {
        int32_t iv = (int32_t)s_event_times[i] - (int32_t)s_event_times[i - 1];
        if (iv < 0) iv = -iv;
        int32_t d = iv - mean_iv;
        var_sum += (int64_t)d * d;
    }
    int32_t variance = (int32_t)(var_sum / (n - 1));

    if (variance <= 50)           return 95;
    if (variance <= 150)          return 85;
    if (variance <= 300)          return 70;
    if ((uint32_t)variance <= QUALITY_PEAK_VARIANCE_MAX) return 50;
    return 20;
}

/* ------------------------------------------------------------------------- */
/*  Compute BPM from stored event times (peaks + valleys equally spaced)     */
/* ------------------------------------------------------------------------- */
static uint16_t compute_bpm_from_events(void)
{
    if (s_event_count < 3) return 0;

    uint8_t n = (s_event_count < 16U) ? s_event_count : 16U;
    if (n < 3) return 0;

    /* Count same-type pairs: peak-to-peak or valley-to-valley.
     * s_event_times stores peak idx as +value, valley idx as -value.
     * So we pair two consecutive events of the same sign. */
    int64_t total_ms = 0;
    uint8_t pair_count = 0;

    int8_t last_sign = 0;
    int32_t last_same_type_idx = 0;
    uint8_t start = (s_event_idx + 32U - n) % 32U;

    for (uint8_t i = 0; i < n; i++)
    {
        uint8_t pos = (start + i) % 32U;
        int16_t ev = s_event_times[pos];
        int8_t sign = (ev >= 0) ? 1 : -1;

        if (sign == last_sign && last_sign != 0)
        {
            int32_t diff = (ev >= 0 ? (int32_t)ev : -(int32_t)ev)
                         - (last_same_type_idx >= 0 ? last_same_type_idx : -(int32_t)last_same_type_idx);
            if (diff > 0)
            {
                total_ms += (int64_t)diff * SAMPLE_INTERVAL_MS;
                pair_count++;
            }
        }
        else
        {
            last_same_type_idx = ev;
            last_sign = sign;
        }
    }

    if (pair_count == 0) return 0;
    int64_t avg_interval_ms = total_ms / pair_count;
    if (avg_interval_ms <= 0) return 0;

    int32_t bpm = (int32_t)(60000 / avg_interval_ms);
    if (bpm < 30 || bpm > 220) return 0;
    return (uint16_t)bpm;
}

/* ------------------------------------------------------------------------- */
/*  Public API                                                              */
/* ------------------------------------------------------------------------- */
uint8_t ppg_calculate_heart_rate(ppg_result_t *result, const ppg_raw_data_t *data)
{
    if (!result || !data)
        return 1;  /* invalid parameter */

    /* filtered_ch1 is the IIR-filtered signal used for peak detection */
    int32_t filtered = data->filtered_ch1;

    s_sample_counter++;

    /* --------------------------------------------------------------------- */
    /* 1. Push into ring buffer and update smoothed sample                   */
    /* --------------------------------------------------------------------- */
    ring_push(&s_samples, filtered);

    /* Sliding-window exponential-ish filter: simple IIR */
    s_smooth[s_smooth_idx] = filtered;
    s_smooth_idx = (s_smooth_idx + 1) % WINDOW_SIZE_SAMPLES;
    if (s_smooth_count < WINDOW_SIZE_SAMPLES)
        s_smooth_count++;

    /* --------------------------------------------------------------------- */
    /* 2. Adaptive threshold = fraction of variance in sliding window       */
    /* --------------------------------------------------------------------- */
    int32_t mean = moving_avg_last(s_smooth_count);
    int32_t variance = 0;
    if (s_smooth_count > 0)
    {
        uint16_t cnt = s_smooth_count;
        uint16_t start = (s_smooth_idx + WINDOW_SIZE_SAMPLES - cnt) % WINDOW_SIZE_SAMPLES;
        int64_t sq_sum = 0;
        for (uint16_t i = 0; i < cnt; i++)
        {
            uint16_t idx = (start + i) % WINDOW_SIZE_SAMPLES;
            int32_t d = s_smooth[idx] - mean;
            sq_sum += (int64_t)d * d;
        }
        variance = (int32_t)(sq_sum / cnt);
    }
    /* Threshold = 20% of std-dev; min 10 to catch large-amplitude waveforms */
    int32_t std_dev = (variance > 0) ? (int32_t)sqrt((double)variance) : 0;
    int32_t threshold = (std_dev * 20) / 100;
    if (threshold < 10) threshold = 10;

    /* --------------------------------------------------------------------- */
    /* 3. Peak OR valley detection with minimum interval guard                */
    /* --------------------------------------------------------------------- */
    int8_t event_type = detect_peak_or_valley(filtered, threshold);

    if (event_type != 0 && s_sample_counter > PEAK_MIN_SAMPLES)
    {
        /* Store event with sign to distinguish peaks (+) from valleys (-) */
        int16_t ev = (int16_t)s_sample_counter;
        if (event_type < 0) ev = (int16_t)(-ev);
        s_event_times[s_event_idx] = ev;
        s_event_idx = (s_event_idx + 1) % 32;
        if (s_event_count < 32) s_event_count++;

        /* Reset no-signal watchdog */
        s_no_signal_ticks = 0;

        /* Compute BPM every time we accumulate a same-type event pair */
        uint16_t bpm = compute_bpm_from_events();
        if (bpm > 0)
        {
            s_valid_bpm = bpm;
            s_valid_quality = assess_quality();
            s_valid_hrv = compute_hrv_rmssd();
        }

        s_sample_counter = 0;
    }

    /* --------------------------------------------------------------------- */
    /* 4. No-signal watchdog: if too long without peaks, mark signal lost   */
    /* --------------------------------------------------------------------- */
    s_no_signal_ticks++;
    if (s_no_signal_ticks > (10U * SAMPLE_RATE_HZ))
    {
        s_event_count = 0;
        s_event_idx   = 0;
        s_valid_bpm     = 0;
        s_valid_quality = 0;
        s_valid_hrv     = 0;
        s_valid_status  = 2;
        s_no_signal_ticks = 0;
    }

    /* --------------------------------------------------------------------- */
    /* 5. Determine status and populate result                              */
    /* --------------------------------------------------------------------- */
    if (s_valid_bpm > 0)
    {
        if (s_valid_quality >= 60)
        {
            s_valid_status = 0;  /* normal */
        }
        else
        {
            s_valid_status = 1;  /* weak signal */
        }
    }

    result->heart_rate     = s_valid_bpm;
    result->hrv            = s_valid_hrv;
    result->signal_quality = s_valid_quality;
    result->status         = s_valid_status;

    return 0;  /* data processed OK */
}
