/**
 * @file board_cfg.hpp
 * @brief 板级实例配置：本板有哪些外设实例、绑定哪些 CubeMX 句柄、参数是什么
 *
 * @details
 *
 * 【板级四个文件的分工】
 *
 *   | 文件                  | 放什么                             | 什么时候改                     |
 *   | --------------------- | ---------------------------------- | ------------------------------ |
 *   | `hardware_config.h`   | 库的全部宏（开关/优先级/队列/超时） | 调库的行为、换板               |
 *   | `board_cfg.hpp`（本文件） | 外设实例（inline 全局变量）与句柄绑定 | 加/删外设、改量程波特率等参数   |
 *   | `board_instances.hpp` | 实例名清单（X-macro）              | **每次加实例都要同步**         |
 *   | `board_cfg.cpp`       | `board_init()`：谁先 init、谁后 init | 改初始化顺序、加设备 init       |
 *
 *   业务任务与更高层的编排在 `user/app/`，本目录只管“板子上有什么、怎么起来”。
 *
 * 【初始化时序（从复位到业务跑起来）】
 *
 *   main()
 *     → HAL_Init / SystemClock_Config
 *     → MX_GPIO_Init / MX_DMA_Init / MX_TIMx_Init / MX_USARTx_UART_Init / MX_FDCANx_Init …（CubeMX 生成）
 *        这些只**配置**外设，不启动收发
 *     → MX_FREERTOS_Init()
 *         → app_init()                       ← user/app/app_main.cpp
 *             1) system_init()               ← 库：建 sys_state、创建 sys / can_rx 任务
 *             2) board_init()                ← **本目录**：各实例 init()、设备 init()、注册 CAN 节点
 *             3) system_start()              ← 库：有发送节点才建 can_tx，然后置运行位
 *     → osKernelStart()                      调度器启动，任务才开始跑
 *
 *   所以 `board_init()` 里的“顺序”只对**初始化**有意义：此时调度器还没跑，
 *   本文件里的 `init()` 都不允许阻塞等事件、也不允许依赖别的任务。
 *
 * 【三条硬规矩（踩了就很难查）】
 *
 *   1. **串口 / SPI 实例必须放 `.dma_buffer` 段，且段名按变量唯一**
 *      H7 的 DMA1/DMA2 访问不到 ITCM / DTCM，实例里的接收/发送缓冲如果是普通全局变量
 *      （被链接到 DTCM），DMA 搬过去就是脏数据或直接卡住。CMake 配置阶段有段检查会拦。
 *
 *      段名必须写成 `.dma_buffer.<变量名>`，**不能只写 `.dma_buffer`**：实例是
 *      C++17 `inline` 变量，多个 TU 各 emit 一份弱定义，段名相同则弱定义里的数据
 *      会一起进同一个输出段（符号去重了、数据没去），表现为段里多出一份无符号的
 *      副本，或者链接器 + `--gc-sections` 剔掉真数据。按变量命名后每个变量独占一个
 *      COMDAT 段，重复副本会被正常丢弃。
 *
 *   2. **`BspUartT` 只有头文件，Transport 与缓冲尺寸随便组合**
 *      DMA 模式的 RX DMA 由 `init()` 自动改成循环模式；CubeMX 里配 Normal 也可以。
 *
 *   3. **本文件每加一个实例，`board_instances.hpp` 必须同步加名字**
 *      串口实例漏写时 `init()` 返回 BAD_ARG；CAN / SPI 实例漏写目前不报错，只是 HAL 回调不会被分发
 *      ——表现是“数据收不到”，不是“编译失败”。
 *
 * 【加一个外设实例的完整步骤（以再加一路 CAN2 为例）】
 *
 *   1. CubeMX：开 FDCAN2 的 RX FIFO0 中断，确认经典 CAN 模式，重新生成
 *   2. 本文件「外设实例」分节下面加：
 *          inline BspCanT<16, 16> bsp_can2({.hfdcan = &hfdcan2, .name = "CAN2"});
 *   3. `board_instances.hpp` 的 `ICBSP_CAN_INSTANCES` 里加 `X(bsp_can2)`
 *   4. `board_cfg.cpp` 的 `board_init()` 里加一行 `ICBSP_CHECK(bsp_can2.init() == Status::OK);`
 */

