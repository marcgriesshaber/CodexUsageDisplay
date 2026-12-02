#pragma once

#include "esp_netif.h"

// Advertise and answer DNS only on the private setup interface.
void meter_setup_dns_start(esp_netif_t *ap);
void meter_setup_dns_stop(void);
