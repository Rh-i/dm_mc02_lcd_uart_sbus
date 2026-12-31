/**
 * @file lcd_test.hpp
 * @brief LCD 显示测试任务：静态画面 + 计数刷新
 *
 * @details 默认在 `app_main.cpp` 里创建；依赖 `board_cfg.hpp` 里的 `lcd`（挂在 SPI1 上的
 *          ST7789 240×280 面板，当前为横屏 280×240 / 画面相对竖屏逆时针 90°）与调试串口
 *          `print_uart`。任务一开始在调度器上下文里调 `lcd.init()`（避免 board_init 阶段
 *          HAL tick 被 BASEPRI 挡住、SPI 超时失效）。
 *
 * @note 当前测试（`k_enable_adc_raw_test = true`）：显示 LCD 五向键的手绘箭头方向识别与 ADC 原始值
 *       —— PA5 / ADC1_INP19（12-bit），16 次平均、每 100 ms 刷新：
 *       左侧手绘上/下/左/右四箭头 + 中心圆点（按下时点亮，组合键同时点亮两个箭头），
 *       右侧显示 UP/DOWN/LEFT/RIGHT/CENTER 或 UP+RIGHT / UP+LEFT / DOWN+RIGHT / DOWN+LEFT
 *       以及 RAW / MIN / MAX；按实测阈值分类，连续 2 次一致才更新。
 *       CubeMX 需配置 ADC1 通道 IN19 单端 12-bit；没生成 `adc.h` 时屏幕显示 N/A。
 *       关闭该开关后回到原 LCD 测试：静态画面（蓝底标题栏、三行文本、六色色条、矩形 / 圆 / 斜线、
 *       每 500 ms 计数器）；`k_enable_refresh_bench = true` 时追加 R/G/B 页面、局部刷新与纯色流 FPS/CPU 统计。
 */

#ifndef __LCD_TEST_HPP__
#define __LCD_TEST_HPP__


/* ==================== 任务入口 ==================== */

/**
 * @brief LCD 测试任务：绘制静态画面并刷新计数器
 * @param argument 未使用（NULL）
 */
void lcd_test_task(void *argument);

/* ==================== */

#endif // __LCD_TEST_HPP__
