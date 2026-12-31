/**
 * @file lcd_test.hpp
 * @brief LCD 显示测试任务：DmLcd 五向键状态文字页 / 静态画面 + 计数刷新
 *
 * @details 默认在 `app_main.cpp` 里创建；依赖 `board_cfg.hpp` 里的 `lcd`（ICBSP 的 DmLcd，
 *          DM-MC02 ST7789 240×280 + 五向键 ADC，当前初始化为横屏 280×240 / 逆时针 90°）与调试串口
 *          `print_uart`。任务一开始在调度器上下文里调 `lcd.init()`（避免 board_init 阶段
 *          HAL tick 被 BASEPRI 挡住、SPI 超时失效），并同时配置/校准 PA5/ADC1_INP19。
 *
 * @note 当前测试（`k_enable_adc_raw_test = true`）：每 100 ms 调 `lcd.update_key()` 采集五向键
 *       （PA5 / ADC1_INP19，12-bit，16 次平均、连续 2 次一致去抖），测试任务自己用 `DmLcd` 的
 *       绘图接口画一个简单文字页（RAW / MIN / MAX + KEY 名称）；设备类本身只提供显示与按键状态，
 *       不含页面、箭头或测速逻辑。四种显示方向由实例化 `Config::rotation` 或 `set_rotation()` 选择。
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
