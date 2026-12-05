// Definitions for the bridge's generic shared state (declared in
// bridge_internal.h).
#include "bridge_internal.h"

int g_mem = -1;
uintptr_t g_module = 0;

pthread_mutex_t g_world_mutex = PTHREAD_MUTEX_INITIALIZER;
