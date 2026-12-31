#include "module/lcd.hpp"

#include "module/lcd_font.hpp" // 字库数据（namespace lcd_font）
#include "main.h"            // LCD_* 引脚宏（CS=PE15、DC=PD10、RES=PB11、BLK=PB10）
#include "bsp/bsp_dwt.hpp"   // 复位 / Sleep Out 延时（ICBSP 的计时基准）
#include "bsp/bsp_spi.hpp"   // BspSpi（TX-only：lock / transmit_locked / unlock）

/* ==================== 编译期配置 ==================== */

///< BspSpi 取锁 / 每段传输超时（ms）：SPI1 34.375 MHz 下 1 KB 约 0.24 ms，100 ms 足够
static constexpr uint32_t k_spi_timeout_ms = 100U;

///< 面板在 ST7789 240x320 GRAM 中的偏移（240x280 面板上下各空 20 行）：
///< 竖屏加在行地址（y）上；横屏行列交换后加在列地址（x）上
static constexpr uint16_t k_panel_offset = 20U;

// 显示方向不在这里配置：统一由 lcd.hpp 的 Lcd::ROTATION 决定，
// 好让 Lcd::WIDTH / Lcd::HEIGHT 与 MADCTL、address_set() 的偏移使用同一份配置。

/* ==================== */


/* ==================== 底层读写 ==================== */

/**
 * @brief 发送一个命令及其参数（一次片选内完成：命令阶段 DC=0，参数阶段 DC=1）
 *
 * @note 发送走 BspSpi 的 tx_only 接口（轮询 / DMA 按长度自动选）；CS、DC 由本类控制，
 *       整个 CS 有效区间持有 BspSpi 总线锁。失败时也会拉高 DC/CS 并放锁。
 */
Status Lcd::write_command_params(uint8_t cmd, const uint8_t *params, size_t len)
{
  Status st = _spi.lock(k_spi_timeout_ms);
  if (st != Status::OK)
  {
    return st;
  }

  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_DC_GPIO_Port, LCD_DC_Pin, GPIO_PIN_RESET);
  st = _spi.transmit_locked(&cmd, 1U, k_spi_timeout_ms);
  if (st == Status::OK && params != nullptr && len > 0U)
  {
    HAL_GPIO_WritePin(LCD_DC_GPIO_Port, LCD_DC_Pin, GPIO_PIN_SET);
    st = _spi.transmit_locked(params, len, k_spi_timeout_ms);
  }
  HAL_GPIO_WritePin(LCD_DC_GPIO_Port, LCD_DC_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
  _spi.unlock();
  return st;
}

/**
 * @brief 发送一段像素 / 数据（DC=1；一次片选内完成）
 */
Status Lcd::write_data(const uint8_t *data, size_t len)
{
  if (data == nullptr || len == 0U)
  {
    return Status::BAD_ARG;
  }

  Status st = _spi.lock(k_spi_timeout_ms);
  if (st != Status::OK)
  {
    return st;
  }

  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LCD_DC_GPIO_Port, LCD_DC_Pin, GPIO_PIN_SET);
  st = _spi.transmit_locked(data, len, k_spi_timeout_ms);
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
  _spi.unlock();
  return st;
}

/**
 * @brief 设置显示区域地址范围（按 Lcd::IS_LANDSCAPE 处理行列交换与 20 像素偏移）
 */
