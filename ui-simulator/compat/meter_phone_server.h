#pragma once
#include <stdbool.h>
void meter_phone_begin(void);
void meter_phone_status(char url[160], char code[5], char message[96]);
void meter_phone_cancel(void);
void meter_phone_forget(void);
