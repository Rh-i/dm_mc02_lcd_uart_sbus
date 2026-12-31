#include "test/lcd_test.hpp"

#include "board_cfg.hpp"             // lcd / print_uart / bsp_spi1
#include "module/lcd.hpp"            // Lcd 定义
#include "service/system/system.hpp" // sys_state
#include "bsp/bsp_dwt.hpp"           // 刷屏耗时测量

#include <stdio.h> // snprintf

#include "FreeRTOS.h" // IWYU pragma: keep
#include "task.h"

// ADC1 / PA5 由 CubeMX 生成（Core/Src/adc.c、Core/Inc/adc.h）；没配置时仍可编译，屏幕显示 N/A
#if defined(__has_include)
#  if __has_include("adc.h")
#    include "adc.h"
#    define LCD_TEST_ADC_READY 1
#  endif
#endif
#ifndef LCD_TEST_ADC_READY
#  define LCD_TEST_ADC_READY 0
#endif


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
  lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, Lcd::BLACK);

  // 顶栏：左侧标题，右侧横屏标记
  lcd.fill(0U, 0U, Lcd::WIDTH, k_title_h, Lcd::BLUE);
  lcd.show_string(8U, 8U, "DM-MC02 LCD", Lcd::WHITE, Lcd::BLUE, 24U, 0U);
  lcd.show_string(200U, 12U, "LANDSCAPE", Lcd::WHITE, Lcd::BLUE, 16U, 0U);

  // 文本信息
  lcd.show_string(8U, 48U, "ICBSP acbb99e", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 68U, "UART5 SBUS 100000", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(8U, 88U, "SPI1 ST7789 280x240", Lcd::WHITE, Lcd::BLACK, 16U, 0U);

  // 六色色条（6*32 + 5*12 = 252，左右各留 14 像素）
  const Lcd::Color colors[] = {Lcd::RED, Lcd::GREEN, Lcd::BLUE, Lcd::YELLOW, Lcd::CYAN, Lcd::MAGENTA};
  for (uint8_t i = 0U; i < 6U; ++i)
  {
    const uint16_t x = static_cast<uint16_t>(k_bar_x + i * k_bar_step);
    lcd.fill(x, k_bar_y, static_cast<uint16_t>(x + k_bar_w), static_cast<uint16_t>(k_bar_y + k_bar_w), colors[i]);
  }

  // 基本图形：左矩形、中圆、右斜线（横向 8..272）
  lcd.draw_rectangle(8U, 156U, 96U, 196U, Lcd::GREEN);
  lcd.draw_circle(140U, 176U, 20U, Lcd::YELLOW);
  lcd.draw_line(184U, 196U, 272U, 156U, Lcd::CYAN);

  // 计数器标题
  lcd.show_string(8U, k_counter_y, "cnt:", Lcd::WHITE, Lcd::BLACK, 24U, 0U);
}

// 刷屏测速页面（暂时关闭：false = 只保留原 UI + 计数器；改 true 可重新启用测速）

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
static uint32_t lcd_full_fill(Lcd::Color color)
{
  const double t0 = bsp_dwt.get_time_us();
  lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, color);
  return static_cast<uint32_t>(bsp_dwt.get_time_us() - t0);
}

/** @brief 全屏红/绿/蓝，每屏填完在左上角显示本次 fill 耗时并停留一会儿 */
static void lcd_bench_colors(void)
{
  const Lcd::Color colors[3] = {Lcd::RED, Lcd::GREEN, Lcd::BLUE};
  const char      *names[3]  = {"RED", "GREEN", "BLUE"};
  char             label[32];
  for (uint8_t i = 0U; i < 3U; ++i)
  {
    const uint32_t us = lcd_full_fill(colors[i]);
    s_fill_us[i]      = us;
    lcd_format_ms(label, sizeof(label), names[i], us, "ms");
    lcd.show_string(8U, 8U, label, Lcd::WHITE, Lcd::BLACK, 16U, 0U);
    vTaskDelay(pdMS_TO_TICKS(k_color_hold_ms));
  }
}

