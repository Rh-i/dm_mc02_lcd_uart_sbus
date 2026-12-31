#include "test/lcd_test.hpp"

#include "board_cfg.hpp"             // lcd / print_uart / bsp_spi1
#include "device/screen/dm_lcd.hpp"  // DmLcd 定义（ICBSP 设备）
#include "service/system/system.hpp" // sys_state
#include "bsp/bsp_dwt.hpp"           // 刷屏耗时测量

#include <stdio.h> // snprintf

#include "FreeRTOS.h" // IWYU pragma: keep
#include "task.h"

/* ==================== 画面布局（横屏 280x240） ==================== */

static constexpr uint16_t k_title_h   = 40U;  ///< 顶栏高度
static constexpr uint16_t k_bar_x     = 14U;  ///< 首条色条 x（6 条整体居中）
static constexpr uint16_t k_bar_y     = 112U; ///< 色条 y
static constexpr uint16_t k_bar_w     = 32U;  ///< 色条宽 / 高
static constexpr uint16_t k_bar_step  = 44U;  ///< 色条间距（含 12 像素间隙）
static constexpr uint16_t k_counter_y = 204U; ///< 计数器 y
static constexpr uint16_t k_counter_x = 64U;  ///< 计数器 x（"cnt:" 之后）

/* ==================== */


/* ==================== 绘制 ==================== */

/**
 * @brief 绘制固定内容：背景、顶栏、文本、色条、基本图形与计数器标题
 */
static void lcd_draw_static(void)
{
  lcd.fill(0U, 0U, lcd.width(), lcd.height(), DmLcd::BLACK);

  // 顶栏：左侧标题，右侧横屏标记
  lcd.fill(0U, 0U, lcd.width(), k_title_h, DmLcd::BLUE);
  lcd.show_string(8U, 8U, "DM-MC02 LCD", DmLcd::WHITE, DmLcd::BLUE, 24U, 0U);
  lcd.show_string(200U, 12U, "LANDSCAPE", DmLcd::WHITE, DmLcd::BLUE, 16U, 0U);

  // 文本信息
  lcd.show_string(8U, 48U, "ICBSP acbb99e", DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 68U, "UART5 SBUS 100000", DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 88U, "SPI1 ST7789 280x240", DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);

  // 六色色条（6*32 + 5*12 = 252，左右各留 14 像素）
  const DmLcd::Color colors[] = {DmLcd::RED, DmLcd::GREEN, DmLcd::BLUE, DmLcd::YELLOW, DmLcd::CYAN, DmLcd::MAGENTA};
  for (uint8_t i = 0U; i < 6U; ++i)
  {
    const uint16_t x = static_cast<uint16_t>(k_bar_x + i * k_bar_step);
    lcd.fill(x, k_bar_y, static_cast<uint16_t>(x + k_bar_w), static_cast<uint16_t>(k_bar_y + k_bar_w), colors[i]);
  }

  // 基本图形：左矩形、中圆、右斜线（横向 8..272）
  lcd.draw_rectangle(8U, 156U, 96U, 196U, DmLcd::GREEN);
  lcd.draw_circle(140U, 176U, 20U, DmLcd::YELLOW);
  lcd.draw_line(184U, 196U, 272U, 156U, DmLcd::CYAN);

  // 计数器标题
  lcd.show_string(8U, k_counter_y, "cnt:", DmLcd::WHITE, DmLcd::BLACK, 24U, 0U);
}

// 刷屏测速页面（暂时关闭：false = 只保留原 UI + 计数器；改 true 可重新启用测速）

static constexpr bool     k_enable_adc_raw_test   = true;  ///< true=五向键 ADC 方向页面（DmLcd）；false=静态画面/测速
static constexpr uint32_t k_adc_period_ms        = 100U;  ///< 五向键采样/刷新周期（ms）
static constexpr bool     k_enable_refresh_bench = false; ///< 是否启用刷屏/CPU 测速
static constexpr uint32_t k_ui_updates       = 4U;    ///< 启动时原画面计数器刷新次数（4 x 500 ms）
static constexpr uint32_t k_color_hold_ms    = 250U;  ///< 带耗时读数的纯色页停留时间
static constexpr uint32_t k_partial_steps    = 31U;   ///< 局部刷新步数（x = 0..240，步长 8）
static constexpr uint32_t k_partial_hold_ms  = 10U;   ///< 局部刷新每步停留
static constexpr uint32_t k_partial_label_ms = 300U;  ///< 局部刷新结果页停留
static constexpr uint16_t k_partial_block    = 40U;   ///< 移动方块边长
static constexpr uint16_t k_partial_step     = 8U;    ///< 每步移动像素
static constexpr uint16_t k_partial_y        = 100U;  ///< 方块 y
static constexpr uint32_t k_measure_ms       = 3000U; ///< 纯色连续刷新统计窗口（ms）

