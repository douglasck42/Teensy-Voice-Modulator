#include <Arduino.h>

#include "ToolSpinner.h"

void toolspin_begin() {
  analogWriteResolution(TOOL_PWM_RESOLUTION_BITS);

  pinMode(SPINNER_1_PWM_PIN, OUTPUT);
  pinMode(SPINNER_2_PWM_PIN, OUTPUT);

  analogWriteFrequency(SPINNER_1_PWM_PIN, TOOL_PWM_FREQUENCY_HZ);
  analogWriteFrequency(SPINNER_2_PWM_PIN, TOOL_PWM_FREQUENCY_HZ);

  analogWrite(SPINNER_1_PWM_PIN, 0);
  analogWrite(SPINNER_2_PWM_PIN, 0);

  printf("Tool Spinner PWM Output Initialized: %d Hz, %d bits\n", TOOL_PWM_FREQUENCY_HZ, TOOL_PWM_RESOLUTION_BITS);
  printf("Spinner 1 PWM Pin: %d\n", SPINNER_1_PWM_PIN);
  printf("Spinner 2 PWM Pin: %d\n", SPINNER_2_PWM_PIN);
  
}

