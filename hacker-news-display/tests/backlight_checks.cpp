#include "../src/backlight.h"
#include <assert.h>
#include <stdio.h>

int main() {
  backlight::ReadingAverage average;
  assert(average.update(1000) == 1000);
  for (int i = 0; i < 100; ++i) assert(average.update(1000) == 1000);
  assert(average.update(0) == 980);
  for (int i = 0; i < 49; ++i) average.update(1000);
  assert(average.update(1000) == 1000);
  for (int i = 0; i < 50; ++i) average.update(1900);
  assert(average.update(1900) == 1900);
  for (int i = 0; i < 50; ++i) average.update(0);
  assert(average.update(0) == 0);

  backlight::ReadingAverage noisy;
  for (int i = 0; i < 50; ++i) noisy.update(i % 2 == 0 ? 0 : 1900);
  for (int i = 0; i < 200; ++i)
    assert(noisy.update(i % 2 == 0 ? 0 : 1900) == 950);

  assert(backlight::dutyForReading(0) == 2048);
  assert(backlight::dutyForReading(950) == 1074);
  assert(backlight::dutyForReading(1900) == 100);
  assert(backlight::dutyForReading(4095) == 100);
  assert(backlight::dutyForReading(1840) < backlight::dutyForReading(750));
  assert(backlight::dutyForReading(750) < backlight::dutyForReading(0));
  for (uint32_t reading = 1; reading <= 4095; ++reading) {
    uint32_t duty = backlight::dutyForReading(reading);
    assert(duty >= 100 && duty <= 2048);
    assert(duty <= backlight::dutyForReading(reading - 1));
  }
  puts("Backlight running average, range and dimming checks passed.");
}
