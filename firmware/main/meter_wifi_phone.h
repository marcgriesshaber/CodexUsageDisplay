#pragma once

#include <stdbool.h>
#include <stddef.h>

#define METER_WIFI_PHONE_TEXT_CAPACITY 224
#define METER_WIFI_PHONE_USERNAME "meter"
#define METER_WIFI_PHONE_INSTRUCTIONS "Join Wi-Fi: %s\nHotspot password:\n%s\nESP SoftAP Provisioning app\nSecurity 2 / user: " METER_WIFI_PHONE_USERNAME "\nProof of possession:\n%s\nEnter home Wi-Fi within 3 min."

// Call only after a physical confirmation on the display.
bool meter_wifi_phone_request(void);
// Closes the session; does not undo a credential write already authorized by DHCP.
void meter_wifi_phone_cancel(void);
// Active or pending; when capacity is nonzero, writes bounded display-only text.
bool meter_wifi_phone_info(char *text, size_t capacity);
