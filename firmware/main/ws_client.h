/*
 * ws_client.h — WebSocket client task (presence stream)
 */
#ifndef WS_CLIENT_H
#define WS_CLIENT_H

/**
 * Task entry point.  Consumes presence_queue and streams
 * JSON over WebSocket at ≥10 Hz.
 */
void ws_task(void *arg);

#endif /* WS_CLIENT_H */
