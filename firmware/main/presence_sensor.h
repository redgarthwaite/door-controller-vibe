/*
 * presence_sensor.h — LD2410C mmWave UART driver & FreeRTOS task
 */
#ifndef PRESENCE_SENSOR_H
#define PRESENCE_SENSOR_H

/**
 * Task entry point.  Reads LD2410C binary frames from UART,
 * parses distance/state/energy, and pushes presence_data_t
 * into presence_queue at ~10+ Hz.
 *
 * Parameter: NULL (uses globals from app_events.h).
 */
void presence_task(void *arg);

#endif /* PRESENCE_SENSOR_H */
