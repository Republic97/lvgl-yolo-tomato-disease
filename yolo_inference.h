#ifndef YOLO_INFERENCE_H
#define YOLO_INFERENCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YOLO_CLASS_COUNT 5
#define YOLO_BENCHMARK_WARMUP_ROUNDS 10
#define YOLO_BENCHMARK_TEST_ROUNDS 50
#define YOLO_REPORT_PATH_SIZE 1024

/* Class IDs follow the training YAML: Early Blight, Healthy, Late Blight,
 * Leaf Miner, Leaf Mold. This module never calls any LVGL API. */
typedef struct yolo_inference yolo_inference_t;

typedef enum {
    YOLO_INFERENCE_IDLE,
    YOLO_INFERENCE_BUSY,
    YOLO_INFERENCE_RESULT_READY,
    YOLO_INFERENCE_BENCHMARK_READY,
    YOLO_INFERENCE_ERROR
} yolo_inference_state_t;

typedef struct {
    uint32_t class_counts[YOLO_CLASS_COUNT];
    /* Preprocessing through finished RGB565 image; excludes model loading,
     * acquisition, queueing, GUI presentation and CSV I/O. */
    double detection_ms;
} yolo_inference_result_t;

typedef enum {
    YOLO_BENCHMARK_LOADING,
    YOLO_BENCHMARK_WARMUP,
    YOLO_BENCHMARK_MEASURING,
    YOLO_BENCHMARK_SAVING
} yolo_benchmark_phase_t;

typedef struct {
    yolo_benchmark_phase_t phase;
    uint32_t completed;
    uint32_t total;
} yolo_benchmark_progress_t;

/* The UI receives only the mean Run() time; all other statistics/raw samples
 * stay in the CSV. A ready result means the CSV has been closed successfully. */
typedef struct {
    double mean_inference_ms;
    char csv_path[YOLO_REPORT_PATH_SIZE];
} yolo_benchmark_result_t;

/* Starts a worker. The model is loaded on the first request and reused until
 * destroy; loading is excluded from detection_ms and benchmark samples. */
yolo_inference_t * yolo_inference_create(const char * model_path,
                                         uint16_t display_width,
                                         uint16_t display_height,
                                         char * error,
                                         size_t error_size);

/* Copies a complete full-range BT.601 YUV420P frame before returning. */
bool yolo_inference_submit_yuv420(yolo_inference_t * inference,
                                 const uint8_t * data,
                                 uint16_t width,
                                 uint16_t height,
                                 size_t data_size);

/* Runs the complete pipeline 10 + 50 times on one copied, frozen frame.
 * report_directory defaults to reports/performance when NULL or empty. */
bool yolo_inference_submit_benchmark_yuv420(yolo_inference_t * inference,
                                           const uint8_t * data,
                                           uint16_t width,
                                           uint16_t height,
                                           size_t data_size,
                                           const char * report_directory);

bool yolo_inference_get_benchmark_progress(yolo_inference_t * inference,
                                           yolo_benchmark_progress_t * progress);

bool yolo_inference_take_benchmark_result(yolo_inference_t * inference,
                                          yolo_benchmark_result_t * result);

yolo_inference_state_t yolo_inference_get_state(yolo_inference_t * inference);

/* RGB565LE output size is display_width * display_height * 2. Consuming a
 * result transitions the worker back to IDLE. */
bool yolo_inference_take_result(yolo_inference_t * inference,
                                yolo_inference_result_t * result,
                                uint8_t * pixels,
                                size_t pixels_size);

void yolo_inference_get_error(yolo_inference_t * inference,
                              char * error,
                              size_t error_size);

/* Requests cancellation and joins the worker before releasing model/buffers. */
void yolo_inference_destroy(yolo_inference_t * inference);

#ifdef __cplusplus
}
#endif

#endif
