/*
 * Config loader / resolver for JXP-Renderer.
 *
 * Reads the JSON config (JXP_CONFIG_PATH) and resolves the effective
 * per-package render settings. The shim polls this on an mtime change.
 */
#ifndef JXP_CONFIG_H
#define JXP_CONFIG_H

#include "json.h"
#include "jxp_common.h"

/* Load + parse a config file. Returns tree (caller frees) or NULL. */
jxp_json_t *jxp_config_load(const char *path);

/* Extract global settings. */
void jxp_config_global(const jxp_json_t *root, jxp_global_t *out);

/* Resolve effective settings for `pkg`. out->active == 0 => passthrough. */
void jxp_config_resolve(const jxp_json_t *root, const char *pkg, jxp_settings_t *out);

/* True if the global master switch is enabled (cheap check). */
int jxp_config_global_enabled(const jxp_json_t *root);

#endif /* JXP_CONFIG_H */