static volatile uint32_t s_fill_us[3]      = {0U, 0U, 0U}; ///< 最近一次全屏 R/G/B fill 耗时（us）
static volatile uint32_t s_partial_step_us = 0U;           ///< 局部刷新平均每步耗时（us）
static volatile uint32_t s_stream_frames   = 0U;           ///< 最近一个统计窗口内的帧数（一屏=一帧）
static volatile uint32_t s_stream_elapsed_us = 0U;         ///< 最近一个统计窗口时长（us）
static volatile uint32_t s_stream_frame_us = 0U;           ///< 纯色流平均每帧耗时（us）
static volatile uint32_t s_stream_fps10    = 0U;           ///< 纯色流帧率 x10（如 252 表示 25.2 fps）
static volatile uint32_t s_cpu_lcd_x10     = 0U;           ///< LCD 任务 CPU 占用 x10 百分比
static volatile uint32_t s_cpu_sys_x10     = 0U;           ///< 系统总 CPU 占用（100 - idle）x10 百分比

/**
 * @brief 把微秒耗时格式化成 "NAME x.xms"（或自定义后缀）
 * @note 用百微秒四舍五入成 0.1 ms，避免依赖浮点 printf
 */
static void lcd_format_ms(char *buf, size_t size, const char *name, uint32_t us, const char *unit)
{
  const uint32_t tenths = (us + 50U) / 100U;
  (void)snprintf(buf, size, "%s %lu.%lu%s", name, static_cast<unsigned long>(tenths / 10U), static_cast<unsigned long>(tenths % 10U), unit);
}

/** @brief 全屏单色填充并返回耗时（us） */
static uint32_t lcd_full_fill(DmLcd::Color color)
{
  const double t0 = bsp_dwt.get_time_us();
  lcd.fill(0U, 0U, lcd.width(), lcd.height(), color);
  return static_cast<uint32_t>(bsp_dwt.get_time_us() - t0);
}

/** @brief 全屏红/绿/蓝，每屏填完在左上角显示本次 fill 耗时并停留一会儿 */
static void lcd_bench_colors(void)
{
  const DmLcd::Color colors[3] = {DmLcd::RED, DmLcd::GREEN, DmLcd::BLUE};
  const char      *names[3]  = {"RED", "GREEN", "BLUE"};
  char             label[32];
  for (uint8_t i = 0U; i < 3U; ++i)
  {
    const uint32_t us = lcd_full_fill(colors[i]);
    s_fill_us[i]      = us;
    lcd_format_ms(label, sizeof(label), names[i], us, "ms");
    lcd.show_string(8U, 8U, label, DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);
    vTaskDelay(pdMS_TO_TICKS(k_color_hold_ms));
  }
}

/** @brief 局部刷新动画：40x40 方块从左到右移动，每步只重画旧/新方块区域 */
static void lcd_bench_partial(void)
{
  lcd.fill(0U, 0U, lcd.width(), lcd.height(), DmLcd::BLACK);
  uint16_t prev_x   = 0U;
  bool     has_prev = false;
  uint32_t total_us = 0U;

  for (uint32_t step = 0U; step < k_partial_steps; ++step)
  {
    const uint16_t x  = static_cast<uint16_t>(step * k_partial_step);
    const double   t0 = bsp_dwt.get_time_us();
    if (has_prev)
    {
      lcd.fill(prev_x, k_partial_y, static_cast<uint16_t>(prev_x + k_partial_block),
               static_cast<uint16_t>(k_partial_y + k_partial_block), DmLcd::BLACK);
    }
    lcd.fill(x, k_partial_y, static_cast<uint16_t>(x + k_partial_block),
             static_cast<uint16_t>(k_partial_y + k_partial_block), DmLcd::CYAN);
    total_us += static_cast<uint32_t>(bsp_dwt.get_time_us() - t0);
    prev_x   = x;
    has_prev = true;
    vTaskDelay(pdMS_TO_TICKS(k_partial_hold_ms));
  }
  s_partial_step_us = total_us / k_partial_steps;

  char label[32];
  lcd_format_ms(label, sizeof(label), "PARTIAL", s_partial_step_us, "ms/step");
  lcd.show_string(8U, 8U, label, DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);
  vTaskDelay(pdMS_TO_TICKS(k_partial_label_ms));
}

