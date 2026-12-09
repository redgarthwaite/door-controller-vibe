/*
 * mqtt_task.h — MQTT client: credentials up, commands down, door state
 */
#ifndef MQTT_TASK_H
#define MQTT_TASK_H

/**
 * Task entry point.  Connects to the broker, sets up LWT,
 * publishes credentials, subscribes to commands, and
 * bridges door state.
 */
void mqtt_client_task(void *arg);

/**
 * Publish current door state ("locked" or "unlocked" with remaining).
 * Called by door_task whenever the state changes.
 * Thread-safe (uses the shared MQTT client under a mutex).
 */
void mqtt_publish_door_state(const char *state_json);

#endif /* MQTT_TASK_H */