#ifndef __BOARD_CFG_HPP__
#define __BOARD_CFG_HPP__

// 下面三个生成区（includes / peripherals / devices）由 tools/integrate.py 按 .ioc 与接入选择生成，区外的内容不动。
// 手写工程直接改；改过的生成区再用 integrate.py 生成会被拒绝（先删掉或恢复）。
// CubeMX 生成的句柄头文件：**按实际用到的外设增删**。
// <ICBSP-GEN includes>
// 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
#include "bsp/bsp_series.hpp" // IWYU pragma: keep
#include "main.h"         // IWYU pragma: keep（GPIO 标签宏）
#include "fdcan.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "bsp/bsp_can.hpp"
#include "bsp/bsp_dma_buffer.hpp"
#include "bsp/bsp_dwt.hpp"
#include "bsp/bsp_gpio_exti.hpp"
#include "bsp/bsp_pwm.hpp"
#include "bsp/bsp_spi.hpp"
#include "bsp/bsp_uart.hpp"
#include "device/actuator/device_buzzer.hpp"
#include "device/input/device_key.hpp"
#include "device/remote/device_r9ds.hpp"
// </ICBSP-GEN includes 8a113e7f>

// 手写模块（不在 integrate.py 生成区内）：ST7789 SPI LCD 驱动（挂在 SPI1，TX-only）
// 这里只前置声明，避免 ICBSP 库的 .cpp（经 board_cfg.hpp / board_instances.hpp）依赖 user/module 的包含路径；
// 需要调用 lcd 接口的 .cpp（board_cfg.cpp、lcd_test.cpp）自行 include "module/lcd.hpp"。
class Lcd;

/** @brief 板级初始化：各实例 init()，实现在 board_cfg.cpp */
void board_init(void);


/* ==================== 外设实例 ==================== */
// 外设实例是 inline 全局变量：整个工程只有一份定义，任何包含本头文件的 TU 都能直接用。
//
// 为什么必须 `constexpr` 构造 + 平凡析构：inline 变量要求常量初始化，
// 否则每个包含本头文件的 .cpp 都会生成一份构造代码，还会注册 atexit。
// 需要释放资源时显式调 `deinit()`，不要写析构函数。

