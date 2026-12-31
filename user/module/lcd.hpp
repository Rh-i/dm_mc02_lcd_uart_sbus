/**
 * @file lcd.hpp
 * @author Rh
 * @brief ST7789/ILI9341 类 240×280 SPI LCD 驱动 —— 纯 C++ 类（底层走 BspSpi 的 TX-only 接口）
 * @version 0.3
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2026
 *
 * @details 移植自 ICBSP 旧历史里的 User/Device/lcd.{hpp,cpp}（2026-08-13，原作者 Rh）。
 *          按《DM-MC-Board02 使用说明书》第 14 节 LCD 扩展接口，本板 LCD 挂在 SPI1（TX-only）上：
 *            SCK=PB3、MOSI=PD7、CS=PE15、DC=PD10、RES=PB11、BLK=PB10（MISO=PB4 未用）。
 *          SPI1 由 CubeMX 配成 2LINES_TXONLY、34.375 MHz（+ SPI1_TX DMA + SPI1 中断）；发送走 BspSpi 的
 *          tx_only 接口（lock / transmit_locked / unlock），CS、DC 仍由本类控制。
 *
 * @note 实例化与初始化
 *
 *       // board_cfg.hpp / board_cfg.cpp：全局实例，绑定 SPI1 总线
 *       inline ICBSP_DMA_BUFFER(bsp_spi1) BspSpi bsp_spi1({.hspi = &hspi1, .use_dma = true, .tx_only = true});
 *       ICBSP_DMA_BUFFER(lcd) Lcd lcd(bsp_spi1); // 对象放 .dma_buffer，_buf 才能被 DMA 零拷贝直接读
 *       // board_init() 里先 ICBSP_CHECK(bsp_spi1.init() == Status::OK);
 *       // 在任务上下文（调度器启动后）调用；此时 HAL_GetTick 才走，BspSpi 的超时有效
 *       if (lcd.init() != Status::OK) { ... }  // 处理失败
 *
 * @note 使用示例：
 *
 *   lcd.fill(0, 0, Lcd::WIDTH, Lcd::HEIGHT, Lcd::BLACK);
 *   lcd.show_string(88, 10, "TASK_1", Lcd::WHITE, Lcd::BLACK, 24, 0);
 *
 * @note 总线互斥由 BspSpi 的 lock/unlock 负责；但本类对同一任务不可重入，也约定只在显示任务里调用，
 *       不能在中断里调用。若以后 SPI1 上再挂别的设备，共用同一个 BspSpi 实例即可。
 * @note 显示方向由 Lcd::ROTATION（本头文件）编译期选定，同时决定 WIDTH/HEIGHT、MADCTL 与行列偏移；
 *       当前为 LANDSCAPE_CCW（画面相对竖屏逆时针转 90°，逻辑分辨率 280x240），改动后需重新编译。
 */

#ifndef __LCD_HPP__
#define __LCD_HPP__

#include <stddef.h>
#include <stdint.h>

#include "service/system/status_code.hpp"


class BspSpi; ///< 本类只持有引用；定义在 bsp/bsp_spi.hpp


/**
 * @brief LCD 驱动类（ST7789/ILI9341 类 240x280 面板，硬件 SPI；逻辑分辨率由 ROTATION 决定）
 */
class Lcd
{
public:
  /**
   * @brief 显示方向：画面相对“竖屏正放”（PORTRAIT）的旋转方向
   *
   * @note 每项对应 ST7789 MADCTL（0x36）与面板在 240x320 GRAM 中的 20 像素偏移：
   *       - PORTRAIT      : MADCTL=0xC0（MY|MX），240x280，x 偏移 0、y 偏移 20（改动前的竖屏方向）
   *       - LANDSCAPE_CCW : MADCTL=0x60（MX|MV），280x240，x 偏移 20、y 偏移 0（画面逆时针转 90°）
   *       - PORTRAIT_180  : MADCTL=0x00，240x280，x 偏移 0、y 偏移 20（画面转 180°）
   *       - LANDSCAPE_CW  : MADCTL=0xA0（MY|MV），280x240，x 偏移 20、y 偏移 0（画面顺时针转 90°）
   *       偏移由 address_set() 自动加上；改方向只需改 ROTATION 后重新编译。
   */
  enum class Rotation : uint8_t
  {
    PORTRAIT      = 0, ///< 竖屏：画面正放（与改动前一致）
    LANDSCAPE_CCW = 1, ///< 横屏：画面逆时针旋转 90°
    PORTRAIT_180  = 2, ///< 竖屏：画面旋转 180°
    LANDSCAPE_CW  = 3, ///< 横屏：画面顺时针旋转 90°
  };

