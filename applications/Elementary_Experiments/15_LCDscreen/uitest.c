#include "lvgl.h"

static lv_obj_t * btn;
static int btn_moved = 0; // 标记按钮是否已上移
static const int btn_offset = -50; // 上移距离
static lv_coord_t original_x, original_y; // 保存原始位置

static void btn_cb(lv_event_t * e)
{
    lv_obj_t * btn = lv_event_get_target(e);
    
    if (!btn_moved) {
        // 上移按钮
        lv_obj_set_y(btn, lv_obj_get_y(btn) + btn_offset);
        btn_moved = 1;
    } else {
        // 恢复原位
        lv_obj_set_pos(btn, original_x, original_y);
        btn_moved = 0;
    }
}

void example_lvgl_demo_ui(void)
{
    lv_obj_t *scr = lv_scr_act();

    // 创建按钮
    btn = lv_btn_create(scr);
    lv_obj_set_size(btn, 100, 50); // 设置按钮大小
    lv_obj_t * lbl = lv_label_create(btn);
    lv_label_set_text_static(lbl, LV_SYMBOL_REFRESH" MOVE");
    lv_obj_center(lbl); // 居中标签
    
    // 设置初始位置并保存
    lv_obj_align(btn, LV_ALIGN_CENTER, 0, 0);
    original_x = lv_obj_get_x(btn);
    original_y = lv_obj_get_y(btn);
    
    // 绑定按钮事件
    lv_obj_add_event_cb(btn, btn_cb, LV_EVENT_CLICKED, NULL);
    
    // 添加说明文本
    lv_obj_t * hint = lv_label_create(scr);
    lv_label_set_text(hint, "Click button to move up/down");
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 20);
}