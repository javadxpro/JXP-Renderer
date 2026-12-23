/*
 * Build-time path overrides for jxp-mgr / jxp-ctl.
 * The Magisk module build defines JXP_MODULE_DIR; host tests define a tmp dir.
 */
#ifndef JXP_PATHS_H
#define JXP_PATHS_H

#include "jxp_common.h"

#ifndef JXP_MODULE_DIR
#define JXP_MODULE_DIR "/data/adb/modules/jxp_renderer"
#endif
#ifndef JXP_STATE_DIR_OVERRIDE
#define JXP_STATE_DIR_OVERRIDE JXP_STATE_DIR
#endif

#define JXP_BIN_DIR    JXP_MODULE_DIR "/bin"
#define JXP_SHIM64     JXP_MODULE_DIR "/system/lib64/libjxp_renderer.so"
#define JXP_SHIM32     JXP_MODULE_DIR "/system/lib/libjxp_renderer.so"
#define JXP_INJECT_SH  JXP_BIN_DIR "/jxp-inject.sh"
#define JXP_CFG_FILE   JXP_STATE_DIR_OVERRIDE "/config.json"
#define JXP_CFG_TMPL   JXP_MODULE_DIR "/jxp/config.json"

#endif /* JXP_PATHS_H */