  ///< 当前显示方向（编译期配置；lcd_test 的布局按横屏 280x240 设计）
  static constexpr Rotation ROTATION = Rotation::LANDSCAPE_CCW;

  ///< 是否横屏（与 MADCTL 的 MV 位一致，决定 WIDTH/HEIGHT）
  static constexpr bool IS_LANDSCAPE =
      (ROTATION == Rotation::LANDSCAPE_CCW) || (ROTATION == Rotation::LANDSCAPE_CW);

  static constexpr uint16_t WIDTH  = IS_LANDSCAPE ? 280U : 240U; ///< 当前方向下逻辑宽度（像素）
  static constexpr uint16_t HEIGHT = IS_LANDSCAPE ? 240U : 280U; ///< 当前方向下逻辑高度（像素）

  /** 常用颜色（RGB565） */
  enum class Color : uint16_t
  {
    WHITE      = 0xFFFF,
    BLACK      = 0x0000,
    BLUE       = 0x001F,
    BRED       = 0xF81F,
    GRED       = 0xFFE0,
    GBLUE      = 0x07FF,
    RED        = 0xF800,
    MAGENTA    = 0xF81F,
    GREEN      = 0x07E0,
    CYAN       = 0x7FFF,
    YELLOW     = 0xFFE0,
    BROWN      = 0xBC40,
    BRRED      = 0xFC07,
    GRAY       = 0x8430,
    DARKBLUE   = 0x01CF,
    LIGHTBLUE  = 0x7D7C,
    GRAYBLUE   = 0x5458,
    LIGHTGREEN = 0x841F,
    LGRAY      = 0xC618,
    LGRAYBLUE  = 0xA651,
    LBBLUE     = 0x2B12,
  };

  /**
   * @brief 颜色便捷常量（等价于 Color::XXX）
   *
   * @note enum class 的枚举值不注入外层作用域，
   *       这里提供与枚举值同名的类内常量，使调用处可写 Lcd::BLACK 而非 Lcd::Color::BLACK。
   */
  static constexpr Color WHITE      = Color::WHITE;
  static constexpr Color BLACK      = Color::BLACK;
  static constexpr Color BLUE       = Color::BLUE;
  static constexpr Color BRED       = Color::BRED;
  static constexpr Color GRED       = Color::GRED;
  static constexpr Color GBLUE      = Color::GBLUE;
  static constexpr Color RED        = Color::RED;
  static constexpr Color MAGENTA    = Color::MAGENTA;
  static constexpr Color GREEN      = Color::GREEN;
  static constexpr Color CYAN       = Color::CYAN;
  static constexpr Color YELLOW     = Color::YELLOW;
  static constexpr Color BROWN      = Color::BROWN;
  static constexpr Color BRRED      = Color::BRRED;
  static constexpr Color GRAY       = Color::GRAY;
  static constexpr Color DARKBLUE   = Color::DARKBLUE;
  static constexpr Color LIGHTBLUE  = Color::LIGHTBLUE;
  static constexpr Color GRAYBLUE   = Color::GRAYBLUE;
  static constexpr Color LIGHTGREEN = Color::LIGHTGREEN;
  static constexpr Color LGRAY      = Color::LGRAY;
  static constexpr Color LGRAYBLUE  = Color::LGRAYBLUE;
  static constexpr Color LBBLUE     = Color::LBBLUE;

