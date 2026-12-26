/*
 * JXP-Renderer — Vulkan entry point trampolines.
 *
 * Split into its own translation unit because the generated stubs have the
 * same names as a few intercepted functions; keeping them apart avoids
 * duplicate definitions inside one object file.
 *
 * These are the symbols an app may resolve directly from libvulkan.so instead
 * of going through vkGetInstanceProcAddr/vkGetDeviceProcAddr. Each one forwards
 * to the real driver resolved by absolute path (see jxp_resolve_vk).
 */
#include <string.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#include "jxp_shim.h"

#ifndef JXP_EXPORT
#define JXP_EXPORT __attribute__((visibility("default")))
#endif

/* Direct present interception: some engines (Unity/UE with ADR, and the
 * Android PIPA path) call vkQueuePresentKHR directly instead of through
 * vkGetDeviceProcAddr. */
static VkResult jxp_present_thunk(VkQueue queue, const VkPresentInfoKHR *pPresentInfo) {
    typedef VkResult (VKAPI_PTR *fn)(VkQueue, const VkPresentInfoKHR *);
    static fn real = NULL;
    if (!real) real = (fn)jxp_resolve_vk("vkQueuePresentKHR");
    jxp_maybe_reload_config();
    if (g_settings.active && g_settings.frame_pacing && g_settings.target_fps > 0)
        jxp_frame_pace(g_settings.target_fps);
    if (!real) return VK_ERROR_UNKNOWN;
    return real(queue, pPresentInfo);
}

JXP_EXPORT VkResult VKAPI_CALL vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pPresentInfo) {
    return jxp_present_thunk(queue, pPresentInfo);
}

/* vkGetInstanceProcAddr / vkGetDeviceProcAddr are defined in libjxp_renderer.c
 * (they carry the vkQueuePresentKHR wrap); everything else is generated. */
#include "gen_vulkan.inc"
