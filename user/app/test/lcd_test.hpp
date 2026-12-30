/**
 * @file lcd_test.hpp
 * @brief LCD 显示测试任务：静态画面 + 计数刷新
 *
 * @details 默认在 `app_main.cpp` 里创建；依赖 `board_cfg.hpp` 里的 `lcd`（挂在 SPI1 上的
 *          ST7789 240×280 SPI LCD）与调试串口 `print_uart`。任务一开始在调度器上下文里调
 *          `lcd.init()`（避免 board_init 阶段 HAL tick 被 BASEPRI 挡住、SPI 超时失效）。
 *
 * @note 用于确认 LCD 引脚、SPI1 配置与 ST7789 初始化序列是否正确：
 *       上电后应看到蓝底标题栏、三行文本、六色色条、矩形 / 圆 / 斜线，以及每 500 ms 递增的计数器。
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