void Lcd::address_set(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
  uint8_t params[4];
  if (!IS_LANDSCAPE)
  {
    // 竖屏：列地址（0x2A）对应面板 240 列，不加偏移；行地址（0x2B）对应 320 行，加 20 行偏移
    params[0] = static_cast<uint8_t>(x1 >> 8);
    params[1] = static_cast<uint8_t>(x1 & 0xFFU);
    params[2] = static_cast<uint8_t>(x2 >> 8);
    params[3] = static_cast<uint8_t>(x2 & 0xFFU);
    (void)write_command_params(0x2A, params, 4U); // 列地址设置

    const uint16_t ya = static_cast<uint16_t>(y1 + k_panel_offset);
    const uint16_t yb = static_cast<uint16_t>(y2 + k_panel_offset);
    params[0] = static_cast<uint8_t>(ya >> 8);
    params[1] = static_cast<uint8_t>(ya & 0xFFU);
    params[2] = static_cast<uint8_t>(yb >> 8);
    params[3] = static_cast<uint8_t>(yb & 0xFFU);
    (void)write_command_params(0x2B, params, 4U); // 行地址设置
  }
  else
  {
    // 横屏：MV=1 后列地址（0x2A）对应面板 320 行，加 20 行偏移；行地址（0x2B）对应 240 列，不加偏移
    const uint16_t xa = static_cast<uint16_t>(x1 + k_panel_offset);
    const uint16_t xb = static_cast<uint16_t>(x2 + k_panel_offset);
    params[0] = static_cast<uint8_t>(xa >> 8);
    params[1] = static_cast<uint8_t>(xa & 0xFFU);
    params[2] = static_cast<uint8_t>(xb >> 8);
    params[3] = static_cast<uint8_t>(xb & 0xFFU);
    (void)write_command_params(0x2A, params, 4U); // 列地址设置

    params[0] = static_cast<uint8_t>(y1 >> 8);
    params[1] = static_cast<uint8_t>(y1 & 0xFFU);
    params[2] = static_cast<uint8_t>(y2 >> 8);
    params[3] = static_cast<uint8_t>(y2 & 0xFFU);
    (void)write_command_params(0x2B, params, 4U); // 行地址设置
  }
  (void)write_command_params(0x2C, nullptr, 0U); // 储存器写
}

/* ==================== */


/* ==================== 绘图 ==================== */

/**
 * @brief 指定区域填充颜色（[x0, x1) × [y0, y1)）
 */
void Lcd::fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, Color color)
{
  if (x1 > WIDTH)
  {
    x1 = WIDTH;
  }
  if (y1 > HEIGHT)
  {
    y1 = HEIGHT;
  }
  if (x0 >= x1 || y0 >= y1)
  {
    return;
  }

  address_set(x0, y0, static_cast<uint16_t>(x1 - 1U), static_cast<uint16_t>(y1 - 1U)); // 设置显示范围

  const uint16_t c  = static_cast<uint16_t>(color);
  const uint8_t  hi = static_cast<uint8_t>(c >> 8);
  const uint8_t  lo = static_cast<uint8_t>(c & 0xFFU);
  size_t         used = 0U;
  for (uint16_t y = y0; y < y1; ++y)
  {
    for (uint16_t x = x0; x < x1; ++x)
    {
      _buf[used++] = hi;
      _buf[used++] = lo;
      if (used >= BUF_SIZE)
      {
        (void)write_data(_buf, used);
        used = 0U;
      }
    }
  }
  if (used > 0U)
  {
    (void)write_data(_buf, used);
  }
}

/**
 * @brief 画点
 */
void Lcd::draw_point(uint16_t x, uint16_t y, Color color)
{
  if (x >= WIDTH || y >= HEIGHT)
  {
    return;
  }
  address_set(x, y, x, y); // 设置光标位置
  const uint16_t c = static_cast<uint16_t>(color);
  const uint8_t  px[2] = {static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c & 0xFFU)};
  (void)write_data(px, 2U);
}

/**
 * @brief 画线（Bresenham）
 */
void Lcd::draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, Color color)
{
  uint16_t t;
  int      xerr = 0, yerr = 0, delta_x, delta_y, distance;
  int      incx, incy, uRow, uCol;

  delta_x = x2 - x1; // 计算坐标增量
  delta_y = y2 - y1;
  uRow    = x1; // 画线起点坐标
  uCol    = y1;
  if (delta_x > 0)
    incx = 1; // 设置单步方向
  else if (delta_x == 0)
    incx = 0; // 垂直线
  else
  {
    incx    = -1;
    delta_x = -delta_x;
  }
  if (delta_y > 0)
    incy = 1;
  else if (delta_y == 0)
    incy = 0; // 水平线
  else
  {
    incy    = -1;
    delta_y = -delta_y;
  }
  if (delta_x > delta_y)
    distance = delta_x; // 选取基本增量坐标轴
  else
    distance = delta_y;
  for (t = 0; t < distance + 1; t++)
  {
    draw_point(static_cast<uint16_t>(uRow), static_cast<uint16_t>(uCol), color); // 画点
    xerr += delta_x;
    yerr += delta_y;
    if (xerr > distance)
    {
      xerr -= distance;
      uRow += incx;
    }
    if (yerr > distance)
    {
      yerr -= distance;
      uCol += incy;
    }
  }
}