/** @brief 局部刷新动画：40x40 方块从左到右移动，每步只重画旧/新方块区域 */
static void lcd_bench_partial(void)
{
  lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, Lcd::BLACK);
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
               static_cast<uint16_t>(k_partial_y + k_partial_block), Lcd::BLACK);
    }
    lcd.fill(x, k_partial_y, static_cast<uint16_t>(x + k_partial_block),
             static_cast<uint16_t>(k_partial_y + k_partial_block), Lcd::CYAN);
    total_us += static_cast<uint32_t>(bsp_dwt.get_time_us() - t0);
    prev_x   = x;
    has_prev = true;
    vTaskDelay(pdMS_TO_TICKS(k_partial_hold_ms));
  }
  s_partial_step_us = total_us / k_partial_steps;

  char label[32];
  lcd_format_ms(label, sizeof(label), "PARTIAL", s_partial_step_us, "ms/step");
  lcd.show_string(8U, 8U, label, Lcd::WHITE, Lcd::BLACK, 16U, 0U);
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
  const Lcd::Color colors[3] = {Lcd::RED, Lcd::GREEN, Lcd::BLUE};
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
      lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, colors[ci]);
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

/* ==================== ADC 五向键原始值 ==================== */

///< 当前测试：LCD 五向键 ADC 原始值 + 方向/组合键识别（PA5 / ADC1_INP19）；false 时回到静态画面/测速逻辑
static constexpr bool     k_enable_adc_raw_test  = true;
static constexpr uint16_t k_adc_title_h          = 40U;
static constexpr uint32_t k_adc_period_ms        = 100U; ///< 刷新周期（ms）
static constexpr uint8_t  k_adc_avg_samples      = 16U;  ///< 每次显示取 16 次平均（压低近档噪声）
static constexpr uint8_t  k_adc_debounce_samples = 2U;   ///< 连续 2 次（约 200 ms）分类一致才更新方向

///< 五向键识别结果（单键 + 双键组合）
enum class AdcKey : uint8_t
{
  None = 0U,
  Up,
  Down,
  Left,
  Right,
  Center,
  UpRight,
  UpLeft,
  DownRight,
  DownLeft,
};

// 实测 12-bit 平均码值（空闲 ~4090）：
//   无 4090 / 右 3280 / 左 2465 / 上 1640 / 上右 1492 / 上左 1300 /
//   下 820 / 下右 782 / 下左 721 / 中 0
// 相邻两档取中点作为分界；下右 782 与 下 820 仅差 38，分档最窄，已用 16 次平均降噪
static constexpr uint16_t k_adc_th_none_right         = 3685U; ///< (4090+3280)/2
static constexpr uint16_t k_adc_th_right_left         = 2873U; ///< (3280+2465)/2
static constexpr uint16_t k_adc_th_left_up            = 2053U; ///< (2465+1640)/2
static constexpr uint16_t k_adc_th_up_upright         = 1566U; ///< (1640+1492)/2
static constexpr uint16_t k_adc_th_upright_upleft     = 1396U; ///< (1492+1300)/2
static constexpr uint16_t k_adc_th_upleft_down        = 1060U; ///< (1300+820)/2
static constexpr uint16_t k_adc_th_down_downright     = 801U;  ///< (820+782)/2
static constexpr uint16_t k_adc_th_downright_downleft = 752U;  ///< (782+721)/2
static constexpr uint16_t k_adc_th_downleft_center    = 360U;  ///< (721+0)/2

///< 方向箭头的位掩码（组合键同时点亮两个箭头）
static constexpr uint8_t k_adc_arrow_up    = 1U << 0;
static constexpr uint8_t k_adc_arrow_down  = 1U << 1;
static constexpr uint8_t k_adc_arrow_left  = 1U << 2;
static constexpr uint8_t k_adc_arrow_right = 1U << 3;

static volatile uint16_t s_adc_raw      = 0U; ///< 最近一次平均原始值（调试器可读）
static volatile uint16_t s_adc_min      = 0U; ///< 开机以来最小值
static volatile uint16_t s_adc_max      = 0U; ///< 开机以来最大值
static volatile uint8_t  s_adc_ok       = 0U; ///< 1=最近一次采样成功，0=失败/未配置
static volatile uint8_t  s_adc_key      = 0U; ///< 当前去抖后的方向（AdcKey 枚举值，调试器可读）
static volatile uint32_t s_adc_calib_rc = 0xFFFFFFFFU; ///< 校准返回的 HAL_StatusTypeDef（0=OK）

