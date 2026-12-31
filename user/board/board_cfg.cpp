/**
 * @file board_cfg.cpp
 * @brief `board_init()`：把 board_cfg.hpp 里的实例按正确顺序逐个 init()
 *
 * @details
 *
 * 【本文件只放一件事】`board_init()` 的函数体。
 *   实例都定义在 `board_cfg.hpp`（inline 全局变量），配置和流程分开：
 *     - 加外设 / 改参数  → `board_cfg.hpp` + `board_instances.hpp`
 *     - 改顺序 / 加设备  → 本文件
 *
 * 【为什么每行都 ICBSP_CHECK】
 *   `init()` 返回非 OK 说明硬件或参数不对（CubeMX 没生成句柄、DMA 没配、实例没写进清单、CAN 起不来、
 *   芯片 ID 读不到…）。`ICBSP_CHECK(x.init() == Status::OK)` 总会求值（不要写进 configASSERT：断言可能被定义成空），
 *   失败就地停机，`fault_record` 会记下**代码行号**，
 *   一眼能看出是哪一路；继续跑下去只会在半初始化的系统上产生更难查的现象。
 *   想改成“降级运行”也可以，但那样必须在 sys_state 里记错误：
 *     `if (bsp_uart4.init() != Status::OK) { (void)sys_state.error(Status::IO_ERROR); }`
 *   这样 `system_start()` 才知道有子系统挂了（它的 waiting 逻辑依赖 sys_state）。
 *
 * 【顺序有讲究（本文件的顺序不能乱）】
 *   1. 计时基准 `bsp_dwt` 由库在 `system_init()` 里初始化，宿主不用管
 *   2. 总线与外设（CAN / UART / SPI / PWM）之间没有依赖，按 `board_cfg.hpp` 的定义顺序写即可
 *   3. **设备放在它用的总线之后**：
 *      - CAN 设备（DjiMotor、DmMotor）要往 `CanRxNodeT` / `CanTxNodeT` 里注册，并挂到总线的状态节点下
 *      - 串口设备（R9DS、Emm_V5 组）、SPI 设备（BMI088）、PWM 设备（舵机、蜂鸣器）同理，放在各自的外设之后
 *   4. 全部在 `system_start()` 之前：`can_tx_task` 按“有没有发送节点”决定建不建，运行态之后再注册节点会被拒绝
 */

#include "board_cfg.hpp"
#include "adc.h"                          // hadc1（五向键 ADC：PA5/ADC1_INP19）
#include "device/screen/dm_lcd.hpp"       // DmLcd 定义（ICBSP 设备）
#include "service/system/fault_record.hpp" // ICBSP_CHECK

#include "FreeRTOS.h" // IWYU pragma: keep (configASSERT)


/* ==================== 设备实例（构造不是 constexpr，定义在这里，board_cfg.hpp 里 extern） ==================== */
// <ICBSP-GEN devices>
// 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
/// r9ds：R9DS 遥控接收机（SBUS）
DeviceR9dsT<decltype(bsp_uart5)> r9ds(bsp_uart5);
/// key：按键（EXTI，短按 / 长按）
DeviceKeyT<decltype(bsp_exti_KEY)> key(bsp_exti_KEY, {.active_low = true, .debounce_ms = 15U, .long_press_ms = 1000U});
/// buzzer：无源蜂鸣器
DeviceBuzzer buzzer(bsp_pwm_tim12_ch2);
// </ICBSP-GEN devices 0d1a84e3>

/// lcd：DM-MC02 ST7789 240×280 LCD + 五向键 ADC
/// - LCD：SPI1 TX-only + SPI1_TX DMA（PB3 SCK / PD7 MOSI / PE15 CS / PD10 DC / PB11 RES / PB10 BLK）
/// - 五向键：PA5 = ADC1_INP19（12-bit；init() 会覆盖采样时间并校准）
/// 和 BspUart DMA 实例一样手动放 .dma_buffer：DmLcd::_buf 是刷屏发送缓冲，放 AXI SRAM 后 BspSpi 可零拷贝直接 DMA。
ICBSP_DMA_BUFFER(lcd) DmLcd lcd(bsp_spi1, {
  .cs       = {LCD_CS_GPIO_Port, LCD_CS_Pin},
  .dc       = {LCD_DC_GPIO_Port, LCD_DC_Pin},
  .res      = {LCD_RES_GPIO_Port, LCD_RES_Pin},
  .blk      = {LCD_BLK_GPIO_Port, LCD_BLK_Pin},
  .rotation = DmLcd::Rotation::LANDSCAPE_CCW,
  .hadc     = &hadc1,
});
/* ==================== */