/**
 * @brief 画矩形（四条边）
 */
void Lcd::draw_rectangle(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, Color color)
{
  draw_line(x1, y1, x2, y1, color);
  draw_line(x1, y1, x1, y2, color);
  draw_line(x1, y2, x2, y2, color);
  draw_line(x2, y1, x2, y2, color);
}

/**
 * @brief 画圆（中点画圆法）
 */
void Lcd::draw_circle(uint16_t x0, uint16_t y0, uint8_t r, Color color)
{
  int a = 0, b = r;
  while (a <= b)
  {
    draw_point(static_cast<uint16_t>(x0 - b), static_cast<uint16_t>(y0 - a), color);
    draw_point(static_cast<uint16_t>(x0 + b), static_cast<uint16_t>(y0 - a), color);
    draw_point(static_cast<uint16_t>(x0 - a), static_cast<uint16_t>(y0 + b), color);
    draw_point(static_cast<uint16_t>(x0 - a), static_cast<uint16_t>(y0 - b), color);
    draw_point(static_cast<uint16_t>(x0 + b), static_cast<uint16_t>(y0 + a), color);
    draw_point(static_cast<uint16_t>(x0 + a), static_cast<uint16_t>(y0 - b), color);
    draw_point(static_cast<uint16_t>(x0 + a), static_cast<uint16_t>(y0 + b), color);
    draw_point(static_cast<uint16_t>(x0 - b), static_cast<uint16_t>(y0 + a), color);
    a++;
    if ((a * a + b * b) > (r * r)) // 判断要画的点是否过远
    {
      b--;
    }
  }
}

/* ==================== */


/* ==================== 字符与字符串 ==================== */

/**
 * @brief 显示单个字符
 */
void Lcd::show_char(uint16_t x, uint16_t y, uint8_t num, Color fc, Color bc, uint8_t sizey, uint8_t mode)
{
  if (sizey != 12U && sizey != 16U && sizey != 24U && sizey != 32U)
  {
    return;
  }
  if (num < ' ' || num > '~') // 字库只有 ASCII 32~126
  {
    return;
  }

  const uint8_t sizex         = static_cast<uint8_t>(sizey / 2U);
  const uint8_t bytes_per_row = static_cast<uint8_t>((sizex + 7U) / 8U);
  const uint8_t idx           = static_cast<uint8_t>(num - ' ');

  const uint8_t *font = nullptr;
  if (sizey == 12U)
  {
    font = &lcd_font::ascii_1206[idx][0]; // 6x12 字体
  }
  else if (sizey == 16U)
  {
    font = &lcd_font::ascii_1608[idx][0]; // 8x16 字体
  }
  else if (sizey == 24U)
  {
    font = &lcd_font::ascii_2412[idx][0]; // 12x24 字体
  }
  else
  {
    font = &lcd_font::ascii_3216[idx][0]; // 16x32 字体
  }

  address_set(x, y, static_cast<uint16_t>(x + sizex - 1U), static_cast<uint16_t>(y + sizey - 1U)); // 设置光标位置
  if (mode == 0U) // 非叠加模式：整块字符一次写出去
  {
    size_t used = 0U;
    for (uint8_t r = 0U; r < sizey; ++r)
    {
      for (uint8_t c = 0U; c < sizex; ++c)
      {
        const bool     on    = ((font[r * bytes_per_row + (c / 8U)] >> (c % 8U)) & 0x01U) != 0U;
        const uint16_t color = static_cast<uint16_t>(on ? fc : bc);
        _buf[used++]         = static_cast<uint8_t>(color >> 8);
        _buf[used++]         = static_cast<uint8_t>(color & 0xFFU);
      }
    }
    (void)write_data(_buf, used);
  }
  else // 叠加模式：只画前景点，保留原背景
  {
    for (uint8_t r = 0U; r < sizey; ++r)
    {
      for (uint8_t c = 0U; c < sizex; ++c)
      {
        if (((font[r * bytes_per_row + (c / 8U)] >> (c % 8U)) & 0x01U) != 0U)
        {
          draw_point(static_cast<uint16_t>(x + c), static_cast<uint16_t>(y + r), fc);
        }
      }
    }
  }
}

