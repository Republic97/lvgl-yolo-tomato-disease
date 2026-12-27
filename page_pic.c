/**
 * @file ui.c
 *
 */

/*********************
 *      INCLUDES
 *********************/


#include "page_pic.h"
#include "camera_preview.h"
#include "servo_control.h"
#include "yolo_inference.h"

#include <stdio.h>
#include <stdlib.h>

#if 1

static uint16_t page_open(void);
static uint16_t page_close(void);
static void page_close_event_handler(lv_event_t * e);
static void direction_button_event_handler(lv_event_t * e);
static void inference_toggle_event_handler(lv_event_t * e);
static void update_result_labels(const yolo_inference_result_t * result);
static void poll_inference_result(void);
static void set_inference_busy(bool busy);
static void init_visual_resources(void);
static void camera_refresh_timer_cb(lv_timer_t * timer);
static void servo_move_timer_cb(lv_timer_t * timer);
static lv_obj_t * create_overlay_button(lv_obj_t * parent,
                                        const char * text,
                                        int32_t width,
                                        int32_t height,
                                        lv_align_t align,
                                        int32_t x_offset,
                                        int32_t y_offset,
                                        const lv_font_t * font);

#define CONTENT_HEIGHT 420
#define BOTTOM_BAR_HEIGHT 60
#define DISPLAY_PANEL_HEIGHT 400 
#define PREVIEW_PANEL_WIDTH 520
#define RESULT_PANEL_WIDTH 244

#define CAMERA_CAPTURE_WIDTH 640
#define CAMERA_CAPTURE_HEIGHT 480
#define CAMERA_DISPLAY_WIDTH 512
#define CAMERA_DISPLAY_HEIGHT 384
#define CAMERA_FRAME_RATE 30
#define CAMERA_REFRESH_TIME 33
#define SNAPSHOT_BUFFER_SIZE ((size_t)CAMERA_CAPTURE_WIDTH * CAMERA_CAPTURE_HEIGHT * 3U / 2U)
#define RESULT_BUFFER_SIZE ((size_t)CAMERA_DISPLAY_WIDTH * CAMERA_DISPLAY_HEIGHT * 2U)

typedef enum {
    DISPLAY_MODE_PREVIEW,
    DISPLAY_MODE_FROZEN,
    DISPLAY_MODE_INFERENCING,
    DISPLAY_MODE_INFERENCE_RESULT
} display_mode_t;

static lv_obj_t * g_result_summary_label;
static lv_obj_t * g_inference_time_label;
static lv_obj_t * g_average_time_label;
static lv_obj_t * g_inference_button;
static lv_obj_t * g_direction_buttons[4];
static lv_obj_t * g_preview_cont;
static lv_obj_t * g_preview_label;
static camera_preview_t * g_camera_preview;
static lv_timer_t * g_camera_refresh_timer;
static camera_preview_state_t g_camera_state = CAMERA_PREVIEW_STATE_IDLE;
static lv_font_t * g_font_aw;
static lv_font_t * g_font_cn;
static lv_font_t * g_font_cn_small;
static lv_style_t g_back_style;
static bool g_visual_resources_ready;
static display_mode_t g_display_mode;
static yolo_inference_t * g_inference;
static uint8_t * g_snapshot_buffer;
static uint8_t * g_result_buffer;

/*************************************************************************************/

//舵机相关代码
typedef enum {
    SERVO_MOVE_NONE,
    SERVO_MOVE_UP,
    SERVO_MOVE_DOWN,
    SERVO_MOVE_LEFT,
    SERVO_MOVE_RIGHT
} servo_move_t;

static servo_move_t g_servo_move = SERVO_MOVE_NONE;
static lv_timer_t * g_servo_move_timer = NULL;

static int g_pan_angle = 80;
static int g_tilt_angle = 80;

/* 初次测试时使用保守范围，确认机械结构后再扩大 */
#define PAN_MIN_ANGLE  0 
#define PAN_MAX_ANGLE   180
#define TILT_MIN_ANGLE  0
#define TILT_MAX_ANGLE  180

#define SERVO_STEP_ANGLE  1
#define SERVO_STEP_TIME   30

static const servo_move_t g_action_up    = SERVO_MOVE_UP;
static const servo_move_t g_action_down  = SERVO_MOVE_DOWN;
static const servo_move_t g_action_left  = SERVO_MOVE_LEFT;
static const servo_move_t g_action_right = SERVO_MOVE_RIGHT;

