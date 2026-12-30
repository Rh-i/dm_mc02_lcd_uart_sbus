#include "test/lcd_test.hpp"

#include "board_cfg.hpp"             // lcd / print_uart
#include "module/lcd.hpp"            // Lcd 定义
#include "service/system/system.hpp" // sys_state

#include "FreeRTOS.h" // IWYU pragma: keep
#include "task.h"


/* ==================== 画面布局 ==================== */

static constexpr uint16_t k_title_h      = 44U;  ///< 顶栏高度
static constexpr uint16_t k_bar_y        = 132U; ///< 色条 y
static constexpr uint16_t k_bar_w        = 32U;  ///< 色条宽 / 高
static constexpr uint16_t k_bar_step     = 38U;  ///< 色条间距（含间隙）
static constexpr uint16_t k_counter_y    = 236U; ///< 计数器 y
static constexpr uint16_t k_counter_x    = 64U;  ///< 计数器 x（"cnt:" 之后）


/* ==================== 绘制 ==================== */

/**
 * @brief 绘制固定内容：背景、顶栏、文本、色条、基本图形与计数器标题
 */
static void lcd_draw_static(void)
{
  lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, Lcd::BLACK);

  // 顶栏
  lcd.fill(0U, 0U, Lcd::WIDTH, k_title_h, Lcd::BLUE);
  lcd.show_string(8U, 10U, "DM-MC02 LCD", Lcd::WHITE, Lcd::BLUE, 24U, 0U);

  // 文本信息
  lcd.show_string(8U, 56U, "ICBSP acbb99e", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 80U, "UART5 SBUS 100000", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 104U, "SPI1 ST7789 240x280", Lcd::WHITE, Lcd::BLACK, 16U, 0U);

  // 六色色条
  const Lcd::Color colors[] = {Lcd::RED, Lcd::GREEN, Lcd::BLUE, Lcd::YELLOW, Lcd::CYAN, Lcd::MAGENTA};
  for (uint8_t i = 0U; i < 6U; ++i)
  {
    const uint16_t x = static_cast<uint16_t>(8U + i * k_bar_step);
    lcd.fill(x, k_bar_y, static_cast<uint16_t>(x + k_bar_w), static_cast<uint16_t>(k_bar_y + k_bar_w), colors[i]);
  }

  // 基本图形
  lcd.draw_rectangle(8U, 176U, 102U, 216U, Lcd::GREEN);
  lcd.draw_circle(140U, 196U, 20U, Lcd::YELLOW);
  lcd.draw_line(172U, 216U, 232U, 176U, Lcd::CYAN);

  // 计数器标题
  lcd.show_string(8U, k_counter_y, "cnt:", Lcd::WHITE, Lcd::BLACK, 24U, 0U);
}


/* ==================== 任务 ==================== */

/**
 * @note 任务入口先等运行态；LCD 已在 board_init() 里 init()，这里只负责画画面。
 *       每 500 ms 刷新一次计数器；只重画计数器所在字符格，不整屏清屏。
 */
void lcd_test_task(void *argument)
{
  (void)argument;
  sys_state.wait_running();

  // 在任务上下文里 init：调度器已启动，HAL_SPI_Transmit 的超时依赖 HAL_GetTick 才有效
  const Status st = lcd.init();
  if (st != Status::OK)
  {
    (void)print_uart("[lcd] init failed: %d\r\n", static_cast<int>(st));
    vTaskDelete(NULL);
    return;
  }

  lcd_draw_static();
  (void)print_uart("[lcd] test screen ready\r\n");

  uint16_t   cnt  = 0U;
  TickType_t wake = xTaskGetTickCount();
  for (;;)
  {
    lcd.show_int_num(k_counter_x, k_counter_y, cnt, 5U, Lcd::WHITE, Lcd::BLACK, 24U);
    cnt = static_cast<uint16_t>((cnt + 1U) % 100000U);
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(500U));
  }
}

/* ==================== */
