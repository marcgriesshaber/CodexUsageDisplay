#include "meter_setup_dns.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

static atomic_bool running;
static atomic_bool stopping;
static const char *TAG = "setup_dns";

static size_t dns_reply(uint8_t *packet, size_t length)
{
    // One ordinary question. Do not follow compression pointers in input.
    if (length < 17 || (packet[2] & 0xf8) || packet[4] != 0 || packet[5] != 1) return 0;
    size_t end = 12;
    while (end < length && packet[end]) {
        size_t label = packet[end];
        if (label > 63 || end + label + 1 >= length) return 0;
        end += label + 1;
    }
    if (end + 5 > length || end > 267 || packet[end + 3] != 0 || packet[end + 4] != 1) return 0;
    bool ipv4 = packet[end + 1] == 0 && packet[end + 2] == 1;
    end += 5;
    packet[2] = 0x84;
    memset(packet + 3, 0, 9);
    packet[5] = 1;
    if (!ipv4) return end;
    packet[7] = 1;
    static const uint8_t answer[] = {
        0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 0, 0, 4, 192, 168, 4, 1,
    };
    memcpy(packet + end, answer, sizeof(answer));
    return end + sizeof(answer);
}

static void dns_task(void *argument)
{
    int fd = (int)(intptr_t)argument;
    uint8_t packet[512];
    while (!atomic_load(&stopping)) {
        struct sockaddr_in peer = {0};
        socklen_t address_length = sizeof(peer);
        int received = recvfrom(fd, packet, sizeof(packet), 0, (struct sockaddr *)&peer, &address_length);
        if (received <= 0 || (ntohl(peer.sin_addr.s_addr) & 0xffffff00U) != 0xc0a80400U) continue;
        size_t length = dns_reply(packet, received);
        if (length) sendto(fd, packet, length, 0, (struct sockaddr *)&peer, address_length);
    }
    close(fd);
    atomic_store(&running, false);
    vTaskDelete(NULL);
}

void meter_setup_dns_start(esp_netif_t *ap)
{
    if (!ap || atomic_load(&running)) return;
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        ESP_LOGW(TAG, "Cannot create captive DNS socket");
        return;
    }
    struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(0xc0a80401U),
    };
    const struct timeval timeout = { .tv_usec = 250000 };
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        ESP_LOGW(TAG, "Cannot bind captive DNS to the setup network");
        close(fd);
        return;
    }

    atomic_store(&stopping, false);
    atomic_store(&running, true);
    if (xTaskCreate(dns_task, "setup_dns", 2560, (void *)(intptr_t)fd, 4, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Cannot allocate captive DNS task");
        atomic_store(&running, false);
        close(fd);
        return;
    }
    esp_netif_dns_info_t dns = { .ip = { .type = ESP_IPADDR_TYPE_V4, .u_addr.ip4.addr = address.sin_addr.s_addr } };
    esp_netif_dhcps_stop(ap);
    const uint8_t offer_dns = 1;
    esp_err_t option = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER,
                                             (void *)&offer_dns, sizeof(offer_dns));
    esp_err_t set_dns = esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns);
    esp_err_t restart = esp_netif_dhcps_start(ap);
    if (option != ESP_OK || set_dns != ESP_OK || restart != ESP_OK) {
        ESP_LOGW(TAG, "Cannot advertise captive DNS (option %s, DNS %s, DHCP %s)",
                 esp_err_to_name(option), esp_err_to_name(set_dns), esp_err_to_name(restart));
    } else {
        ESP_LOGI(TAG, "Captive DNS advertised by setup DHCP");
    }
}

void meter_setup_dns_stop(void)
{
    atomic_store(&stopping, true);
    while (atomic_load(&running)) vTaskDelay(pdMS_TO_TICKS(20));
}
