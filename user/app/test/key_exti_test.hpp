/**
 * @file key_exti_test.hpp
 * @brief 按键 EXTI 测试任务：短按 / 长按用不同音调发声
 *
 * @details 默认不创建；需要时在 `app_main.cpp` 里 `xTaskCreate()`。
 *          依赖 `board_cfg.hpp` 里的 `key`（`DeviceKeyT<BspGpioExti>`）与
 *          `buzzer`（挂在 TIM12_CH2 的 `DeviceBuzzer`）。
 *
 * @note 任务每 20 ms 调一次 `key.update()`：短按 3 kHz 60 ms，长按 800 Hz 300 ms，
 *       按下本身只在调试串口打一行。用来确认 EXTI 的边沿、消抖与长短按判定。
 */

#ifndef __KEY_EXTI_TEST_HPP__
#define __KEY_EXTI_TEST_HPP__


/* ==================== 任务入口 ==================== */

/**
 * @brief 按键测试任务：轮询按键事件并驱动蜂鸣器
 * @param argument 未使用（NULL）
 */
void key_exti_test_task(void *argument);

/* ==================== */

#endif // __KEY_EXTI_TEST_HPP__
