#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ file IO */
static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

jxp_json_t *jxp_config_load(const char *path) {
    char *txt = read_file(path);
    if (!txt) return NULL;
    jxp_json_t *root = jxp_json_parse(txt);
    free(txt);
    return root;
}

/* ------------------------------------------------------------- global/defaults */
void jxp_config_global(const jxp_json_t *root, jxp_global_t *out) {
    memset(out, 0, sizeof(*out));
    out->enabled = 1;
    out->log_level = JXP_LOGLEVEL_WARN;
    out->def_target_fps = 60;
    out->def_scale = 0.75f;
    out->def_sharpen = 0.3f;
    if (!root) return;
    const jxp_json_t *g = jxp_json_get(root, "global");
    if (g) {
        out->enabled   = jxp_json_get_bool(jxp_json_get(g, "enabled"), out->enabled);
        out->log_level = jxp_json_get_int(jxp_json_get(g, "log_level"), out->log_level);
    }
    const jxp_json_t *d = jxp_json_get(root, "defaults");
    if (d) {
        const jxp_json_t *fp = jxp_json_get(d, "frame_pacing");
        if (fp) out->def_target_fps = jxp_json_get_int(jxp_json_get(fp, "target_fps"), out->def_target_fps);
        const jxp_json_t *rs = jxp_json_get(d, "resolution_scale");
        if (rs) out->def_scale = (float)jxp_json_get_num(jxp_json_get(rs, "scale"), out->def_scale);
        const jxp_json_t *px = jxp_json_get(d, "postfx");
        if (px) out->def_sharpen = (float)jxp_json_get_num(jxp_json_get(px, "sharpen"), out->def_sharpen);
    }
}

int jxp_config_global_enabled(const jxp_json_t *root) {
    jxp_global_t g;
    jxp_config_global(root, &g);
    return g.enabled;
}

void jxp_config_resolve(const jxp_json_t *root, const char *pkg, jxp_settings_t *out) {
    memset(out, 0, sizeof(*out));
    out->active = 0;
    out->target_fps = 60;
    out->scale = 1.0f;
    out->sharpen = 0.3f;
    if (!root || !pkg) return;

    const jxp_json_t *g = jxp_json_get(root, "global");
    int global_enabled = jxp_json_get_bool(jxp_json_get(g, "enabled"), 1);
    if (!global_enabled) return;

    const jxp_json_t *def = jxp_json_get(root, "defaults");
    const jxp_json_t *targets = jxp_json_get(root, "targets");
    const jxp_json_t *tgt = targets ? jxp_json_get(targets, pkg) : NULL;
    if (!tgt) return; /* no per-package target => passthrough */

    int tgt_enabled = jxp_json_get_bool(jxp_json_get(tgt, "enabled"), 1);
    if (!tgt_enabled) return;

    /* frame pacing */
    const jxp_json_t *dfp = def ? jxp_json_get(def, "frame_pacing") : NULL;
    const jxp_json_t *tfp = jxp_json_get(tgt, "frame_pacing");
    int fp_en = jxp_json_get_bool(jxp_json_get(dfp, "enabled"), 0);
    int fp_fps = jxp_json_get_int(jxp_json_get(dfp, "target_fps"), 60);
    if (tfp) {
        if (jxp_json_get(tfp, "enabled")) fp_en = jxp_json_get_bool(jxp_json_get(tfp, "enabled"), fp_en);
        if (jxp_json_get(tfp, "target_fps")) fp_fps = jxp_json_get_int(jxp_json_get(tfp, "target_fps"), fp_fps);
    }
    out->frame_pacing = fp_en;
    out->target_fps = fp_fps;
    if (fp_en) out->active = 1;

    /* resolution scale */
    const jxp_json_t *drs = def ? jxp_json_get(def, "resolution_scale") : NULL;
    const jxp_json_t *trs = jxp_json_get(tgt, "resolution_scale");
    int rs_en = jxp_json_get_bool(jxp_json_get(drs, "enabled"), 0);
    float rs_sc = (float)jxp_json_get_num(jxp_json_get(drs, "scale"), 0.75f);
    if (trs) {
        if (jxp_json_get(trs, "enabled")) rs_en = jxp_json_get_bool(jxp_json_get(trs, "enabled"), rs_en);
        if (jxp_json_get(trs, "scale"))  rs_sc = (float)jxp_json_get_num(jxp_json_get(trs, "scale"), rs_sc);
    }
    out->res_scale = rs_en;
    out->scale = rs_sc < 0.25f ? 0.25f : (rs_sc > 1.0f ? 1.0f : rs_sc);
    if (rs_en) out->active = 1;

    /* postfx */
    const jxp_json_t *dpx = def ? jxp_json_get(def, "postfx") : NULL;
    const jxp_json_t *tpx = jxp_json_get(tgt, "postfx");
    int px_en = jxp_json_get_bool(jxp_json_get(dpx, "enabled"), 0);
    float px_sh = (float)jxp_json_get_num(jxp_json_get(dpx, "sharpen"), 0.3f);
    int px_up = jxp_json_get_bool(jxp_json_get(dpx, "upscale"), 0);
    if (tpx) {
        if (jxp_json_get(tpx, "enabled")) px_en = jxp_json_get_bool(jxp_json_get(tpx, "enabled"), px_en);
        if (jxp_json_get(tpx, "sharpen")) px_sh = (float)jxp_json_get_num(jxp_json_get(tpx, "sharpen"), px_sh);
        if (jxp_json_get(tpx, "upscale")) px_up = jxp_json_get_bool(jxp_json_get(tpx, "upscale"), px_up);
    }
    out->postfx = px_en;
    out->sharpen = px_sh < 0.0f ? 0.0f : (px_sh > 1.0f ? 1.0f : px_sh);
    out->upscale = px_up;
    if (px_en) out->active = 1;
}
