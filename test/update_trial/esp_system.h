#pragma once
// The restart calls the update code makes: the handlers a planned restart runs and a crash does not.
#include "esp_partition.h"

typedef void (*shutdown_handler_t)(void);
esp_err_t esp_register_shutdown_handler(shutdown_handler_t handler);
esp_err_t esp_unregister_shutdown_handler(shutdown_handler_t handler);
