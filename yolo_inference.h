#ifndef YOLO_INFERENCE_H
#define YOLO_INFERENCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YOLO_CLASS_COUNT 5

/* Class IDs follow the training YAML: Early Blight, Healthy, Late Blight,
 * Leaf Miner, Leaf Mold. This module never calls any LVGL API. */
typedef struct yolo_inference yolo_inference_t;

typedef enum {
    YOLO_INFERENCE_IDLE,
    YOLO_INFERENCE_BUSY,
    YOLO_INFERENCE_RESULT_READY,
    YOLO_INFERENCE_ERROR
} yolo_inference_state_t;

typedef struct {
    uint32_t class_counts[YOLO_CLASS_COUNT];
    double inference_ms; /* Only the synchronous Ort::Session::Run call. */
} yolo_inference_result_t;

/* Starts a worker. The model is loaded on the first request and reused until
 * destroy; loading is not included in inference_ms. */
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
