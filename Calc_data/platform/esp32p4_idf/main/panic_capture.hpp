#pragma once
#include <Arduino.h>
namespace dentaku::diagnostic {
void beginPanicCapture();
void printPreviousPanic(Print &output);
}
