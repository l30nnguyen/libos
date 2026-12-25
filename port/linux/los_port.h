/* Linux (POSIX) types for los.h. */
#ifndef LOS_PORT_H
#define LOS_PORT_H

#include <pthread.h>

typedef pthread_mutex_t los_mutex_t;
#define LOS_MUTEX_INITIALIZER	PTHREAD_MUTEX_INITIALIZER

/* The wake channel (a pipe) never loses a wake. */
#define LOS_WAKE_RELIABLE	1

#endif
