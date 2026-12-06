#ifndef _HTOOL_H_
#define _HTOOL_H_
#include <time.h>
#include <stdint.h>


static inline int64_t time_now_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}



#endif