/**
 * @brief 显示字符串
 */
void Lcd::show_string(uint16_t x, uint16_t y, const char *s, Color fc, Color bc, uint8_t sizey, uint8_t mode)
{
  if (s == nullptr)
  {
    return;
  }
  while (*s != '\0')
  {
    show_char(x, y, static_cast<uint8_t>(*s), fc, bc, sizey, mode);
    x = static_cast<uint16_t>(x + sizey / 2U);
    s++;
  }
}

/**
 * @brief 求幂
 */
uint32_t Lcd::mypow(uint8_t m, uint8_t n)
{
  uint32_t result = 1;
  while (n--)
    result *= m;
  return result;
}

/**
 * @brief 显示整数
 */
void Lcd::show_int_num(uint16_t x, uint16_t y, uint16_t num, uint8_t len, Color fc, Color bc, uint8_t sizey)
{
  uint8_t t, temp;
  uint8_t enshow = 0;
  uint8_t sizex  = static_cast<uint8_t>(sizey / 2U);
  for (t = 0; t < len; t++)
  {
    temp = static_cast<uint8_t>((num / mypow(10, static_cast<uint8_t>(len - t - 1U))) % 10U);
    if (enshow == 0 && t < (len - 1))
    {
      if (temp == 0)
      {
        show_char(static_cast<uint16_t>(x + t * sizex), y, ' ', fc, bc, sizey, 0);
        continue;
      }
      else
        enshow = 1;
    }
    show_char(static_cast<uint16_t>(x + t * sizex), y, static_cast<uint8_t>(temp + 48U), fc, bc, sizey, 0);
  }
}

/**
 * @brief 显示十六进制数字
 */
void Lcd::show_hex_num(uint16_t x, uint16_t y, uint16_t num, uint8_t len, Color fc, Color bc, uint8_t sizey)
{
  uint8_t    t, temp;
  uint8_t    enshow      = 0;
  uint8_t    sizex       = static_cast<uint8_t>(sizey / 2U);
  const char hex_chars[] = "0123456789ABCDEF";
  for (t = 0; t < len; t++)
  {
    temp = static_cast<uint8_t>((num / mypow(16, static_cast<uint8_t>(len - t - 1U))) % 16U);
    if (enshow == 0 && t < (len - 1))
    {
      if (temp == 0)
      {
        show_char(static_cast<uint16_t>(x + t * sizex), y, ' ', fc, bc, sizey, 0);
        continue;
      }
      else
        enshow = 1;
    }
    show_char(static_cast<uint16_t>(x + t * sizex), y, static_cast<uint8_t>(hex_chars[temp]), fc, bc, sizey, 0);
  }
}

/**
 * @brief 显示带符号浮点数
 */
void Lcd::show_float_num(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey)
{
  show_fixed(x, y, num, len, decimal, fc, bc, sizey, true);
}

/**
 * @brief 显示正浮点数（保留符号列空白，右移一位与 show_float_num 对齐）
 */
void Lcd::show_float_num1(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey)
{
  show_fixed(x, y, num, len, decimal, fc, bc, sizey, false);
}

/**
 * @brief show_float_num / show_float_num1 的公共实现
 *
 * @note 先按字段宽度填 bc 清旧值，再逐字符画：符号位（可选）+ len 位整数（前导空格）+ '.' + decimal 位小数。
 *       放大值用 int64 计算并四舍五入，避免旧驱动 int16 溢出；整数部分超出 len 位时只显示低 len 位。
 */