/** @brief 一轮测速（带读数的纯色页 + 局部刷新）串口汇总；串口不可用时也可通过调试器读 s_* 变量 */
static void lcd_print_bench(void)
{
  const uint32_t r10 = (s_fill_us[0] + 50U) / 100U;
  const uint32_t g10 = (s_fill_us[1] + 50U) / 100U;
  const uint32_t b10 = (s_fill_us[2] + 50U) / 100U;
  const uint32_t p10 = (s_partial_step_us + 50U) / 100U;
  (void)print_uart("[lcd] R=%lu.%lums G=%lu.%lums B=%lu.%lums partial=%lu.%lums/step\r\n",
                   static_cast<unsigned long>(r10 / 10U), static_cast<unsigned long>(r10 % 10U),
                   static_cast<unsigned long>(g10 / 10U), static_cast<unsigned long>(g10 % 10U),
                   static_cast<unsigned long>(b10 / 10U), static_cast<unsigned long>(b10 % 10U),
                   static_cast<unsigned long>(p10 / 10U), static_cast<unsigned long>(p10 % 10U));
}

/**
 * @brief 持续纯色全屏切换（红→绿→蓝→…），每 k_measure_ms 统计一次帧率和 CPU 占用
 *
 * @note 帧 = 一次全屏单色填充；FPS = 帧数 / 窗口时长。
 *       CPU 占用用 FreeRTOS 运行时间统计（FreeRTOSConfig.h 用 64 位 bsp_dwt 周期轴做时基）：
 *         - cpu_lcd：本任务运行时间 / 窗口总时间
 *         - cpu_sys：(窗口总时间 - idle 任务运行时间) / 窗口总时间（包含中断和其它任务）
 *       任务在等 DMA 完成信号量时阻塞，这段时间通常由 idle 任务占着，所以任务 CPU 占用会明显低于 100%。
 *       统计结果同时写入 s_stream_* / s_cpu_* 变量，便于调试器读取。
 */