// <ICBSP-GEN peripherals>
// 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
/// FDCAN1：CAN 总线
inline BspCanT<16, 16> bsp_can1({.hfdcan = &hfdcan1, .name = "CAN1"});
/// FDCAN2：CAN 总线
inline BspCanT<16, 16> bsp_can2({.hfdcan = &hfdcan2, .name = "CAN2"});
/// FDCAN3：CAN 总线
inline BspCanT<16, 16> bsp_can3({.hfdcan = &hfdcan3, .name = "CAN3"});
/// USART1：串口
inline ICBSP_DMA_BUFFER(bsp_uart1) BspUartT<uart_mode::dma, 128, 128> bsp_uart1({.huart = &huart1, .mode = UartDir::TxRx, .baudrate = 115200U});
/// USART2：串口
inline BspUartT<uart_mode::it, 128, 128> bsp_uart2({.huart = &huart2, .mode = UartDir::TxRx, .baudrate = 115200U});
/// USART3：串口
inline ICBSP_DMA_BUFFER(bsp_uart3) BspUartT<uart_mode::dma, 128, 128> bsp_uart3({.huart = &huart3, .mode = UartDir::TxRx, .baudrate = 115200U});
/// UART4：串口
inline ICBSP_DMA_BUFFER(bsp_uart4) BspUartT<uart_mode::dma, 128, 128> bsp_uart4({.huart = &huart4, .mode = UartDir::TxRx, .baudrate = 115200U});
/// UART5：串口
inline BspUartT<uart_mode::it, 128, 128> bsp_uart5({.huart = &huart5, .mode = UartDir::TxRx, .baudrate = 100000U});
/// UART7：串口
inline ICBSP_DMA_BUFFER(bsp_uart7) BspUartT<uart_mode::dma, 128, 128> bsp_uart7({.huart = &huart7, .mode = UartDir::TxRx, .baudrate = 921600U});
/// UART8：串口
inline ICBSP_DMA_BUFFER(bsp_uart8) BspUartT<uart_mode::dma, 128, 128> bsp_uart8({.huart = &huart8, .mode = UartDir::TxRx, .baudrate = 115200U});
/// UART9：串口
inline ICBSP_DMA_BUFFER(bsp_uart9) BspUartT<uart_mode::dma, 128, 128> bsp_uart9({.huart = &huart9, .mode = UartDir::TxRx, .baudrate = 115200U});
/// USART10：串口
inline ICBSP_DMA_BUFFER(bsp_uart10) BspUartT<uart_mode::dma, 128, 128> bsp_uart10({.huart = &huart10, .mode = UartDir::TxRx, .baudrate = 921600U});
/// SPI2：SPI 主机
inline BspSpi bsp_spi2({.hspi = &hspi2, .use_dma = false, .dma_threshold = 16U});
/// TIM1_CH1：PWM 通道
inline BspPwm bsp_pwm_tim1_ch1({.htim = &htim1, .channel = TIM_CHANNEL_1, .timer_clk_hz = 275000000UL, .prescaler = 24U, .period = 10000U});
/// TIM1_CH3：PWM 通道
inline BspPwm bsp_pwm_tim1_ch3({.htim = &htim1, .channel = TIM_CHANNEL_3, .timer_clk_hz = 275000000UL, .prescaler = 24U, .period = 10000U});
/// TIM2_CH1：PWM 通道
inline BspPwm bsp_pwm_tim2_ch1({.htim = &htim2, .channel = TIM_CHANNEL_1, .timer_clk_hz = 275000000UL, .prescaler = 24U, .period = 10000U});
/// TIM2_CH3：PWM 通道
inline BspPwm bsp_pwm_tim2_ch3({.htim = &htim2, .channel = TIM_CHANNEL_3, .timer_clk_hz = 275000000UL, .prescaler = 24U, .period = 10000U});
/// TIM12_CH2：PWM 通道
inline BspPwm bsp_pwm_tim12_ch2({.htim = &htim12, .channel = TIM_CHANNEL_2, .timer_clk_hz = 275000000UL, .prescaler = 23U, .period = 1999U});
/// KEY：GPIO 中断输入
inline BspGpioExti bsp_exti_KEY({.port = KEY_GPIO_Port, .pin = KEY_Pin});

/// 调试打印串口：USART1
#define ICBSP_UART_PRINT_ENABLE 1
#define print_uart(...) bsp_uart1.printf(__VA_ARGS__)
// </ICBSP-GEN peripherals 97d59e60>

// 手写外设（不占生成区）：SPI1 给 ST7789 LCD 用，只发不收（CubeMX: 2LINES_TXONLY + SPI1_TX DMA）。
// use_dma=true 时实例必须放 .dma_buffer（BspSpi 的发送弹跳缓冲要被 DMA 访问）。
inline ICBSP_DMA_BUFFER(bsp_spi1) BspSpi bsp_spi1({.hspi = &hspi1, .use_dma = true, .dma_threshold = 16U, .tx_only = true});


/* ==================== */
/* ==================== 设备实例 ==================== */
// 设备层：包装外设，提供“按物理量”的接口；不拥有下面的外设实例。
// 顺序要求：设备必须在本文件里外设实例之后定义，并且在 board_init() 里外设 init() 之后 init()。

// <ICBSP-GEN devices>
// 由 tools/integrate.py 按 .ioc 与接入选择生成：要改就改选择后重新运行；手改本区会被检测到、拒绝覆盖
/// r9ds：R9DS 遥控接收机（SBUS）
extern DeviceR9dsT<decltype(bsp_uart5)> r9ds;
/// key：按键（EXTI，短按 / 长按）
extern DeviceKeyT<decltype(bsp_exti_KEY)> key;
/// buzzer：无源蜂鸣器
extern DeviceBuzzer buzzer;
// </ICBSP-GEN devices aef8611e>

/// lcd：ST7789 240×280 SPI LCD（挂在 SPI1：PB3 SCK / PD7 MOSI / PE15 CS，手写模块，不占生成区）
extern Lcd lcd;

/* ==================== */

#endif // __BOARD_CFG_HPP__