  /**
   * @brief 构造：绑定 LCD 所在的 SPI 总线（不拥有总线，总线需先 init()）
   * @param spi 已配置为 tx_only 的 BspSpi（本板为 board_cfg.hpp 里的 bsp_spi1）
   * @note 全局实例放在 board_cfg.cpp，board_cfg.hpp 里 extern；只做赋值，不访问硬件。
   */
  explicit Lcd(BspSpi &spi) : _spi(spi)
  {
  }

  // 只做单实例使用，禁止拷贝
  Lcd(const Lcd &)            = delete;
  Lcd &operator=(const Lcd &) = delete;

  /**
   * @brief LCD 初始化（复位、背光、寄存器配置）
   * @return OK=初始化完成；NOT_INIT=BspSpi 或 SPI1 句柄还没初始化；其他=SPI 传输失败
   * @note 应在调度器启动后的任务里调用（不要在 board_init() 里调用：调度器启动前 BASEPRI 会挡住
   *       HAL 时基中断，HAL_GetTick() 不递增，BspSpi 的 100 ms 超时不会生效）。
   *       可重复调用；失败时 _inited 保持 false。
   */
  Status init();

  /** @brief init() 是否成功过 */
  bool is_initialized() const
  {
    return _inited;
  }

  /**
   * @brief 指定区域填充颜色（[x0, x1) × [y0, y1)，超出屏幕的部分自动裁掉）
   * @param x0 区域左上角 x 坐标
   * @param y0 区域左上角 y 坐标
   * @param x1 区域右下角 x 坐标（不含）
   * @param y1 区域右下角 y 坐标（不含）
   * @param color 填充颜色（RGB565，可用 Lcd::WHITE 等枚举）
   */
  void fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, Color color);

  /**
   * @brief 画点
   * @param x 点 x 坐标
   * @param y 点 y 坐标
   * @param color 点的颜色（RGB565）
   */
  void draw_point(uint16_t x, uint16_t y, Color color);

  /**
   * @brief 画线（Bresenham 直线）
   * @param x1 起点 x 坐标
   * @param y1 起点 y 坐标
   * @param x2 终点 x 坐标
   * @param y2 终点 y 坐标
   * @param color 线条颜色（RGB565）
   */
  void draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, Color color);

  /**
   * @brief 画矩形（四条边）
   * @param x1 左上角 x 坐标
   * @param y1 左上角 y 坐标
   * @param x2 右下角 x 坐标
   * @param y2 右下角 y 坐标
   * @param color 边框颜色（RGB565）
   */
  void draw_rectangle(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, Color color);

  /**
   * @brief 画圆（中点画圆法，仅描边不填充）
   * @param x0 圆心 x 坐标
   * @param y0 圆心 y 坐标
   * @param r  半径（像素）
   * @param color 圆周颜色（RGB565）
   */
  void draw_circle(uint16_t x0, uint16_t y0, uint8_t r, Color color);

  /**
   * @brief 显示单个 ASCII 字符
   * @param x 字符左上角 x 坐标
   * @param y 字符左上角 y 坐标
   * @param num 字符（ASCII 码，如 'A'、'1'；只支持 32~126）
   * @param fc  前景色（字符笔画颜色，RGB565）
   * @param bc  背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32（字宽 = 字高一半）
   * @param mode 0=非叠加（画前景也画背景），1=叠加（只画前景点，保留原背景）
   */
  void show_char(uint16_t x, uint16_t y, uint8_t num, Color fc, Color bc, uint8_t sizey, uint8_t mode);

  /**
   * @brief 显示字符串（'\0' 结尾，自动横向排开）
   * @param x 首字符左上角 x 坐标
   * @param y 首字符左上角 y 坐标
   * @param s 字符串指针
   * @param fc 前景色（RGB565）
   * @param bc 背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32
   * @param mode 0=非叠加，1=叠加
   */
  void show_string(uint16_t x, uint16_t y, const char *s, Color fc, Color bc, uint8_t sizey, uint8_t mode);

  /**
   * @brief 显示无符号整数（高位不足补空格）
   * @param x 首字符左上角 x 坐标
   * @param y 首字符左上角 y 坐标
   * @param num 要显示的数字
   * @param len 显示总位数（超过实际位数时高位补空格）
   * @param fc 前景色（RGB565）
   * @param bc 背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32
   */
  void show_int_num(uint16_t x, uint16_t y, uint16_t num, uint8_t len, Color fc, Color bc, uint8_t sizey);

  /**
   * @brief 显示带符号浮点数（负数带 '-'，正数前导空格对齐）
   * @param x 首字符左上角 x 坐标（符号位列）
   * @param y 首字符左上角 y 坐标
   * @param num 要显示的浮点数（|num| < 2.1e9 / 10^decimal，超出或 NaN / inf 不绘制）
   * @param len 整数部分显示位数（1~9，不足补空格；整数部分超出时只显示低 len 位）
   * @param decimal 小数位数（0~9）
   * @param fc 前景色（RGB565）
   * @param bc 背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32
   * @note 显示宽度 = 符号位 + len 位整数 + '.' + decimal 位小数；先填 bc 清掉旧值再绘制。
   */
  void show_float_num(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey);

  /**
   * @brief 显示非负浮点数（无符号位，保留符号列空白，与 show_float_num 右移一位对齐）
   * @param x 首字符左上角 x 坐标（符号位列，保持空白）
   * @param y 首字符左上角 y 坐标
   * @param num 要显示的浮点数（应 >= 0；负数按绝对值显示）
   * @param len 整数部分显示位数（1~9，不足补空格）
   * @param decimal 小数位数（0~9）
   * @param fc 前景色（RGB565）
   * @param bc 背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32
   */
  void show_float_num1(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey);

  /**
   * @brief 显示十六进制数字（大写，高位不足补空格）
   * @param x 首字符左上角 x 坐标
   * @param y 首字符左上角 y 坐标
   * @param num 要显示的数值
   * @param len 显示总位数（hex 位数）
   * @param fc 前景色（RGB565）
   * @param bc 背景色（RGB565）
   * @param sizey 字高，仅支持 12 / 16 / 24 / 32
   */
  void show_hex_num(uint16_t x, uint16_t y, uint16_t num, uint8_t len, Color fc, Color bc, uint8_t sizey);

  /**
   * @brief 显示图片（RGB565 双字节像素，大端）
   * @param x 图片左上角 x 坐标
   * @param y 图片左上角 y 坐标
   * @param length 图片长度（x 方向像素数）
   * @param width  图片宽度（y 方向像素数）
   * @param pic 图片数据（每像素 2 字节，大端 RGB565）
   */
  void show_picture(uint16_t x, uint16_t y, uint16_t length, uint16_t width, const uint8_t pic[]);

