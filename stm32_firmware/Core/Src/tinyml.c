/*
 * ==========================================================================
 * LAB GUARDIAN - TINYML INFERENCE (110 -> 16 -> 8 -> 5 neural network)
 * ==========================================================================
 * Steps for one prediction:
 *   1. Normalise every input:  x = (raw - mean) / scale, limited to +/-4.
 *      mean and scale come from the training data (tinyml_model.h).
 *   2. Layer 1: 110 inputs -> 16 neurons, ReLU  (ReLU: negative -> 0)
 *   3. Layer 2:  16 -> 8 neurons, ReLU
 *   4. Layer 3:   8 -> 5 outputs (one score per lab state)
 *   5. Softmax turns the 5 scores into probabilities that add up to 1.
 *
 * Weights are stored as float (1928 weights = about 7.7 KB of flash). The
 * Cortex-M4F has a hardware FPU, so one prediction is about 2000
 * multiply-adds, well under 1 ms at 84 MHz.
 * ==========================================================================
 */
#include "tinyml.h"
#include "tinyml_model.h"
#include <math.h>

/* One fully connected layer: out[o] = b[o] + sum(in[i] * w[i][o]).
 * The weight for input i and neuron o is stored at w[i * n_out + o]. */
static void dense_layer(const float *in, int n_in,
                        const float *w, const float *b, int n_out,
                        int use_relu, float *out)
{
    for (int o = 0; o < n_out; o++) {
        float sum = b[o];
        for (int i = 0; i < n_in; i++) {
            sum += in[i] * w[i * n_out + o];
        }
        if (use_relu && sum < 0.0f) {
            sum = 0.0f;
        }
        out[o] = sum;
    }
}

int LG_TinyML_Predict(const float *raw_window, LG_TinyML_Result *result)
{
    float x[LG_ML_INPUTS];
    float h1[LG_ML_H1];
    float h2[LG_ML_H2];
    float score[LG_ML_CLASSES];

    if (raw_window == 0 || result == 0) {
        return -1;
    }

    /* 1. Normalise and clip. Index = frame * 11 + feature. */
    for (int t = 0; t < LG_ML_WINDOW; t++) {
        for (int f = 0; f < LG_ML_FEATURES; f++) {
            int k = t * LG_ML_FEATURES + f;
            float v = (raw_window[k] - lg_mean[f]) / lg_scale[f];
            if (v >  LG_ML_CLIP) v =  LG_ML_CLIP;
            if (v < -LG_ML_CLIP) v = -LG_ML_CLIP;
            x[k] = v;
        }
    }

    /* 2-4. The three layers. */
    dense_layer(x,  LG_ML_INPUTS, lg_w1, lg_b1, LG_ML_H1,      1, h1);
    dense_layer(h1, LG_ML_H1,     lg_w2, lg_b2, LG_ML_H2,      1, h2);
    dense_layer(h2, LG_ML_H2,     lg_w3, lg_b3, LG_ML_CLASSES, 0, score);

    /* 5. Softmax. The largest score is subtracted first so expf() never
     *    overflows; this does not change the result. */
    int best = 0;
    for (int c = 1; c < LG_ML_CLASSES; c++) {
        if (score[c] > score[best]) best = c;
    }
    float total = 0.0f;
    for (int c = 0; c < LG_ML_CLASSES; c++) {
        result->prob[c] = expf(score[c] - score[best]);
        total += result->prob[c];
    }
    for (int c = 0; c < LG_ML_CLASSES; c++) {
        result->prob[c] /= total;
    }

    result->class_id = (uint8_t)best;
    result->confidence_pct = (uint8_t)(result->prob[best] * 100.0f + 0.5f);
    return 0;
}

int LG_TinyML_SelfTest(int *total)
{
    int passed = 0;
    LG_TinyML_Result r;

    for (int n = 0; n < LG_ML_NUM_TESTS; n++) {
        LG_TinyML_Predict(&lg_test_input[n * LG_ML_INPUTS], &r);
        float diff = r.prob[lg_test_class[n]] - lg_test_prob[n];
        if (r.class_id == lg_test_class[n] && diff < 0.01f && diff > -0.01f) {
            passed++;
        }
    }
    if (total) *total = LG_ML_NUM_TESTS;
    return passed;
}

const char *LG_TinyML_ClassName(uint8_t class_id)
{
    return (class_id < LG_ML_CLASSES) ? lg_class_names[class_id] : "unknown";
}
