/**
 * Quiddre Camera OS - LVGL 9 配置
 * 只覆盖本项目用到的选项，其余走 LVGL 内部默认值。
 */
#ifndef LV_CONF_H
#define LV_CONF_H

/* 颜色与刷新 */
#define LV_COLOR_DEPTH          32
#define LV_DEF_REFR_PERIOD      16
#define LV_DPI_DEF              130

/* 单线程：所有 LVGL 调用只在 UI 线程做 */
#define LV_USE_OS               LV_OS_NONE

/* 标准库 */
#define LV_USE_STDLIB_MALLOC    LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING    LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF   LV_STDLIB_CLIB

/* 断言与日志 */
#define LV_USE_LOG              0
#define LV_USE_ASSERT_NULL      1
#define LV_USE_ASSERT_MALLOC    1

/* 内置字体（英文/数字兜底） */
#define LV_FONT_MONTSERRAT_16   1
#define LV_FONT_MONTSERRAT_20   1
#define LV_FONT_MONTSERRAT_24   1
#define LV_FONT_DEFAULT         &lv_font_montserrat_20

/* 中文字体：运行时从系统 ttf/ttc 加载，加载失败自动退回英文界面 */
#define LV_USE_FREETYPE         1

#endif /* LV_CONF_H */