/* ==================== 设备 EXTI 处理函数（生成的设备用到 EXTI 时在这里生成；库的 HAL_GPIO_EXTI_Callback 按引脚交给 BspGpioExti） ==================== */
// <ICBSP-GEN callbacks>
// 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
// </ICBSP-GEN callbacks acb74ce2>
/* ==================== */

void board_init(void)
{
  // ① 计时基准 `bsp_dwt` 已由 `system_init()` 内部 init()，这里不再重复初始化。

  // ② 总线与外设、生成的设备：失败会停在对应行号，fault_record 里能看到是哪一路。
  // <ICBSP-GEN init>
  // 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
  ICBSP_CHECK(bsp_can1.init() == Status::OK);
  ICBSP_CHECK(bsp_can2.init() == Status::OK);
  ICBSP_CHECK(bsp_can3.init() == Status::OK);
  ICBSP_CHECK(bsp_uart1.init() == Status::OK);
  ICBSP_CHECK(bsp_uart2.init() == Status::OK);
  ICBSP_CHECK(bsp_uart3.init() == Status::OK);
  ICBSP_CHECK(bsp_uart4.init() == Status::OK);
  ICBSP_CHECK(bsp_uart5.init() == Status::OK);
  ICBSP_CHECK(bsp_uart7.init() == Status::OK);
  ICBSP_CHECK(bsp_uart8.init() == Status::OK);
  ICBSP_CHECK(bsp_uart9.init() == Status::OK);
  ICBSP_CHECK(bsp_uart10.init() == Status::OK);
  ICBSP_CHECK(bsp_spi2.init() == Status::OK);
  ICBSP_CHECK(bsp_pwm_tim1_ch1.init() == Status::OK);
  ICBSP_CHECK(bsp_pwm_tim1_ch3.init() == Status::OK);
  ICBSP_CHECK(bsp_pwm_tim2_ch1.init() == Status::OK);
  ICBSP_CHECK(bsp_pwm_tim2_ch3.init() == Status::OK);
  ICBSP_CHECK(bsp_pwm_tim12_ch2.init() == Status::OK);
  ICBSP_CHECK(bsp_exti_KEY.init() == Status::OK);
  ICBSP_CHECK(r9ds.init() == Status::OK);
  ICBSP_CHECK(key.init() == Status::OK);
  // </ICBSP-GEN init cbe0fecb>

  // ③ 手写的设备（不由 integrate.py 生成的）写在这里，生成区之外：包装上面已 init 的外设。蜂鸣器只是包了一个 PWM 通道，没有额外 init()。
  //
  //    bsp_spi1 是 LCD 用的 SPI1 总线（TX-only + TX DMA）：BspSpi::init() 只建锁/信号量，不发起 HAL 传输，
  //    放在调度器启动前没问题（和 bsp_spi2.init() 一样）。
  ICBSP_CHECK(bsp_spi1.init() == Status::OK);
  //
  //    LCD 本身不在这里 init()：board_init() 跑在调度器启动前，system_init() 建任务后 BASEPRI 会挡住
  //    HAL 时基中断，BspSpi 的超时会失效；改由 lcd_test_task 在调度器启动后调用 lcd.init()。
  //
  //    例如（示例，按实际设备打开）：
  //      ICBSP_CHECK(chassis_lf.init() == Status::OK);   // DjiMotor<DjiMotorType::M3508, ...>（CAN）
  //      ICBSP_CHECK(yaw_motor.init() == Status::OK);    // DmMotor<...>（CAN，达妙）
  //      ICBSP_CHECK(servo_yaw.init() == Status::OK);    // DeviceServo（PWM 舵机）
  //      ICBSP_CHECK(stepper.init() == Status::OK);      // DeviceEmmv5GroupT<...>（串口，张大头 Emm_V5 步进）
  //
  //    它们必须在所用总线的 init() 之后、system_start() 之前（原因见文件头第 3、4 条）。
  //    CAN 设备 init() 返回 FULL 通常意味着节点名额不够：
  //    去 hardware_config.h 加大 ICBSP_CAN_RX_NODE_MAX / ICBSP_CAN_TX_NODE_MAX。
}
