#pragma once
#include <pthread.h>
/* Models ESP-IDF newlib's zero-initialized, lazily initialized lock. */
typedef struct { int unused; } _lock_t;
extern pthread_mutex_t host_storage_lock;
static inline void _lock_acquire(_lock_t *l) { (void)l; pthread_mutex_lock(&host_storage_lock); }
static inline void _lock_release(_lock_t *l) { (void)l; pthread_mutex_unlock(&host_storage_lock); }
