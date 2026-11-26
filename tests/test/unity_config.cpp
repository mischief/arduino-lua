// Unity output for the tests. It replaces the one PlatformIO generates,
// which calls Serial.end() when the tests finish. Where Serial is the
// chip's own USB port, as on the ESP32-S3, that turns USB off and drops
// output still in the buffer.

#include "unity_config.h"

#ifdef ARDUINO

#include <Arduino.h>

void unityOutputStart(unsigned long baud) { Serial.begin(baud); }
void unityOutputChar(unsigned int c) { Serial.write(c); }
void unityOutputFlush(void) { Serial.flush(); }
void unityOutputComplete(void) { Serial.flush(); }

#else

#include <stdio.h>

void unityOutputStart(unsigned long baud) { (void)baud; }
void unityOutputChar(unsigned int c) { putchar(c); }
void unityOutputFlush(void) { fflush(stdout); }
void unityOutputComplete(void) { fflush(stdout); }

#endif
