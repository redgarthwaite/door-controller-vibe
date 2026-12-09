/*
 * door_lock.h — Door strike (LED) control task
 */
#ifndef DOOR_LOCK_H
#define DOOR_LOCK_H

/**
 * Task entry point.  Waits on door_event_group for GRANT, DENY,
 * or MANUAL events and drives the LED accordingly.
 */
void door_task(void *arg);

#endif /* DOOR_LOCK_H */
