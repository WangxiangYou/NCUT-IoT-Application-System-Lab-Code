/*
* Copyright 2025 NXP
* NXP Proprietary. This software is owned or controlled by NXP and may only be used strictly in
* accordance with the applicable license terms. By expressly accepting such terms or by downloading, installing,
* activating and/or otherwise using the software, you are agreeing that you have read, and that you agree to
* comply with and are bound by, such license terms.  If you do not agree to be bound by the applicable license
* terms, then you may not retain, install, activate or otherwise use the software.
*/

#include "lvgl.h"
#include <stdio.h>
#include "gui_guider.h"
#include "events_init.h"
#include "widgets_init.h"
#include "custom.h"



void setup_scr_homescreen(lv_ui *ui)
{
    //Write codes homescreen
    ui->homescreen = lv_obj_create(NULL);
    lv_obj_set_size(ui->homescreen, 240, 320);
    lv_obj_set_scrollbar_mode(ui->homescreen, LV_SCROLLBAR_MODE_OFF);

    //Write style for homescreen, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen, 0, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_cont_1
    ui->homescreen_cont_1 = lv_obj_create(ui->homescreen);
    lv_obj_set_pos(ui->homescreen_cont_1, 0, 0);
    lv_obj_set_size(ui->homescreen_cont_1, 240, 320);
    lv_obj_set_scrollbar_mode(ui->homescreen_cont_1, LV_SCROLLBAR_MODE_OFF);

    //Write style for homescreen_cont_1, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_border_width(ui->homescreen_cont_1, 2, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(ui->homescreen_cont_1, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(ui->homescreen_cont_1, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_side(ui->homescreen_cont_1, LV_BORDER_SIDE_FULL, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(ui->homescreen_cont_1, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_cont_1, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_cont_1, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_bottom(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_left(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_right(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_cont_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_Proximity_light
    ui->homescreen_Proximity_light = lv_btn_create(ui->homescreen);
    ui->homescreen_Proximity_light_label = lv_label_create(ui->homescreen_Proximity_light);
    lv_label_set_text(ui->homescreen_Proximity_light_label, "接近与光");
    lv_label_set_long_mode(ui->homescreen_Proximity_light_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_Proximity_light_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_Proximity_light, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_Proximity_light_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_Proximity_light, 10, 135);
    lv_obj_set_size(ui->homescreen_Proximity_light, 100, 50);

    //Write style for homescreen_Proximity_light, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_Proximity_light, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_Proximity_light, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_Proximity_light, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_Proximity_light, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_Proximity_light, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_Proximity_light, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_Proximity_light, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_Proximity_light, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_Proximity_light, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_Proximity_light, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_humiture
    ui->homescreen_humiture = lv_btn_create(ui->homescreen);
    ui->homescreen_humiture_label = lv_label_create(ui->homescreen_humiture);
    lv_label_set_text(ui->homescreen_humiture_label, "温湿度");
    lv_label_set_long_mode(ui->homescreen_humiture_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_humiture_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_humiture, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_humiture_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_humiture, 10, 35);
    lv_obj_set_size(ui->homescreen_humiture, 100, 50);

    //Write style for homescreen_humiture, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_humiture, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_humiture, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_humiture, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_humiture, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_humiture, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_humiture, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_humiture, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_humiture, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_humiture, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_humiture, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_six_axes
    ui->homescreen_six_axes = lv_btn_create(ui->homescreen);
    ui->homescreen_six_axes_label = lv_label_create(ui->homescreen_six_axes);
    lv_label_set_text(ui->homescreen_six_axes_label, "六轴");
    lv_label_set_long_mode(ui->homescreen_six_axes_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_six_axes_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_six_axes, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_six_axes_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_six_axes, 10, 235);
    lv_obj_set_size(ui->homescreen_six_axes, 100, 50);

    //Write style for homescreen_six_axes, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_six_axes, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_six_axes, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_six_axes, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_six_axes, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_six_axes, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_six_axes, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_six_axes, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_six_axes, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_six_axes, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_six_axes, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_infrared
    ui->homescreen_infrared = lv_btn_create(ui->homescreen);
    ui->homescreen_infrared_label = lv_label_create(ui->homescreen_infrared);
    lv_label_set_text(ui->homescreen_infrared_label, "红外");
    lv_label_set_long_mode(ui->homescreen_infrared_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_infrared_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_infrared, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_infrared_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_infrared, 130, 235);
    lv_obj_set_size(ui->homescreen_infrared, 100, 50);

    //Write style for homescreen_infrared, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_infrared, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_infrared, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_infrared, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_infrared, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_infrared, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_infrared, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_infrared, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_infrared, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_infrared, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_infrared, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_photoresistance
    ui->homescreen_photoresistance = lv_btn_create(ui->homescreen);
    ui->homescreen_photoresistance_label = lv_label_create(ui->homescreen_photoresistance);
    lv_label_set_text(ui->homescreen_photoresistance_label, "光敏");
    lv_label_set_long_mode(ui->homescreen_photoresistance_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_photoresistance_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_photoresistance, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_photoresistance_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_photoresistance, 130, 135);
    lv_obj_set_size(ui->homescreen_photoresistance, 100, 50);

    //Write style for homescreen_photoresistance, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_photoresistance, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_photoresistance, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_photoresistance, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_photoresistance, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_photoresistance, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_photoresistance, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_photoresistance, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_photoresistance, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_photoresistance, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_photoresistance, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_temp
    ui->homescreen_temp = lv_btn_create(ui->homescreen);
    ui->homescreen_temp_label = lv_label_create(ui->homescreen_temp);
    lv_label_set_text(ui->homescreen_temp_label, "温敏");
    lv_label_set_long_mode(ui->homescreen_temp_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui->homescreen_temp_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_pad_all(ui->homescreen_temp, 0, LV_STATE_DEFAULT);
    lv_obj_set_width(ui->homescreen_temp_label, LV_PCT(100));
    lv_obj_set_pos(ui->homescreen_temp, 130, 35);
    lv_obj_set_size(ui->homescreen_temp, 100, 50);

    //Write style for homescreen_temp, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_bg_opa(ui->homescreen_temp, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui->homescreen_temp, lv_color_hex(0x2195f6), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ui->homescreen_temp, LV_GRAD_DIR_NONE, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(ui->homescreen_temp, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_temp, 5, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_temp, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_temp, lv_color_hex(0xffffff), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_temp, &lv_font_SourceHanSerifSC_Regular_16, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_temp, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_temp, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);

    //Write codes homescreen_label_1
    ui->homescreen_label_1 = lv_label_create(ui->homescreen);
    lv_label_set_text(ui->homescreen_label_1, "主界面");
    lv_label_set_long_mode(ui->homescreen_label_1, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(ui->homescreen_label_1, 70, 10);
    lv_obj_set_size(ui->homescreen_label_1, 100, 20);

    //Write style for homescreen_label_1, Part: LV_PART_MAIN, State: LV_STATE_DEFAULT.
    lv_obj_set_style_border_width(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_radius(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(ui->homescreen_label_1, lv_color_hex(0x000000), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(ui->homescreen_label_1, &lv_font_SourceHanSerifSC_Regular_21, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(ui->homescreen_label_1, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_letter_space(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_line_space(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui->homescreen_label_1, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_right(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_bottom(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_pad_left(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(ui->homescreen_label_1, 0, LV_PART_MAIN|LV_STATE_DEFAULT);

    //The custom code of homescreen.


    //Update current screen layout.
    lv_obj_update_layout(ui->homescreen);

    //Init events for screen.
    events_init_homescreen(ui);
}