void Lcd::show_fixed(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey, bool show_sign)
{
  if (sizey != 12U && sizey != 16U && sizey != 24U && sizey != 32U)
  {
    return;
  }
  if (len < 1U || len > 9U || decimal > 9U)
  {
    return;
  }

  const double scale  = static_cast<double>(mypow(10U, decimal));
  const double scaled = static_cast<double>(num) * scale;
  if (!(scaled > -2147483648.0 && scaled < 2147483648.0)) // NaN / inf / 超出可显示范围
  {
    return;
  }
  const int64_t value    = static_cast<int64_t>((scaled >= 0.0) ? (scaled + 0.5) : (scaled - 0.5));
  const bool    negative = value < 0;
  const uint64_t abs_val = negative ? static_cast<uint64_t>(-value) : static_cast<uint64_t>(value);

  const uint32_t scale_u = mypow(10U, decimal);
  uint32_t       int_part = static_cast<uint32_t>(abs_val / scale_u);
  const uint32_t frac_part = static_cast<uint32_t>(abs_val % scale_u);
  if (int_part >= mypow(10U, len))
  {
    int_part %= mypow(10U, len); // 超出 len 位只显示低 len 位（兼容旧驱动截断行为）
  }

  const uint8_t sizex      = static_cast<uint8_t>(sizey / 2U);
  const uint8_t total_cols = static_cast<uint8_t>(len + decimal + 2U); // 符号位 + 整数位 + '.' + 小数位

  // 清掉整个字段（含符号列）
  fill(x, y, static_cast<uint16_t>(x + static_cast<uint16_t>(total_cols) * sizex + 1U),
       static_cast<uint16_t>(y + sizey + 1U), bc);

  if (show_sign)
  {
    show_char(x, y, negative ? '-' : ' ', fc, bc, sizey, 0U);
  }

  // 整数部分：len 位，前导补空格；全部为 0 时至少显示一个 '0'
  bool started = false;
  for (uint8_t i = 0U; i < len; ++i)
  {
    const uint32_t div   = mypow(10U, static_cast<uint8_t>(len - 1U - i));
    const uint8_t  digit = static_cast<uint8_t>((int_part / div) % 10U);
    const uint16_t cx    = static_cast<uint16_t>(x + static_cast<uint16_t>(1U + i) * sizex);
    if (digit != 0U || started || i == static_cast<uint8_t>(len - 1U))
    {
      started = true;
      show_char(cx, y, static_cast<uint8_t>('0' + digit), fc, bc, sizey, 0U);
    }
    else
    {
      show_char(cx, y, ' ', fc, bc, sizey, 0U);
    }
  }

  // 小数点与小数部分
  show_char(static_cast<uint16_t>(x + static_cast<uint16_t>(1U + len) * sizex), y, '.', fc, bc, sizey, 0U);
  for (uint8_t j = 0U; j < decimal; ++j)
  {
    const uint32_t div   = mypow(10U, static_cast<uint8_t>(decimal - 1U - j));
    const uint8_t  digit = static_cast<uint8_t>((frac_part / div) % 10U);
    show_char(static_cast<uint16_t>(x + static_cast<uint16_t>(2U + len + j) * sizex), y,
              static_cast<uint8_t>('0' + digit), fc, bc, sizey, 0U);
  }
}

/**
 * @brief 显示图片
 */
void Lcd::show_picture(uint16_t x, uint16_t y, uint16_t length, uint16_t width, const uint8_t pic[])
{
  if (pic == nullptr || length == 0U || width == 0U)
  {
    return;
  }

  address_set(x, y, static_cast<uint16_t>(x + length - 1U), static_cast<uint16_t>(y + width - 1U));

  size_t used = 0U;
  size_t k    = 0U;
  for (uint16_t i = 0; i < length; ++i)
  {
    for (uint16_t j = 0; j < width; ++j)
    {
      _buf[used++] = pic[k * 2U];
      _buf[used++] = pic[k * 2U + 1U];
      k++;
      if (used >= BUF_SIZE)
      {
        (void)write_data(_buf, used);
        used = 0U;
      }
    }
  }
  if (used > 0U)
  {
    (void)write_data(_buf, used);
  }
}

/* ==================== */


/* ==================== 初始化 ==================== */

/**
 * @brief LCD 初始化（复位、背光、寄存器配置）
 */
