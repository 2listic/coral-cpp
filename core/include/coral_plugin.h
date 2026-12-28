#pragma once

/**
 * @file
 * C entry points exported by a Coral C++ plugin.
 *
 * The CLI loads one module and calls coral_plugin_name(), coral_load_plugin()
 * and, after successful initialization, coral_unload_plugin(). Build the
 * plugin against the same shared core and configuration as the host.
 * See the [workflow contract v1](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md)
 * for the public interface published by the workflow backend.
 */

#if defined(_WIN32)
#  define CORAL_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#  define CORAL_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#include "coral_logger.h"

/**
 * Register the plugin's types and operations. Return zero on success.
 * @param subjson JSON text for the native document's plugin field. Copy
 * any settings needed after the call.
 * @param logger Host logger for coral_log.h. Store it in coral_active_logger
 * and set coral_active_plugin_name to coral_plugin_name() for logging.
 * The host owns the logger and links slog.
 */
CORAL_PLUGIN_EXPORT int
coral_load_plugin(const char *subjson, const CoralLogger *logger);

/** Release plugin resources after the CLI has cleared the registry. */
CORAL_PLUGIN_EXPORT void
coral_unload_plugin();

/** Return the plugin name as a persistent, null-terminated string. */
CORAL_PLUGIN_EXPORT const char *
coral_plugin_name();
