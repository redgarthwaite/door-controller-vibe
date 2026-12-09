/*
 * wifi_manager.h — Wi-Fi STA with auto-reconnect
 */
#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include "esp_err.h"

/**
 * Initialise Wi-Fi in STA mode and begin connecting.
 * Sets bits in wifi_event_group on success/failure.
 * Returns ESP_OK once the event handlers are registered.
 */
esp_err_t wifi_manager_init(void);

#endif /* WIFI_MANAGER_H */
