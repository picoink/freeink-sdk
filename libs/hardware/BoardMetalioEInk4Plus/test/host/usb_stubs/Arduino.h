#pragma once

constexpr int OUTPUT = 1, LOW = 0, HIGH = 1;
void pinMode(int pin, int mode);
void digitalWrite(int pin, int level);
void delay(unsigned ms);
