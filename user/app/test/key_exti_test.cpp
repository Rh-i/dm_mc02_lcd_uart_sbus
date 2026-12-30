#include "test/key_exti_test.hpp"

#include "board_cfg.hpp"                // key / buzzer / print_uart
#include "service/system/system.hpp"    // sys_state

#include "FreeRTOS.h" // IWYU pragma: keep
#include "task.h"

using KeyEvent = DeviceKeyT<decltype(bsp_exti_KEY)>::Event;

void key_exti_test_task(void *argument)
{
  (void)argument;
  sys_state.wait_running();

  TickType_t wake = xTaskGetTickCount();
  for (;;)
  {
    switch (key.update())
    {
      case KeyEvent::PRESS:
        print_uart("[key] press\r\n");
        break;

      case KeyEvent::SHORT:
        print_uart("[key] short -> 3 kHz 60 ms\r\n");
        buzzer.beep(3000U, 60U); // 短按：高音、一声短促
        break;

      case KeyEvent::LONG:
        print_uart("[key] long -> 800 Hz 300 ms\r\n");
        buzzer.beep(800U, 300U); // 长按：低音、一声长
        break;

      default:
        break;
    }

    vTaskDelayUntil(&wake, pdMS_TO_TICKS(20U));
  }
}