static void lcd_bench_color_stream(void)
{
  const DmLcd::Color colors[3] = {DmLcd::RED, DmLcd::GREEN, DmLcd::BLUE};
  const TaskHandle_t self    = xTaskGetCurrentTaskHandle();
  uint8_t            ci      = 0U;

  for (;;)
  {
    uint32_t frames = 0U;
    uint64_t lcd0   = 0U;
    uint64_t idle0  = 0U;
    uint64_t total0 = 0U;

    // 64 位计数在 32 位核上分两次读；关调度（taskENTER_CRITICAL）读，避免读一半被 PendSV 切换更新
    taskENTER_CRITICAL();
    lcd0   = ulTaskGetRunTimeCounter(self);
    idle0  = ulTaskGetIdleRunTimeCounter();
    total0 = portGET_RUN_TIME_COUNTER_VALUE();
    taskEXIT_CRITICAL();
    const double t0 = bsp_dwt.get_time_us();

    // do/while：至少统计一帧，避免极端情况下 frames==0 导致除零
    do
    {
      lcd.fill(0U, 0U, lcd.width(), lcd.height(), colors[ci]);
      ci = static_cast<uint8_t>((ci + 1U) % 3U);
      frames++;
    } while ((bsp_dwt.get_time_us() - t0) < static_cast<double>(k_measure_ms * 1000U));

    uint64_t lcd1   = 0U;
    uint64_t idle1  = 0U;
    uint64_t total1 = 0U;
    taskENTER_CRITICAL();
    lcd1   = ulTaskGetRunTimeCounter(self);
    idle1  = ulTaskGetIdleRunTimeCounter();
    total1 = portGET_RUN_TIME_COUNTER_VALUE();
    taskEXIT_CRITICAL();

    const uint32_t elapsed = static_cast<uint32_t>(bsp_dwt.get_time_us() - t0);
    const uint64_t lcd_d   = lcd1 - lcd0;
    const uint64_t idle_d  = idle1 - idle0;
    const uint64_t total_d = total1 - total0;

    s_stream_frames     = frames;
    s_stream_elapsed_us = elapsed;
    s_stream_frame_us   = elapsed / frames;
    s_stream_fps10      = static_cast<uint32_t>((static_cast<uint64_t>(frames) * 10ULL * 1000000ULL) / elapsed);
    if (total_d > 0U)
    {
      // 夹紧到 [0, total_d]，防止异常计数造成下溢或 >100%
      const uint64_t lcd_use = (lcd_d <= total_d) ? lcd_d : total_d;
      const uint64_t busy_d  = (idle_d <= total_d) ? (total_d - idle_d) : 0U;
      s_cpu_lcd_x10 = static_cast<uint32_t>((lcd_use * 1000ULL) / total_d);
      s_cpu_sys_x10 = static_cast<uint32_t>((busy_d * 1000ULL) / total_d);
    }
    else
    {
      s_cpu_lcd_x10 = 0U;
      s_cpu_sys_x10 = 0U;
    }

    const uint32_t fps10 = s_stream_fps10;
    const uint32_t fus   = s_stream_frame_us;
    const uint32_t lc10  = s_cpu_lcd_x10;
    const uint32_t sc10  = s_cpu_sys_x10;
    (void)print_uart("[lcd] stream %luf/%lums fps=%lu.%lu frame=%lu.%lums cpu_lcd=%lu.%lu%% cpu_sys=%lu.%lu%%\r\n",
                     static_cast<unsigned long>(frames), static_cast<unsigned long>(elapsed / 1000U),
                     static_cast<unsigned long>(fps10 / 10U), static_cast<unsigned long>(fps10 % 10U),
                     static_cast<unsigned long>(fus / 1000U), static_cast<unsigned long>((fus % 1000U) / 100U),
                     static_cast<unsigned long>(lc10 / 10U), static_cast<unsigned long>(lc10 % 10U),
                     static_cast<unsigned long>(sc10 / 10U), static_cast<unsigned long>(sc10 % 10U));
    // 打印可能阻塞：下一窗口的基线在下一轮 for 开头、打印之后重新取
  }
}

/* ==================== */


/* ==================== 任务 ==================== */

/**
 * @note 任务入口先等运行态，再在本任务上下文里 init LCD（调度器已启动，HAL 时基才有效）。
 *       当前 k_enable_adc_raw_test = true：用 DmLcd 采集 PA5/ADC1_INP19 五向键，并用显示接口
 *       画一个简单文字页面（RAW/MIN/MAX + KEY 名称；不包含箭头/测速等上层页面逻辑）。
 *       关闭它后走原 LCD 测试：默认保持静态画面 + 每 500 ms 计数器；k_enable_refresh_bench 打开时
 *       追加 R/G/B 单屏、局部刷新与纯色流 FPS/CPU 统计。
 */