/** @brief 按实测阈值把原始码值分成 无/单键/双键组合 */
static AdcKey lcd_adc_classify(uint16_t raw)
{
  if (raw >= k_adc_th_none_right)
  {
    return AdcKey::None;
  }
  if (raw >= k_adc_th_right_left)
  {
    return AdcKey::Right;
  }
  if (raw >= k_adc_th_left_up)
  {
    return AdcKey::Left;
  }
  if (raw > k_adc_th_up_upright)
  {
    return AdcKey::Up;
  }
  if (raw > k_adc_th_upright_upleft)
  {
    return AdcKey::UpRight;
  }
  if (raw > k_adc_th_upleft_down)
  {
    return AdcKey::UpLeft;
  }
  if (raw > k_adc_th_down_downright)
  {
    return AdcKey::Down;
  }
  if (raw > k_adc_th_downright_downleft)
  {
    return AdcKey::DownRight;
  }
  if (raw > k_adc_th_downleft_center)
  {
    return AdcKey::DownLeft;
  }
  return AdcKey::Center;
}

/** @brief 方向对应的显示文字（ASCII 点阵字库） */
static const char *lcd_adc_key_name(AdcKey key)
{
  switch (key)
  {
    case AdcKey::Up:
      return "UP";
    case AdcKey::Down:
      return "DOWN";
    case AdcKey::Left:
      return "LEFT";
    case AdcKey::Right:
      return "RIGHT";
    case AdcKey::Center:
      return "CENTER";
    case AdcKey::UpRight:
      return "UP+RIGHT";
    case AdcKey::UpLeft:
      return "UP+LEFT";
    case AdcKey::DownRight:
      return "DOWN+RIGHT";
    case AdcKey::DownLeft:
      return "DOWN+LEFT";
    case AdcKey::None:
    default:
      return "NONE";
  }
}

/** @brief 当前状态需要点亮的箭头集合（中心键单独用圆点表示） */
static uint8_t lcd_adc_key_arrows(AdcKey key)
{
  switch (key)
  {
    case AdcKey::Up:
      return k_adc_arrow_up;
    case AdcKey::Down:
      return k_adc_arrow_down;
    case AdcKey::Left:
      return k_adc_arrow_left;
    case AdcKey::Right:
      return k_adc_arrow_right;
    case AdcKey::UpRight:
      return static_cast<uint8_t>(k_adc_arrow_up | k_adc_arrow_right);
    case AdcKey::UpLeft:
      return static_cast<uint8_t>(k_adc_arrow_up | k_adc_arrow_left);
    case AdcKey::DownRight:
      return static_cast<uint8_t>(k_adc_arrow_down | k_adc_arrow_right);
    case AdcKey::DownLeft:
      return static_cast<uint8_t>(k_adc_arrow_down | k_adc_arrow_left);
    case AdcKey::None:
    case AdcKey::Center:
    default:
      return 0U;
  }
}

// 手绘箭头点阵（44x44 ASCII，'#' 为笔画、'.' 为透明），每个方向单独摆位
static const char *const k_adc_arrow_up_art[44] = {
  "............................................",
  "............................................",
  "............................................",
  "............................................",
  "....................###.....................",
  "...................#####....................",
  "..................#######...................",
  ".................#########..................",
  "................###########.................",
  "...............#############................",
  "..............###############...............",
  ".............#################..............",
  "............###################.............",
  "...........#####################............",
  "..........#######################...........",
  ".........##########################.........",
  "........############################........",
  ".......##############################.......",
  "......################################......",
  ".....##################################.....",
  "....####################################....",
  "..............####################..........",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "...............#############................",
  "............................................",
  "............................................",
  "............................................",
  "............................................",
};

