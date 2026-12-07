/*
 * ==========================================================================
 * LAB GUARDIAN - VIBRATION FEATURE EXTRACTION
 * ==========================================================================
 * Input: 256 samples per axis at 1 kHz (256 ms window).
 * 1. Remove mean (gravity / DC) from each axis.
 * 2. RMS per axis -> combined RMS = sqrt(rx^2+ry^2+rz^2) -> mg.
 * 3. In-place iterative radix-2 Cooley-Tukey FFT (256 points, precomputed
 *    twiddles, 8-bit bit-reversal); power spectra of x, y, z are summed.
 * 4. Peak bin -> frequency (resolution 1000/256 = 3.9 Hz).
 * 5. Band energies: bins 2-7 (~8-27 Hz), 8-25 (~31-98 Hz), 26-102 (~102-398 Hz).
 * ==========================================================================
 */
#include "features.h"
#include "app_config.h"
#include <math.h>
#include <string.h>

#define FFT_N VIB_WINDOW_SAMPLES
#define PI_F 3.14159265358979323846f

typedef struct {
    float re;
    float im;
} cpx_t;

static cpx_t work[FFT_N];
static float spectrum[FFT_N / 2];
static float tw_re[FFT_N / 2];
static float tw_im[FFT_N / 2];
static uint8_t tw_ready = 0;

static void fft_init_twiddles(void)
{
    for (uint32_t k = 0; k < FFT_N / 2; ++k) {
        float a = -2.0f * PI_F * (float)k / (float)FFT_N;
        tw_re[k] = cosf(a);
        tw_im[k] = sinf(a);
    }
    tw_ready = 1;
}

static uint32_t reverse_bits8(uint32_t x)
{
    x = ((x & 0x55U) << 1) | ((x & 0xAAU) >> 1);
    x = ((x & 0x33U) << 2) | ((x & 0xCCU) >> 2);
    x = ((x & 0x0FU) << 4) | ((x & 0xF0U) >> 4);
    return x;
}

static void fft_real_power_accumulate(const float *in, float *power)
{
    for (uint32_t i = 0; i < FFT_N; ++i) {
        uint32_t r = reverse_bits8(i);
        work[r].re = in[i];
        work[r].im = 0.0f;
    }

    for (uint32_t len = 2; len <= FFT_N; len <<= 1) {
        uint32_t half = len >> 1;
        uint32_t step = FFT_N / len;

        for (uint32_t base = 0; base < FFT_N; base += len) {
            for (uint32_t j = 0; j < half; ++j) {
                uint32_t k = j * step;

                float tr = tw_re[k] * work[base + j + half].re
                         - tw_im[k] * work[base + j + half].im;
                float ti = tw_re[k] * work[base + j + half].im
                         + tw_im[k] * work[base + j + half].re;

                float ur = work[base + j].re;
                float ui = work[base + j].im;

                work[base + j].re = ur + tr;
                work[base + j].im = ui + ti;
                work[base + j + half].re = ur - tr;
                work[base + j + half].im = ui - ti;
            }
        }
    }

    for (uint32_t k = 1; k < FFT_N / 2; ++k) {
        float p = work[k].re * work[k].re + work[k].im * work[k].im;
        power[k] += p;
    }
}

static uint16_t band_metric(uint32_t first_bin, uint32_t last_bin)
{
    if (last_bin >= FFT_N / 2) last_bin = FFT_N / 2 - 1;
    if (first_bin > last_bin) return 0;

    float sum = 0.0f;
    uint32_t n = 0;

    for (uint32_t k = first_bin; k <= last_bin; ++k) {
        sum += spectrum[k];
        n++;
    }

    if (n == 0) return 0;

    /* Amplitude-like engineering feature, not a calibrated physical unit. */
    float v = sqrtf(sum / (float)n) / (float)FFT_N * 1000.0f;
    if (v > 65535.0f) v = 65535.0f;
    return (uint16_t)(v + 0.5f);
}

void Features_Init(void)
{
    fft_init_twiddles();
}

void Features_ComputeVibration(const float *ax, const float *ay, const float *az,
                               VibFeatures_t *out)
{
    static float x[FFT_N], y[FFT_N], z[FFT_N];
    float mx = 0.0f, my = 0.0f, mz = 0.0f;

    if (!tw_ready) fft_init_twiddles();

    for (uint32_t i = 0; i < FFT_N; ++i) {
        mx += ax[i];
        my += ay[i];
        mz += az[i];
    }

    mx /= FFT_N; my /= FFT_N; mz /= FFT_N;

    float sx = 0.0f, sy = 0.0f, sz = 0.0f;

    for (uint32_t i = 0; i < FFT_N; ++i) {
        x[i] = ax[i] - mx;
        y[i] = ay[i] - my;
        z[i] = az[i] - mz;

        sx += x[i] * x[i];
        sy += y[i] * y[i];
        sz += z[i] * z[i];
    }

    float rx = sqrtf(sx / FFT_N);
    float ry = sqrtf(sy / FFT_N);
    float rz = sqrtf(sz / FFT_N);
    float total = sqrtf(rx * rx + ry * ry + rz * rz);

    float mg = total * 1000.0f;
    if (mg > 65535.0f) mg = 65535.0f;
    out->vib_rms_mg = (uint16_t)(mg + 0.5f);

    memset(spectrum, 0, sizeof(spectrum));
    fft_real_power_accumulate(x, spectrum);
    fft_real_power_accumulate(y, spectrum);
    fft_real_power_accumulate(z, spectrum);

    uint32_t max_bin = 1;
    float max_p = spectrum[1];

    for (uint32_t k = 2; k < FFT_N / 2; ++k) {
        if (spectrum[k] > max_p) {
            max_p = spectrum[k];
            max_bin = k;
        }
    }

    float hz = (float)max_bin * ((float)VIB_SAMPLE_HZ / (float)FFT_N);
    out->vib_peak_hz = (uint16_t)(hz + 0.5f);

    /* Approximate bins for 5-30 Hz, 30-100 Hz, 100-400 Hz at 1 kHz / 256. */
    out->band1 = band_metric(2, 7);
    out->band2 = band_metric(8, 25);
    out->band3 = band_metric(26, 102);
}