private:
  /* ==================== 私有实现 ==================== */

  /** @brief 发送一个命令及其参数（命令阶段 DC=0，参数阶段 DC=1；一次片选内完成，内部经 _spi） */
  Status write_command_params(uint8_t cmd, const uint8_t *params, size_t len);

  /** @brief 发送一段像素 / 数据（DC=1；一次片选内完成，内部经 _spi） */
  Status write_data(const uint8_t *data, size_t len);

  /** @brief 设置显示区域地址范围（根据屏幕方向） */
  void address_set(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2);

  /** @brief show_float_num / show_float_num1 的公共实现（show_sign = false 时保留符号列空白） */
  void show_fixed(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimal, Color fc, Color bc, uint8_t sizey, bool show_sign);

  /** @brief 求幂 */
  static uint32_t mypow(uint8_t m, uint8_t n);

  static constexpr size_t BUF_SIZE = 1024U; ///< 像素发送缓冲（一次 512 个 RGB565 像素）

  bool    _inited = false;      ///< init() 是否成功过
  uint8_t _buf[BUF_SIZE] = {};  ///< 批量发送缓冲（fill / show_char / show_picture 用；Lcd 实例应放 .dma_buffer 以零拷贝 DMA）
  BspSpi &_spi;                 ///< 绑定的 SPI 总线（tx_only，SPI1）

  /* ==================== */
};

#endif // __LCD_HPP__