static const char *const k_adc_arrow_right_art[44] = {
  "............................................",
  "............................................",
  "............................................",
  "............................................",
  ".......................#....................",
  ".......................##...................",
  ".......................###..................",
  ".......................####.................",
  ".......................#####................",
  ".......................######...............",
  ".......................#######..............",
  ".......................########.............",
  ".......................#########............",
  ".......................##########...........",
  "......................############..........",
  "....###############################.........",
  "....################################........",
  "....#################################.......",
  "....##################################......",
  "....###################################.....",
  "....####################################....",
  "....####################################....",
  "....####################################....",
  "....###################################.....",
  "....##################################......",
  "....#################################.......",
  "....################################........",
  "....###############################.........",
  "......................############..........",
  "......................###########...........",
  "......................##########............",
  "......................#########.............",
  "......................########..............",
  "......................#######...............",
  ".......................######...............",
  ".......................#####................",
  ".......................####.................",
  ".......................###..................",
  ".......................##...................",
  ".......................#....................",
  "............................................",
  "............................................",
  "............................................",
  "............................................",
};

static const char *const k_adc_arrow_down_art[44] = {
  "............................................",
  "............................................",
  "............................................",
  "............................................",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "................#############...............",
  "..........####################..............",
  "....####################################....",
  ".....##################################.....",
  "......################################......",
  ".......##############################.......",
  "........############################........",
  ".........##########################.........",
  "...........#######################..........",
  "............#####################...........",
  ".............###################............",
  "..............#################.............",
  "...............###############..............",
  "................#############...............",
  ".................###########................",
  "..................#########.................",
  "...................#######..................",
  "....................#####...................",
  ".....................###....................",
  "............................................",
  "............................................",
  "............................................",
  "............................................",
};

static const char *const k_adc_arrow_left_art[44] = {
  "............................................",
  "............................................",
  "............................................",
  "............................................",
  "....................#.......................",
  "...................##.......................",
  "..................###.......................",
  ".................####.......................",
  "................#####.......................",
  "...............######.......................",
  "...............#######......................",
  "..............########......................",
  ".............#########......................",
  "............##########......................",
  "...........###########......................",
  "..........############......................",
  ".........###############################....",
  "........################################....",
  ".......#################################....",
  "......##################################....",
  ".....###################################....",
  "....####################################....",
  "....####################################....",
  "....####################################....",
  ".....###################################....",
  "......##################################....",
  ".......#################################....",
  "........################################....",
  ".........###############################....",
  "..........############......................",
  "...........##########.......................",
  "............#########.......................",
  ".............########.......................",
  "..............#######.......................",
  "...............######.......................",
  "................#####.......................",
  ".................####.......................",
  "..................###.......................",
  "...................##.......................",
  "....................#.......................",
  "............................................",
  "............................................",
  "............................................",
  "............................................",
};

// 中心键：手绘圆点（28x28 ASCII 点阵）
static const char *const k_adc_center_art[28] = {
  "............................",
  "............................",
  "............................",
  "...........#####............",
  ".......#############........",
  "......###############.......",
  "......###############.......",
  "....###################.....",
  "....###################.....",
  "....###################.....",
  "...#####################....",
  "...#####################....",
  "...#####################....",
  "..#######################...",
  "...#####################....",
  "...#####################....",
  "...#####################....",
  "...#####################....",
  ".....#################......",
  "....###################.....",
  ".....#################......",
  ".......#############........",
  ".......#############........",
  ".........#########..........",
  "............................",
  "............................",
  "............................",
  "............................",
};

static constexpr uint8_t  k_adc_arrow_size   = 44U;
static constexpr uint16_t k_adc_arrow_up_x   = 50U;
static constexpr uint16_t k_adc_arrow_up_y   = 64U;
static constexpr uint16_t k_adc_arrow_down_x = 50U;
static constexpr uint16_t k_adc_arrow_down_y = 168U;
static constexpr uint16_t k_adc_arrow_left_x = 8U;
static constexpr uint16_t k_adc_arrow_left_y = 116U;
static constexpr uint16_t k_adc_arrow_right_x = 92U;
static constexpr uint16_t k_adc_arrow_right_y = 116U;
static constexpr uint16_t k_adc_center_x     = 58U;
static constexpr uint16_t k_adc_center_y     = 124U;
static constexpr uint8_t  k_adc_center_size  = 28U;
static constexpr uint16_t k_adc_panel_x      = 148U; ///< 右侧数值/文字区 x

