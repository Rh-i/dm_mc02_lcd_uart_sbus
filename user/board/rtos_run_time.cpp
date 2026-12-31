#include <stdint.h>

#include "bsp/bsp_dwt.hpp" // bsp_dwt.get_cycles()：64 位、回绕已展开的 CPU 周期计数


extern "C" uint64_t icbsp_rtos_run_time_counter(void)
{
  return bsp_dwt.get_cycles();
}
