#pragma once

#include <stdint.h>

namespace backlight {
constexpr uint32_t BRIGHT_READING = 0;
constexpr uint32_t DARK_READING = 1900;
constexpr uint32_t MIN_DUTY = 100;
constexpr uint32_t MAX_DUTY = 2048;

class ReadingAverage {
 public:
  uint32_t update(uint16_t reading) {
    sum_ -= samples_[next_];
    samples_[next_] = reading;
    sum_ += reading;
    next_ = (next_ + 1) % SAMPLE_COUNT;
    if (count_ < SAMPLE_COUNT) ++count_;
    return sum_ / count_;
  }

 private:
  static constexpr uint32_t SAMPLE_COUNT = 50;
  uint16_t samples_[SAMPLE_COUNT] = {};
  uint32_t next_ = 0;
  uint32_t count_ = 0;
  uint32_t sum_ = 0;
};

inline uint32_t dutyForReading(uint32_t reading) {
  if (reading <= BRIGHT_READING) return MAX_DUTY;
  if (reading >= DARK_READING) return MIN_DUTY;
  return MAX_DUTY - (reading - BRIGHT_READING) * (MAX_DUTY - MIN_DUTY) /
                    (DARK_READING - BRIGHT_READING);
}
}