Status Lcd::init()
{
  if (!_spi.is_initialized() || _spi.get_handle() == nullptr || _spi.get_handle()->Instance == nullptr)
  {
    return Status::NOT_INIT;
  }
  _inited = false;

  // 片选空闲拉高、DC 拉高（MX_GPIO_Init 里 LCD_CS 初始是低电平）
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(LCD_DC_GPIO_Port, LCD_DC_Pin, GPIO_PIN_SET);

  // 复位：低 10 ms → 高 120 ms（ST7789 要求复位释放后约 120 ms 再发 Sleep Out）；打开背光
  HAL_GPIO_WritePin(LCD_RES_GPIO_Port, LCD_RES_Pin, GPIO_PIN_RESET);
  bsp_dwt.delay_ms(10.0);
  HAL_GPIO_WritePin(LCD_RES_GPIO_Port, LCD_RES_Pin, GPIO_PIN_SET);
  bsp_dwt.delay_ms(120.0);
  HAL_GPIO_WritePin(LCD_BLK_GPIO_Port, LCD_BLK_Pin, GPIO_PIN_SET);
  bsp_dwt.delay_ms(10.0);

  Status st = Status::OK;
  auto   send = [&](uint8_t cmd, const uint8_t *params, size_t len) {
    if (st == Status::OK)
    {
      st = write_command_params(cmd, params, len);
    }
  };

  // ************* Start Initial Sequence **********//
  send(0x11, nullptr, 0U); // Sleep out
  bsp_dwt.delay_ms(120.0);

  // 显示方向：MADCTL 位序 MY(0x80) | MX(0x40) | MV(0x20) | ML(0x10) | RGB(0x08) | MH(0x04)；
  // ML/MH 保持 0（刷新方向），RGB=0（RGB 顺序）。方向定义见 lcd.hpp 的 Lcd::Rotation。
  uint8_t madctl = 0x00U;
  switch (ROTATION)
  {
    case Rotation::PORTRAIT:      madctl = 0xC0U; break; // MY|MX：竖屏正放（改动前的方向）
    case Rotation::LANDSCAPE_CCW: madctl = 0x60U; break; // MX|MV：画面逆时针转 90°
    case Rotation::PORTRAIT_180:  madctl = 0x00U; break; // 竖屏倒置（与 PORTRAIT 相差 180°）
    case Rotation::LANDSCAPE_CW:  madctl = 0xA0U; break; // MY|MV：画面顺时针转 90°
  }
  send(0x36, &madctl, 1U);

  const uint8_t pixfmt = 0x05U; // 16 bit/pixel（RGB565）
  send(0x3A, &pixfmt, 1U);

  const uint8_t b2[] = {0x0CU, 0x0CU, 0x00U, 0x33U, 0x33U};
  send(0xB2, b2, sizeof(b2));

  const uint8_t b7 = 0x35U;
  send(0xB7, &b7, 1U);

  const uint8_t bb = 0x32U; // Vcom=1.35V
  send(0xBB, &bb, 1U);

  const uint8_t c2 = 0x01U;
  send(0xC2, &c2, 1U);

  const uint8_t c3 = 0x15U; // GVDD=4.8V
  send(0xC3, &c3, 1U);

  const uint8_t c4 = 0x20U; // VDV, 0x20:0v
  send(0xC4, &c4, 1U);

  const uint8_t c6 = 0x0FU; // 0x0F:60Hz
  send(0xC6, &c6, 1U);

  const uint8_t d0[] = {0xA4U, 0xA1U};
  send(0xD0, d0, sizeof(d0));

  const uint8_t e0[] = {0xD0U, 0x08U, 0x0EU, 0x09U, 0x09U, 0x05U, 0x31U,
                        0x33U, 0x48U, 0x17U, 0x14U, 0x15U, 0x31U, 0x34U};
  send(0xE0, e0, sizeof(e0));

  const uint8_t e1[] = {0xD0U, 0x08U, 0x0EU, 0x09U, 0x09U, 0x15U, 0x31U,
                        0x33U, 0x48U, 0x17U, 0x14U, 0x15U, 0x31U, 0x34U};
  send(0xE1, e1, sizeof(e1));

  send(0x21, nullptr, 0U); // 反显打开
  send(0x29, nullptr, 0U); // Display on
  bsp_dwt.delay_ms(20.0);

  if (st != Status::OK)
  {
    return st;
  }
  _inited = true;
  return Status::OK;
}

/* ==================== */