/*************************************************************************************/



lv_ui_page_data_t lv_my_ui_page_pic_t = {
   .page_cont = NULL,
   .open = page_open,
   .close = page_close
};


static uint16_t page_open(void)
{
    const char * model_path;
    char inference_error[256];
    lv_obj_t * page_cont = lv_obj_create(lv_screen_active());
    lv_obj_set_size(page_cont, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(page_cont, 0, 0);
    lv_obj_set_style_border_width(page_cont, 0, 0);
    lv_obj_remove_flag(page_cont, LV_OBJ_FLAG_SCROLLABLE);

    init_visual_resources();

    /* 上方内容区：只使用 420 像素高度，给底部返回栏预留 60 像素。 */
    lv_obj_t * content_cont = lv_obj_create(page_cont);
    lv_obj_set_size(content_cont, lv_pct(100), CONTENT_HEIGHT);
    lv_obj_align(content_cont, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_pad_all(content_cont, 0, 0);
    lv_obj_set_style_border_width(content_cont, 0, 0);
    lv_obj_set_style_bg_opa(content_cont, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(content_cont, LV_OBJ_FLAG_SCROLLABLE);

    /* 左侧预览区：libcamera-vid 获取 Camera Module 3 画面，FFmpeg 转为 RGB565。 */
    g_preview_cont = lv_obj_create(content_cont);
    lv_obj_set_size(g_preview_cont, PREVIEW_PANEL_WIDTH, DISPLAY_PANEL_HEIGHT);
    lv_obj_align(g_preview_cont, LV_ALIGN_TOP_LEFT, 12, 12);
    lv_obj_set_style_pad_all(g_preview_cont, 0, 0);
    lv_obj_set_style_bg_color(g_preview_cont, lv_color_hex(0x202830), 0);
    lv_obj_set_style_bg_opa(g_preview_cont, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_preview_cont, lv_color_hex(0x6B7280), 0);
    lv_obj_set_style_border_width(g_preview_cont, 2, 0);
    lv_obj_set_style_radius(g_preview_cont, 12, 0);
    lv_obj_set_style_shadow_width(g_preview_cont, 0, 0);
    lv_obj_remove_flag(g_preview_cont, LV_OBJ_FLAG_SCROLLABLE);

    g_camera_preview = camera_preview_create(g_preview_cont,
                                             CAMERA_CAPTURE_WIDTH,
                                             CAMERA_CAPTURE_HEIGHT,
                                             CAMERA_DISPLAY_WIDTH,
                                             CAMERA_DISPLAY_HEIGHT,
                                             CAMERA_FRAME_RATE);

    g_preview_label = lv_label_create(g_preview_cont);
    lv_obj_set_style_text_font(g_preview_label, g_font_cn, 0);
    lv_obj_set_style_text_color(g_preview_label, lv_color_hex(0xD1D5DB), 0);
    lv_obj_set_style_text_align(g_preview_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(g_preview_label, "正在连接摄像头...");
    lv_obj_align(g_preview_label, LV_ALIGN_CENTER, 0, -55);
    g_display_mode = DISPLAY_MODE_PREVIEW;
    g_camera_state = CAMERA_PREVIEW_STATE_IDLE;

    /* 四个半透明方向按钮。 */
    lv_obj_t * btn_up = create_overlay_button(g_preview_cont, LV_SYMBOL_UP,
                                               52, 52, LV_ALIGN_BOTTOM_LEFT, 78, -126, g_font_aw);
    lv_obj_add_event_cb(btn_up, direction_button_event_handler, LV_EVENT_ALL, (void *)&g_action_up);

    lv_obj_t * btn_left = create_overlay_button(g_preview_cont, LV_SYMBOL_LEFT,
                                                 52, 52, LV_ALIGN_BOTTOM_LEFT, 22, -70, g_font_aw);
    lv_obj_add_event_cb(btn_left, direction_button_event_handler, LV_EVENT_ALL, (void *)&g_action_left);

    lv_obj_t * btn_right = create_overlay_button(g_preview_cont, LV_SYMBOL_RIGHT,
                                                  52, 52, LV_ALIGN_BOTTOM_LEFT, 134, -70, g_font_aw);
    lv_obj_add_event_cb(btn_right, direction_button_event_handler, LV_EVENT_ALL, (void *)&g_action_right);

    lv_obj_t * btn_down = create_overlay_button(g_preview_cont, LV_SYMBOL_DOWN,
                                                 52, 52, LV_ALIGN_BOTTOM_LEFT, 78, -14, g_font_aw);
    lv_obj_add_event_cb(btn_down, direction_button_event_handler, LV_EVENT_ALL, (void *)&g_action_down);
    g_direction_buttons[0] = btn_up;
    g_direction_buttons[1] = btn_left;
    g_direction_buttons[2] = btn_right;
    g_direction_buttons[3] = btn_down;

    /* 推理按钮上移，下面为后续性能测试预留入口。 */
    g_inference_button = create_overlay_button(g_preview_cont, "推理/恢复",
                                                150, 50, LV_ALIGN_BOTTOM_RIGHT, -22, -84, g_font_cn);
    lv_obj_set_style_radius(g_inference_button, 14, 0);
    lv_obj_add_event_cb(g_inference_button, inference_toggle_event_handler, LV_EVENT_CLICKED, NULL);

    lv_obj_t * performance_btn = create_overlay_button(g_preview_cont, "性能测试",
                                                        150, 50, LV_ALIGN_BOTTOM_RIGHT, -22, -22, g_font_cn);
    lv_obj_set_style_radius(performance_btn, 14, 0);
    /* 指标和测试流程尚未确定，本轮只提供明确的禁用占位入口。 */
    lv_obj_add_state(performance_btn, LV_STATE_DISABLED);
    lv_obj_set_style_opa(performance_btn, LV_OPA_60, LV_STATE_DISABLED);

    /* 右侧推理结果区：显示各类别数量和单次推理耗时。 */
    lv_obj_t * result_cont = lv_obj_create(content_cont);
    lv_obj_set_size(result_cont, RESULT_PANEL_WIDTH, DISPLAY_PANEL_HEIGHT);
    lv_obj_align(result_cont, LV_ALIGN_TOP_RIGHT, -12, 12);
    lv_obj_set_style_pad_all(result_cont, 0, 0);
    lv_obj_set_style_bg_color(result_cont, lv_color_hex(0x202830), 0);
    lv_obj_set_style_bg_opa(result_cont, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(result_cont, lv_color_hex(0x6B7280), 0);
    lv_obj_set_style_border_width(result_cont, 2, 0);
    lv_obj_set_style_radius(result_cont, 12, 0);
    lv_obj_set_style_shadow_width(result_cont, 0, 0);
    lv_obj_remove_flag(result_cont, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * result_title = lv_label_create(result_cont);
    lv_obj_set_style_text_font(result_title, g_font_cn, 0);
    lv_obj_set_style_text_color(result_title, lv_color_hex(0xF9FAFB), 0);
    lv_label_set_text(result_title, "推理结果");
    lv_obj_align(result_title, LV_ALIGN_TOP_MID, 0, 34);

    g_result_summary_label = lv_label_create(result_cont);
    lv_obj_set_width(g_result_summary_label, 200);
    lv_obj_set_style_text_font(g_result_summary_label, g_font_cn, 0);
    lv_obj_set_style_text_color(g_result_summary_label, lv_color_hex(0xD1D5DB), 0);
    lv_obj_set_style_text_align(g_result_summary_label, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_line_space(g_result_summary_label, 12, 0);

    g_inference_time_label = lv_label_create(result_cont);
    lv_obj_set_size(g_inference_time_label, 214, 30);
    lv_label_set_long_mode(g_inference_time_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(g_inference_time_label, g_font_cn, 0);
    lv_obj_set_style_text_color(g_inference_time_label, lv_color_hex(0xD1D5DB), 0);
    lv_obj_align(g_inference_time_label, LV_ALIGN_TOP_LEFT, 16, 310);

    g_average_time_label = lv_label_create(result_cont);
    lv_obj_set_size(g_average_time_label, 214, 30);
    lv_label_set_long_mode(g_average_time_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(g_average_time_label, g_font_cn_small, 0);
    lv_obj_set_style_text_color(g_average_time_label, lv_color_hex(0xD1D5DB), 0);
    lv_obj_align(g_average_time_label, LV_ALIGN_TOP_LEFT, 16, 350);
    update_result_labels(NULL);

    /* 按实际文字高度平分标题与单次耗时之间的剩余空间。 */
    lv_obj_update_layout(result_cont);
    const int32_t summary_top = lv_obj_get_y2(result_title);
    const int32_t summary_bottom = lv_obj_get_y(g_inference_time_label);
    const int32_t summary_height = lv_obj_get_height(g_result_summary_label);
    const int32_t summary_gap = LV_MAX(0, (summary_bottom - summary_top - summary_height) / 2);
    lv_obj_align(g_result_summary_label, LV_ALIGN_TOP_LEFT, 22, summary_top + summary_gap);

    /* 独立底栏，返回按钮不占用上方内容区。 */
    lv_obj_t * bottom_bar = lv_obj_create(page_cont);
    lv_obj_set_size(bottom_bar, lv_pct(100), BOTTOM_BAR_HEIGHT);
    lv_obj_align(bottom_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_pad_all(bottom_bar, 0, 0);
    lv_obj_set_style_border_width(bottom_bar, 0, 0);
    lv_obj_set_style_bg_opa(bottom_bar, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(bottom_bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * back_label = lv_label_create(bottom_bar);
    lv_obj_add_flag(back_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(back_label, &g_back_style, 0);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_align(back_label, LV_ALIGN_CENTER, 0, -8);
    lv_obj_add_event_cb(back_label, page_close_event_handler, LV_EVENT_CLICKED, NULL);
    
        
    lv_my_ui_page_pic_t.page_cont = page_cont;

	g_servo_move = SERVO_MOVE_NONE;

	g_servo_move_timer = lv_timer_create(servo_move_timer_cb,
                                     SERVO_STEP_TIME,
                                     NULL);
	lv_timer_pause(g_servo_move_timer);

    g_snapshot_buffer = malloc(SNAPSHOT_BUFFER_SIZE);
    g_result_buffer = malloc(RESULT_BUFFER_SIZE);
    model_path = getenv("YOLO_MODEL_PATH");
    if(model_path == NULL || model_path[0] == '\0') {
        model_path = "models/best.onnx";
    }
    if(g_camera_preview != NULL && g_snapshot_buffer != NULL && g_result_buffer != NULL) {
        g_inference = yolo_inference_create(model_path,
                                             CAMERA_DISPLAY_WIDTH,
                                             CAMERA_DISPLAY_HEIGHT,
                                             inference_error,
                                             sizeof(inference_error));
        if(g_inference == NULL) {
            LV_LOG_ERROR("inference initialization: %s", inference_error);
        }
    }
    if(g_inference == NULL) {
        lv_obj_add_state(g_inference_button, LV_STATE_DISABLED);
        LV_LOG_ERROR("single inference unavailable: worker or frame buffer initialization failed");
    }

    if(g_camera_preview != NULL) {
        camera_preview_start(g_camera_preview);
        g_camera_refresh_timer = lv_timer_create(camera_refresh_timer_cb,
                                                 CAMERA_REFRESH_TIME,
                                                 NULL);
    }
    else {
        lv_label_set_text(g_preview_label, "摄像头预览初始化失败");
    }

    return 0;
}

static void init_visual_resources(void)
{
    if(g_visual_resources_ready) {
        return;
    }

    g_font_aw = lv_freetype_font_create("A:/home/wuyue/Desktop/lvgl_v9_demo/FontAwesome5.woff",
        LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
        40,
        LV_FREETYPE_FONT_STYLE_NORMAL);

    g_font_cn = lv_freetype_font_create("A:/home/wuyue/Desktop/lvgl_v9_demo/apple_black.ttf",
        LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
        20,
        LV_FREETYPE_FONT_STYLE_NORMAL);

    g_font_cn_small = lv_freetype_font_create("A:/home/wuyue/Desktop/lvgl_v9_demo/apple_black.ttf",
        LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
        18,
        LV_FREETYPE_FONT_STYLE_NORMAL);
    if(g_font_cn_small == NULL) {
        g_font_cn_small = g_font_cn;
    }

    lv_style_init(&g_back_style);
    lv_style_set_text_font(&g_back_style, g_font_aw);
    g_visual_resources_ready = true;
}

static lv_obj_t * create_overlay_button(lv_obj_t * parent,
                                        const char * text,
                                        int32_t width,
                                        int32_t height,
                                        lv_align_t align,
                                        int32_t x_offset,
                                        int32_t y_offset,
                                        const lv_font_t * font)
{
    lv_obj_t * btn = lv_button_create(parent);
    lv_obj_set_size(btn, width, height);
    lv_obj_align(btn, align, x_offset, y_offset);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x111827), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_50, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(btn, LV_OPA_70, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x2563EB), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_80, LV_STATE_PRESSED);

    lv_obj_t * label = lv_label_create(btn);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(label, text);
    lv_obj_center(label);

    return btn;
}

static void camera_refresh_timer_cb(lv_timer_t * timer)
{
    camera_preview_state_t state;

    LV_UNUSED(timer);

    if(g_camera_preview == NULL || g_preview_label == NULL) {
        return;
    }

    if(g_display_mode == DISPLAY_MODE_INFERENCING) {
        poll_inference_result();
        return;
    }
    if(g_display_mode != DISPLAY_MODE_PREVIEW) {
        return;
    }

    camera_preview_refresh(g_camera_preview);
    state = camera_preview_get_state(g_camera_preview);

    if(state != g_camera_state) {
        if(state == CAMERA_PREVIEW_STATE_STREAMING) {
            lv_obj_add_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            LV_LOG_USER("Camera Module 3 preview started");
        }
        else if(state == CAMERA_PREVIEW_STATE_CONNECTING) {
            lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(g_preview_label, "正在连接摄像头...");
        }
        else if(state == CAMERA_PREVIEW_STATE_ERROR) {
            char error_text[160];
            lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(g_preview_label,
                              "摄像头启动失败\n请检查 Camera Module 3");
            camera_preview_get_error(g_camera_preview,
                                     error_text,
                                     sizeof(error_text));
            LV_LOG_ERROR("camera preview: %s", error_text);
        }
        g_camera_state = state;
    }
}

static void servo_move_timer_cb(lv_timer_t * timer)
{
    int next_angle;

    switch(g_servo_move) {
        case SERVO_MOVE_LEFT:
            next_angle = g_pan_angle - SERVO_STEP_ANGLE;

            if(next_angle < PAN_MIN_ANGLE) {
                next_angle = PAN_MIN_ANGLE;
            }

            if(next_angle == g_pan_angle) {
                g_servo_move = SERVO_MOVE_NONE;
                lv_timer_pause(timer);
                return;
            }

            if(servo_set_angle(SERVO_PAN, next_angle) == 0) {
                g_pan_angle = next_angle;
            }
            break;

        case SERVO_MOVE_RIGHT:
            next_angle = g_pan_angle + SERVO_STEP_ANGLE;

            if(next_angle > PAN_MAX_ANGLE) {
                next_angle = PAN_MAX_ANGLE;
            }

            if(next_angle == g_pan_angle) {
                g_servo_move = SERVO_MOVE_NONE;
                lv_timer_pause(timer);
                return;
            }

            if(servo_set_angle(SERVO_PAN, next_angle) == 0) {
                g_pan_angle = next_angle;
            }
            break;

        case SERVO_MOVE_UP:
            /* The tilt servo is mounted in reverse: a smaller angle points up. */
            next_angle = g_tilt_angle - SERVO_STEP_ANGLE;

            if(next_angle < TILT_MIN_ANGLE) {
                next_angle = TILT_MIN_ANGLE;
            }

            if(next_angle == g_tilt_angle) {
                g_servo_move = SERVO_MOVE_NONE;
                lv_timer_pause(timer);
                return;
            }

            if(servo_set_angle(SERVO_TILT, next_angle) == 0) {
                g_tilt_angle = next_angle;
            }
            break;

        case SERVO_MOVE_DOWN:
            next_angle = g_tilt_angle + SERVO_STEP_ANGLE;

            if(next_angle > TILT_MAX_ANGLE) {
                next_angle = TILT_MAX_ANGLE;
            }

            if(next_angle == g_tilt_angle) {
                g_servo_move = SERVO_MOVE_NONE;
                lv_timer_pause(timer);
                return;
            }

            if(servo_set_angle(SERVO_TILT, next_angle) == 0) {
                g_tilt_angle = next_angle;
            }
            break;

        default:
            lv_timer_pause(timer);
            break;
    }
}

static void direction_button_event_handler(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    const servo_move_t * action = lv_event_get_user_data(e);

    if(action == NULL || g_servo_move_timer == NULL ||
       g_display_mode == DISPLAY_MODE_INFERENCING) {
        return;
    }

    if(code == LV_EVENT_PRESSED) {
        g_servo_move = *action;
        lv_timer_resume(g_servo_move_timer);
    }
    else if(code == LV_EVENT_RELEASED ||
            code == LV_EVENT_PRESS_LOST) {
        g_servo_move = SERVO_MOVE_NONE;
        lv_timer_pause(g_servo_move_timer);
    }
}

static void update_result_labels(const yolo_inference_result_t * result)
{
    char text[256];
    const uint32_t empty_counts[YOLO_CLASS_COUNT] = {0};
    const uint32_t * counts = result != NULL ? result->class_counts : empty_counts;

    snprintf(text, sizeof(text),
             "早疫病：%u\n健康：%u\n晚疫病：%u\n潜叶虫损伤：%u\n叶霉病：%u",
             (unsigned)counts[0], (unsigned)counts[1], (unsigned)counts[2],
             (unsigned)counts[3], (unsigned)counts[4]);
    lv_label_set_text(g_result_summary_label, text);

    if(result != NULL) {
        snprintf(text, sizeof(text), "推理时间：%.1f ms", result->inference_ms);
        lv_label_set_text(g_inference_time_label, text);
    }
    else {
        lv_label_set_text(g_inference_time_label, "推理时间：-- ms");
    }
    lv_label_set_text(g_average_time_label, "平均推理时间：-- ms");
}

static void set_inference_busy(bool busy)
{
    unsigned i;

    g_servo_move = SERVO_MOVE_NONE;
    if(g_servo_move_timer != NULL) lv_timer_pause(g_servo_move_timer);

    if(g_inference_button != NULL) {
        if(busy) lv_obj_add_state(g_inference_button, LV_STATE_DISABLED);
        else lv_obj_remove_state(g_inference_button, LV_STATE_DISABLED);
        lv_label_set_text(lv_obj_get_child(g_inference_button, 0),
                          busy ? "推理中..." : "推理/恢复");
    }
    for(i = 0; i < 4; ++i) {
        if(g_direction_buttons[i] == NULL) continue;
        if(busy) lv_obj_add_state(g_direction_buttons[i], LV_STATE_DISABLED);
        else lv_obj_remove_state(g_direction_buttons[i], LV_STATE_DISABLED);
    }
}

static void poll_inference_result(void)
{
    const yolo_inference_state_t state = yolo_inference_get_state(g_inference);

    if(state == YOLO_INFERENCE_RESULT_READY) {
        yolo_inference_result_t result;
        if(yolo_inference_take_result(g_inference, &result,
                                      g_result_buffer, RESULT_BUFFER_SIZE) &&
           camera_preview_show_rgb565(g_camera_preview,
                                       g_result_buffer, RESULT_BUFFER_SIZE)) {
            update_result_labels(&result);
            lv_obj_add_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            g_display_mode = DISPLAY_MODE_INFERENCE_RESULT;
            set_inference_busy(false);
            LV_LOG_USER("single inference completed: %.1f ms", result.inference_ms);
            return;
        }
        LV_LOG_ERROR("cannot display inference result");
    }
    else if(state == YOLO_INFERENCE_ERROR) {
        char error[256];
        yolo_inference_get_error(g_inference, error, sizeof(error));
        LV_LOG_ERROR("single inference: %s", error);
    }
    else {
        return;
    }

    g_display_mode = DISPLAY_MODE_FROZEN;
    update_result_labels(NULL);
    lv_label_set_text(g_preview_label, "推理失败\n请查看终端错误，点击恢复");
    lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
    set_inference_busy(false);
}

static void inference_toggle_event_handler(lv_event_t * e)
{
    camera_preview_state_t state;

    LV_UNUSED(e);

    if(g_display_mode == DISPLAY_MODE_PREVIEW) {
        if(g_camera_preview == NULL || g_inference == NULL ||
           g_snapshot_buffer == NULL || g_result_buffer == NULL) {
            return;
        }

        state = camera_preview_get_state(g_camera_preview);
        if(state != CAMERA_PREVIEW_STATE_STREAMING) {
            LV_LOG_WARN("camera preview is not ready for inference");
            return;
        }

        /* The raw snapshot and the frozen preview belong to the same complete
         * captured frame. Inference never reads the smaller RGB565 preview. */
        set_inference_busy(true);
        camera_preview_stop(g_camera_preview);
        camera_preview_refresh(g_camera_preview);
        g_display_mode = DISPLAY_MODE_FROZEN;
        update_result_labels(NULL);

        if(!camera_preview_copy_yuv420(g_camera_preview,
                                       g_snapshot_buffer, SNAPSHOT_BUFFER_SIZE) ||
           !yolo_inference_submit_yuv420(g_inference, g_snapshot_buffer,
                                         CAMERA_CAPTURE_WIDTH, CAMERA_CAPTURE_HEIGHT,
                                         SNAPSHOT_BUFFER_SIZE)) {
            char error[256];
            yolo_inference_get_error(g_inference, error, sizeof(error));
            LV_LOG_ERROR("cannot submit captured frame: %s", error);
            lv_label_set_text(g_preview_label, "图像提交失败\n请点击恢复后重试");
            lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            set_inference_busy(false);
            return;
        }

        g_display_mode = DISPLAY_MODE_INFERENCING;
        lv_label_set_text(g_inference_time_label, "推理时间：计算中");
        lv_label_set_text(g_preview_label, "正在推理...");
        lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
        /* Keep this LVGL timer running: it now polls the background worker. */
        LV_LOG_USER("submitted last 640x480 YUV420 frame for single inference");
    }
    else if(g_display_mode == DISPLAY_MODE_FROZEN ||
            g_display_mode == DISPLAY_MODE_INFERENCE_RESULT) {
        if(g_camera_preview == NULL) {
            return;
        }

        if(camera_preview_start(g_camera_preview) != 0) {
            lv_label_set_text(g_preview_label, "摄像头恢复失败\n请点击重试");
            lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);
            LV_LOG_ERROR("failed to restart camera preview");
            return;
        }

        g_display_mode = DISPLAY_MODE_PREVIEW;
        g_camera_state = CAMERA_PREVIEW_STATE_IDLE;
        update_result_labels(NULL);
        lv_label_set_text(g_preview_label, "正在连接摄像头...");
        lv_obj_remove_flag(g_preview_label, LV_OBJ_FLAG_HIDDEN);

        if(g_camera_refresh_timer != NULL) {
            lv_timer_resume(g_camera_refresh_timer);
        }

        LV_LOG_USER("camera preview restarted");
    }
}

void page_pic_shutdown(void)
{
   unsigned i;

   g_display_mode = DISPLAY_MODE_PREVIEW;
   g_servo_move = SERVO_MOVE_NONE;
   g_camera_state = CAMERA_PREVIEW_STATE_IDLE;
   if(g_camera_refresh_timer != NULL) {
    lv_timer_delete(g_camera_refresh_timer);
    g_camera_refresh_timer = NULL;
   }
   /* No worker ever touches LVGL. Join it before releasing frame buffers. */
   yolo_inference_destroy(g_inference);
   g_inference = NULL;
   if(g_camera_preview != NULL) {
    camera_preview_destroy(g_camera_preview);
    g_camera_preview = NULL;
   }
   if(g_servo_move_timer != NULL) {
    lv_timer_delete(g_servo_move_timer);
    g_servo_move_timer = NULL;
   }
   free(g_snapshot_buffer);
   free(g_result_buffer);
   g_snapshot_buffer = NULL;
   g_result_buffer = NULL;
   g_result_summary_label = NULL;
   g_inference_time_label = NULL;
   g_average_time_label = NULL;
   g_inference_button = NULL;
   for(i = 0; i < 4; ++i) g_direction_buttons[i] = NULL;
   g_preview_cont = NULL;
   g_preview_label = NULL;
}

static uint16_t page_close(void)
{
   lv_obj_t * page_cont = lv_my_ui_page_pic_t.page_cont;
   lv_my_ui_page_pic_t.page_cont = NULL;
   page_pic_shutdown();
   if(page_cont != NULL) lv_obj_delete(page_cont);
   my_ui_main_go_back_handle();
   return 0;
}

static void page_close_event_handler(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    

    if(code == LV_EVENT_CLICKED) {
        page_close();
    }
}

 #endif