void lcd_test_task(void *argument)
{
  (void)argument;
  sys_state.wait_running();

  // 在任务上下文里 init：调度器已启动，BspSpi 的超时依赖 HAL_GetTick 才有效
  const Status st = lcd.init();
  if (st != Status::OK)
  {
    (void)print_uart("[lcd] init failed: %d\r\n", static_cast<int>(st));
    vTaskDelete(NULL);
    return;
  }

  if (k_enable_adc_raw_test)
  {
    // 简单文字页面：只验证 DmLcd 的显示接口 + 五向键状态（设备本身不含页面/箭头/测速逻辑）
    (void)lcd.fill(0U, 0U, lcd.width(), lcd.height(), DmLcd::BLACK);
    (void)lcd.fill(0U, 0U, lcd.width(), 40U, DmLcd::BLUE);
    (void)lcd.show_string(8U, 8U, "DMLCD KEY", DmLcd::WHITE, DmLcd::BLUE, 24U, 0U);
    (void)lcd.show_string(208U, 12U, "PA5/IN19", DmLcd::WHITE, DmLcd::BLUE, 16U, 0U);
    (void)lcd.show_string(16U, 60U, "RAW:", DmLcd::WHITE, DmLcd::BLACK, 24U, 0U);
    (void)lcd.show_string(16U, 110U, "MIN:", DmLcd::WHITE, DmLcd::BLACK, 24U, 0U);
    (void)lcd.show_string(152U, 110U, "MAX:", DmLcd::WHITE, DmLcd::BLACK, 24U, 0U);
    (void)lcd.show_string(16U, 176U, "KEY:", DmLcd::WHITE, DmLcd::BLACK, 24U, 0U);
    (void)lcd.show_string(16U, 212U, "DMLCD DEVICE TEST", DmLcd::WHITE, DmLcd::BLACK, 16U, 0U);

    uint16_t   shown_raw = 0U, shown_min = 0U, shown_max = 0U;
    DmLcd::Key shown_key = DmLcd::Key::None;
    bool       shown     = false;
    bool       err_shown = false;
    for (;;)
    {
      (void)lcd.update_key();
      const DmLcd::KeyState &ks = lcd.key_state();
      if (ks.ok)
      {
        if (err_shown)
        {
          (void)lcd.fill(72U, 60U, 160U, 92U, DmLcd::BLACK); // 清掉 ERR
          err_shown = false;
          shown     = false;
        }
        if (!shown || ks.raw != shown_raw)
        {
          (void)lcd.show_int_num(72U, 60U, ks.raw, 5U, DmLcd::WHITE, DmLcd::BLACK, 32U);
          shown_raw = ks.raw;
        }
        if (!shown || ks.min != shown_min)
        {
          (void)lcd.show_int_num(72U, 110U, ks.min, 5U, DmLcd::WHITE, DmLcd::BLACK, 24U);
          shown_min = ks.min;
        }
        if (!shown || ks.max != shown_max)
        {
          (void)lcd.show_int_num(208U, 110U, ks.max, 5U, DmLcd::WHITE, DmLcd::BLACK, 24U);
          shown_max = ks.max;
        }
        if (!shown || ks.key != shown_key)
        {
          (void)lcd.fill(72U, 174U, 272U, 202U, DmLcd::BLACK);
          (void)lcd.show_string(72U, 176U, DmLcd::key_name(ks.key),
                                ks.key == DmLcd::Key::None ? DmLcd::WHITE : DmLcd::YELLOW,
                                DmLcd::BLACK, 24U, 0U);
          shown_key = ks.key;
        }
        shown = true;
      }
      else if (!err_shown)
      {
        (void)lcd.fill(72U, 60U, 160U, 92U, DmLcd::BLACK);
        (void)lcd.show_string(72U, 60U, "ERR", DmLcd::WHITE, DmLcd::BLACK, 32U, 0U);
        err_shown = true;
        shown     = false;
      }
      vTaskDelay(pdMS_TO_TICKS(k_adc_period_ms));
    }
  }

  lcd_draw_static();
  const BspSpi::Diag d = bsp_spi1.get_diag();
  (void)print_uart("[lcd] test screen ready (poll=%lu dma=%lu bounce=%lu timeout=%lu err=%lu)\r\n",
                   static_cast<unsigned long>(d.poll_cnt),
                   static_cast<unsigned long>(d.dma_cnt),
                   static_cast<unsigned long>(d.bounce_cnt),
                   static_cast<unsigned long>(d.timeout_cnt),
                   static_cast<unsigned long>(d.error_cnt));

  uint16_t   cnt  = 0U;
  TickType_t wake = xTaskGetTickCount();

  if (k_enable_refresh_bench)
  {
    // 先保留原计数器画面 2 s（验证字符局部刷新），随后进入连续刷屏测速
    for (uint8_t i = 0U; i < k_ui_updates; ++i)
    {
      lcd.show_int_num(k_counter_x, k_counter_y, cnt, 5U, DmLcd::WHITE, DmLcd::BLACK, 24U);
      cnt = static_cast<uint16_t>((cnt + 1U) % 100000U);
      vTaskDelayUntil(&wake, pdMS_TO_TICKS(500U));
    }

    // 多界面 / 局部刷新各测一轮
    lcd_bench_colors();
    lcd_bench_partial();
    lcd_print_bench();

    // 之后一直纯色 R→G→B 全屏切换，并统计帧率 / CPU 占用（不返回）
    lcd_bench_color_stream();
  }

  // 测速关闭时保持原行为：静态画面 + 每 500 ms 刷新计数器
  for (;;)
  {
    lcd.show_int_num(k_counter_x, k_counter_y, cnt, 5U, DmLcd::WHITE, DmLcd::BLACK, 24U);
    cnt = static_cast<uint16_t>((cnt + 1U) % 100000U);
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(500U));
  }
}

/* ==================== */