/** @brief 把手绘 ASCII 点阵的每行连续 '#' 画成填充条（横向一条 fill，避免逐点慢画） */
static void lcd_adc_draw_art(uint16_t x, uint16_t y, const char *const *rows, uint8_t h, Lcd::Color color)
{
  for (uint8_t row = 0U; row < h; ++row)
  {
    const char *s   = rows[row];
    uint8_t     col = 0U;
    while (s[col] != '\0')
    {
      while (s[col] == '.')
      {
        ++col;
      }
      const uint8_t start = col;
      while (s[col] == '#')
      {
        ++col;
      }
      if (col > start)
      {
        lcd.fill(static_cast<uint16_t>(x + start),
                 static_cast<uint16_t>(y + row),
                 static_cast<uint16_t>(x + col),
                 static_cast<uint16_t>(y + row + 1U),
                 color);
      }
    }
  }
}

/** @brief 画一个方向箭头（先清掉 44x44 区域，再按亮/暗画手绘点阵） */
static void lcd_adc_draw_arrow(uint8_t arrow_bit, bool active)
{
  uint16_t          x   = 0U;
  uint16_t          y   = 0U;
  const char *const *art = nullptr;
  switch (arrow_bit)
  {
    case k_adc_arrow_up:
      x   = k_adc_arrow_up_x;
      y   = k_adc_arrow_up_y;
      art = k_adc_arrow_up_art;
      break;
    case k_adc_arrow_down:
      x   = k_adc_arrow_down_x;
      y   = k_adc_arrow_down_y;
      art = k_adc_arrow_down_art;
      break;
    case k_adc_arrow_left:
      x   = k_adc_arrow_left_x;
      y   = k_adc_arrow_left_y;
      art = k_adc_arrow_left_art;
      break;
    case k_adc_arrow_right:
      x   = k_adc_arrow_right_x;
      y   = k_adc_arrow_right_y;
      art = k_adc_arrow_right_art;
      break;
    default:
      return;
  }
  lcd.fill(x, y, static_cast<uint16_t>(x + k_adc_arrow_size),
           static_cast<uint16_t>(y + k_adc_arrow_size), Lcd::BLACK);
  lcd_adc_draw_art(x, y, art, k_adc_arrow_size, active ? Lcd::YELLOW : Lcd::GRAY);
}

/** @brief 画中心键圆点（按下时绿色，松开时灰色） */
static void lcd_adc_draw_center(bool active)
{
  lcd.fill(k_adc_center_x, k_adc_center_y,
           static_cast<uint16_t>(k_adc_center_x + k_adc_center_size),
           static_cast<uint16_t>(k_adc_center_y + k_adc_center_size), Lcd::BLACK);
  lcd_adc_draw_art(k_adc_center_x, k_adc_center_y, k_adc_center_art, k_adc_center_size,
                   active ? Lcd::GREEN : Lcd::GRAY);
}

