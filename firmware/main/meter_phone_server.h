#pragma once
#include <stdbool.h>

/* Display-thread entry points; only physical UI events may begin or approve. */
void meter_phone_begin(void);
void meter_phone_status(char url[160], char code[7], char message[96]);
bool meter_phone_approve(const char *code);
void meter_phone_cancel(void);
