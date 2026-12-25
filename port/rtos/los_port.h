/* RTOS types for los.h (FreeRTOS + lwIP, or the firmware's own port). */
#ifndef LOS_PORT_H
#define LOS_PORT_H

#define LOS_RTOS	1	/* callers size thread stacks to what they use */

/* h is the OS mutex handle, NULL until created. A mutex set up with
 * LOS_MUTEX_INITIALIZER (no los_mutex_init call) is created on its first
 * lock. rec is non-zero for a recursive mutex. */
typedef struct {
	void *volatile h;
	int rec;
} los_mutex_t;
#define LOS_MUTEX_INITIALIZER	{ NULL, 0 }

/* The lwIP wake channel is loopback UDP: a datagram may be dropped. */
#define LOS_WAKE_RELIABLE	0

#endif