/** @brief 画 ADC 原始值 + 手绘箭头方向页面框架 */
static void lcd_draw_adc_screen(void)
{
  lcd.fill(0U, 0U, Lcd::WIDTH, Lcd::HEIGHT, Lcd::BLACK);
  lcd.fill(0U, 0U, Lcd::WIDTH, k_adc_title_h, Lcd::BLUE);
  lcd.show_string(8U, 8U, "LCD KEY ADC", Lcd::WHITE, Lcd::BLUE, 24U, 0U);
  lcd.show_string(208U, 12U, "PA5/IN19", Lcd::WHITE, Lcd::BLUE, 16U, 0U);

  // 左侧手绘五向键：上 / 下 / 左 / 右四箭头 + 中心圆点（未按下为灰色）
  lcd_adc_draw_arrow(k_adc_arrow_up, false);
  lcd_adc_draw_arrow(k_adc_arrow_down, false);
  lcd_adc_draw_arrow(k_adc_arrow_left, false);
  lcd_adc_draw_arrow(k_adc_arrow_right, false);
  lcd_adc_draw_center(false);

  // 右侧原始值与方向文字
  lcd.show_string(k_adc_panel_x, 46U, "RAW:", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(k_adc_panel_x, 104U, "MIN:", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(212U, 104U, "MAX:", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  lcd.show_string(k_adc_panel_x, 156U, "NONE", Lcd::WHITE, Lcd::BLACK, 24U, 0U);
  lcd.show_string(k_adc_panel_x, 198U, "12-bit AVG16", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
}

#if LCD_TEST_ADC_READY
/** @brief 连续采 k_adc_avg_samples 次并取平均，返回原始 ADC 码值 */
static bool lcd_adc_read_raw(uint16_t *out)
{
  uint32_t sum = 0U;
  for (uint8_t i = 0U; i < k_adc_avg_samples; ++i)
  {
    if (HAL_ADC_Start(&hadc1) != HAL_OK)
    {
      return false;
    }
    if (HAL_ADC_PollForConversion(&hadc1, 10U) != HAL_OK)
    {
      (void)HAL_ADC_Stop(&hadc1);
      return false;
    }
    sum += HAL_ADC_GetValue(&hadc1);
    (void)HAL_ADC_Stop(&hadc1);
  }
  *out = static_cast<uint16_t>((sum + (k_adc_avg_samples / 2U)) / k_adc_avg_samples);
  return true;
}
#endif

/** @brief 五向键 ADC 测试：手绘箭头显示单键/双键组合 + RAW / MIN / MAX，每 100 ms 刷新（不返回） */
static void lcd_adc_raw_test(void)
{
  lcd_draw_adc_screen();

#if LCD_TEST_ADC_READY
  if (hadc1.Instance == nullptr)
  {
    lcd.show_string(k_adc_panel_x, 64U, "N/A", Lcd::WHITE, Lcd::BLACK, 32U, 0U);
    lcd.show_string(56U, 198U, "ADC1 not initialized", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
    for (;;)
    {
      vTaskDelay(pdMS_TO_TICKS(1000U));
    }
  }

  // CubeMX 里采样时间还是默认的 1.5 cycles，对电阻分压高阻源太短；
  // 这里在测试代码里统一改到最长 810.5 cycles（CubeMX 里也可以同步改）
  ADC_ChannelConfTypeDef adc_ch = {0};
  adc_ch.Channel                = ADC_CHANNEL_19;
  adc_ch.Rank                   = ADC_REGULAR_RANK_1;
  adc_ch.SamplingTime           = ADC_SAMPLETIME_810CYCLES_5;
  adc_ch.SingleDiff             = ADC_SINGLE_ENDED;
  adc_ch.OffsetNumber           = ADC_OFFSET_NONE;
  adc_ch.Offset                 = 0;
  adc_ch.OffsetSignedSaturation = DISABLE;
  (void)HAL_ADC_ConfigChannel(&hadc1, &adc_ch);

  // H7 ADC 使用前做一次偏移校准（单端）
  s_adc_calib_rc = static_cast<uint32_t>(HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED));

  uint16_t raw = 0U, min = 0U, max = 0U;
  uint16_t shown_raw = 0U, shown_min = 0U, shown_max = 0U;
  bool     have      = false;
  bool     shown     = false;
  bool     err_shown = false;
  AdcKey   candidate   = AdcKey::None;
  uint8_t  cand_cnt    = 0U;
  AdcKey   shown_key   = AdcKey::None;
  uint8_t  arrow_mask  = 0U;
  bool     center_shown = false;

  for (;;)
  {
    const bool ok = lcd_adc_read_raw(&raw);
    s_adc_ok = ok ? 1U : 0U;
    if (ok)
    {
      if (!have)
      {
        min  = raw;
        max  = raw;
        have = true;
      }
      else
      {
        if (raw < min)
        {
          min = raw;
        }
        if (raw > max)
        {
          max = raw;
        }
      }
      s_adc_raw = raw;
      s_adc_min = min;
      s_adc_max = max;

      // 原始值分类 + 连续一致去抖（每 100 ms 采一次，连续 2 次才切方向/组合键）
      const AdcKey now = lcd_adc_classify(raw);
      if (now == candidate)
      {
        if (cand_cnt < 255U)
        {
          ++cand_cnt;
        }
      }
      else
      {
        candidate = now;
        cand_cnt  = 1U;
      }
      if (cand_cnt >= k_adc_debounce_samples && candidate != shown_key)
      {
        shown_key = candidate;
        s_adc_key = static_cast<uint8_t>(shown_key);

        // 右侧状态文字：组合键显示 UP+RIGHT / UP+LEFT / DOWN+RIGHT / DOWN+LEFT
        const bool active = (shown_key != AdcKey::None);
        lcd.fill(k_adc_panel_x, 154U, 276U, 182U, Lcd::BLACK);
        lcd.show_string(k_adc_panel_x, 156U, lcd_adc_key_name(shown_key),
                        active ? Lcd::YELLOW : Lcd::WHITE, Lcd::BLACK, 24U, 0U);

        // 只重画状态发生变化的箭头；组合键同时点亮两个箭头
        const uint8_t want = lcd_adc_key_arrows(shown_key);
        const uint8_t diff = static_cast<uint8_t>(want ^ arrow_mask);
        if ((diff & k_adc_arrow_up) != 0U)
        {
          lcd_adc_draw_arrow(k_adc_arrow_up, (want & k_adc_arrow_up) != 0U);
        }
        if ((diff & k_adc_arrow_down) != 0U)
        {
          lcd_adc_draw_arrow(k_adc_arrow_down, (want & k_adc_arrow_down) != 0U);
        }
        if ((diff & k_adc_arrow_left) != 0U)
        {
          lcd_adc_draw_arrow(k_adc_arrow_left, (want & k_adc_arrow_left) != 0U);
        }
        if ((diff & k_adc_arrow_right) != 0U)
        {
          lcd_adc_draw_arrow(k_adc_arrow_right, (want & k_adc_arrow_right) != 0U);
        }
        arrow_mask = want;

        const bool center_on = (shown_key == AdcKey::Center);
        if (center_on != center_shown)
        {
          center_shown = center_on;
          lcd_adc_draw_center(center_shown);
        }
      }

      if (!shown || raw != shown_raw)
      {
        if (err_shown)
        {
          lcd.fill(k_adc_panel_x, 64U, 232U, 96U, Lcd::BLACK); // 清掉 ERR
          err_shown = false;
        }
        lcd.show_int_num(k_adc_panel_x, 64U, raw, 5U, Lcd::WHITE, Lcd::BLACK, 32U);
        shown_raw = raw;
      }
      if (!shown || min != shown_min)
      {
        lcd.show_int_num(k_adc_panel_x, 122U, min, 5U, Lcd::WHITE, Lcd::BLACK, 24U);
        shown_min = min;
      }
      if (!shown || max != shown_max)
      {
        lcd.show_int_num(212U, 122U, max, 5U, Lcd::WHITE, Lcd::BLACK, 24U);
        shown_max = max;
      }
      shown = true;
    }
    else if (!err_shown)
    {
      lcd.fill(k_adc_panel_x, 64U, 232U, 96U, Lcd::BLACK);
      lcd.show_string(k_adc_panel_x, 64U, "ERR", Lcd::WHITE, Lcd::BLACK, 32U, 0U);
      err_shown = true;
      shown     = false;
    }
    vTaskDelay(pdMS_TO_TICKS(k_adc_period_ms));
  }
#else
  lcd.show_string(k_adc_panel_x, 64U, "N/A", Lcd::WHITE, Lcd::BLACK, 32U, 0U);
  lcd.show_string(68U, 198U, "ADC not configured", Lcd::WHITE, Lcd::BLACK, 16U, 0U);
  for (;;)
  {
    vTaskDelay(pdMS_TO_TICKS(1000U));
  }
#endif
}

/* ==================== */


/* ==================== 任务 ==================== */

/**
 * @note 任务入口先等运行态，再在本任务上下文里 init LCD（调度器已启动，HAL 时基才有效）。
 *       当前 k_enable_adc_raw_test = true：显示 PA5/ADC1_INP19 五向键的手绘箭头（单键/双键组合）
 *       与原始值（RAW/MIN/MAX）。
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
    lcd_adc_raw_test(); // 当前测试：五向键 ADC 原始值（不返回）
    return;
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
      lcd.show_int_num(k_counter_x, k_counter_y, cnt, 5U, Lcd::WHITE, Lcd::BLACK, 24U);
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
    lcd.show_int_num(k_counter_x, k_counter_y, cnt, 5U, Lcd::WHITE, Lcd::BLACK, 24U);
    cnt = static_cast<uint16_t>((cnt + 1U) % 100000U);
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(500U));
  }
}

/* ==================== */
