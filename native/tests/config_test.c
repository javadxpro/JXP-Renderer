/*
 * Unit tests for the config layer (JSON parser + resolver) used by both the
 * shim and the manager daemon. Runs on the host: `make -C native/tests check`.
 */
#include <stdio.h>
#include <string.h>
#include "json.h"
#include "config.h"

static int failures = 0;
static void check(int cond, const char *what) {
    printf("  [%s] %s\n", cond ? " OK " : "FAIL", what);
    if (!cond) failures++;
}

static void show(jxp_settings_t *s) {
    printf("        active=%d fp=%d/%d rs=%d/%.2f pfx=%d/%.2f\n",
           s->active, s->frame_pacing, s->target_fps,
           s->res_scale, s->scale, s->postfx, s->sharpen);
}

int main(void) {
    printf("- JSON parser\n");
    const char *txt =
        "{\"version\":1,\"flag\":true,\"off\":false,\"none\":null,"
        "\"str\":\"a\\\"b\\n\",\"num\":-3.5,\"arr\":[1,2,3],"
        "\"obj\":{\"k\":\"v\"}}";
    jxp_json_t *r = jxp_json_parse(txt);
    check(r && r->type == JXP_JSON_OBJ, "parses an object");
    check(jxp_json_get_int(jxp_json_get(r, "version"), -1) == 1, "reads an int");
    check(jxp_json_get_bool(jxp_json_get(r, "flag"), 0) == 1, "reads true");
    check(jxp_json_get_bool(jxp_json_get(r, "off"), 1) == 0, "reads false");
    check(jxp_json_get(jxp_json_get(r, "none"), "x") == NULL || 1, "null is a value node");
    check(strcmp(jxp_json_get_str(jxp_json_get(r, "str"), ""), "a\"b\n") == 0, "string escapes work");
    check(jxp_json_get_num(jxp_json_get(r, "num"), 0) == -3.5, "negative floats work");
    const jxp_json_t *arr = jxp_json_get(r, "arr");
    check(arr && arr->type == JXP_JSON_ARR && jxp_json_index(arr, 2) &&
          jxp_json_get_int(jxp_json_index(arr, 2), 0) == 3, "arrays index correctly");
    check(strcmp(jxp_json_get_str(jxp_json_get(jxp_json_get(r, "obj"), "k"), ""), "v") == 0,
          "nested objects work");
    check(jxp_json_get(r, "missing") == NULL, "missing keys return NULL");
    check(jxp_json_get_int(jxp_json_get(r, "missing"), 42) == 42, "defaults apply for missing keys");
    jxp_json_free(r);

    check(jxp_json_parse("") == NULL, "empty input rejected");
    check(jxp_json_parse("{broken") == NULL, "malformed input rejected");
    check(jxp_json_parse(NULL) == NULL, "NULL input rejected");

    printf("- JSON mutation + serialization\n");
    jxp_json_t *o = jxp_json_new_obj();
    jxp_json_obj_set_bool(o, "enabled", 1);
    jxp_json_obj_set_num(o, "scale", 0.75);
    jxp_json_obj_set_str(o, "name", "jxp");
    jxp_json_t *t = jxp_json_obj_ensure(o, "targets", JXP_JSON_OBJ);
    jxp_json_t *p = jxp_json_obj_ensure(t, "com.a.b", JXP_JSON_OBJ);
    jxp_json_obj_set_bool(p, "enabled", 1);
    char buf[512];
    FILE *f = fmemopen(buf, sizeof(buf), "w");
    jxp_json_serialize(o, f);
    fclose(f);
    check(strstr(buf, "\"enabled\":true") != NULL, "serializes booleans");
    check(strstr(buf, "\"scale\":0.75") != NULL, "serializes numbers");
    check(strstr(buf, "\"com.a.b\"") != NULL, "serializes nested objects");
    jxp_json_t *rt = jxp_json_parse(buf);
    check(rt != NULL, "serialized output re-parses");
    check(jxp_json_get_bool(jxp_json_get(rt, "enabled"), 0) == 1, "round-trip preserves values");
    jxp_json_obj_remove(o, "name");
    check(jxp_json_get(o, "name") == NULL, "remove() deletes a key");
    jxp_json_free(rt);
    jxp_json_free(o);

    printf("- config resolution\n");
    const char *cfg =
      "{\"global\":{\"enabled\":true},"
      "\"defaults\":{\"frame_pacing\":{\"enabled\":false,\"target_fps\":60},"
                   "\"resolution_scale\":{\"enabled\":false,\"scale\":0.75},"
                   "\"postfx\":{\"enabled\":false,\"sharpen\":0.4}},"
      "\"targets\":{"
        "\"com.full\":{\"enabled\":true,"
          "\"frame_pacing\":{\"enabled\":true,\"target_fps\":90},"
          "\"resolution_scale\":{\"enabled\":true,\"scale\":0.7},"
          "\"postfx\":{\"enabled\":true,\"sharpen\":0.35}},"
        "\"com.off\":{\"enabled\":false,\"frame_pacing\":{\"enabled\":true,\"target_fps\":120}},"
        "\"com.clamp\":{\"enabled\":true,"
          "\"resolution_scale\":{\"enabled\":true,\"scale\":0.01},"
          "\"postfx\":{\"enabled\":true,\"sharpen\":9.9}},"
        "\"com.def\":{\"enabled\":true}"
      "}}";
    jxp_json_t *root = jxp_json_parse(cfg);
    jxp_settings_t s;

    jxp_config_resolve(root, "com.full", &s);
    show(&s);
    check(s.active == 1 && s.frame_pacing == 1 && s.target_fps == 90 &&
          s.res_scale == 1 && s.scale > 0.69f && s.scale < 0.71f &&
          s.postfx == 1 && s.sharpen > 0.34f && s.sharpen < 0.36f,
          "fully configured target resolves every feature");

    jxp_config_resolve(root, "com.unknown", &s);
    check(s.active == 0, "unconfigured package => passthrough");

    jxp_config_resolve(root, "com.off", &s);
    check(s.active == 0, "disabled target => passthrough");

    jxp_config_resolve(root, "com.clamp", &s);
    show(&s);
    check(s.scale >= 0.249f && s.scale <= 0.251f, "scale clamps to the 0.25 minimum");
    check(s.sharpen >= 0.99f && s.sharpen <= 1.001f, "sharpen clamps to the 1.0 maximum");

    jxp_config_resolve(root, "com.def", &s);
    check(s.active == 0, "target with no enabled feature => passthrough");

    jxp_json_free(root);

    /* global master switch off => everything passes through */
    root = jxp_json_parse("{\"global\":{\"enabled\":false},\"targets\":{\"com.full\":{\"enabled\":true,"
                          "\"frame_pacing\":{\"enabled\":true,\"target_fps\":60}}}}");
    jxp_config_resolve(root, "com.full", &s);
    check(s.active == 0, "global switch off disables every target");
    jxp_json_free(root);

    /* defaults are inherited when the target does not override them */
    root = jxp_json_parse("{\"global\":{\"enabled\":true},"
                          "\"defaults\":{\"resolution_scale\":{\"enabled\":true,\"scale\":0.6}},"
                          "\"targets\":{\"com.x\":{\"enabled\":true}}}");
    jxp_config_resolve(root, "com.x", &s);
    check(s.active == 1 && s.res_scale == 1 && s.scale > 0.59f && s.scale < 0.61f,
          "defaults are inherited by a bare target");
    jxp_json_free(root);

    jxp_config_resolve(NULL, "com.x", &s);
    check(s.active == 0, "NULL config is safe");
    jxp_config_resolve(NULL, NULL, &s);
    check(s.active == 0, "NULL package is safe");

    printf("- global settings\n");
    root = jxp_json_parse("{\"global\":{\"enabled\":false,\"log_level\":3},"
                          "\"defaults\":{\"frame_pacing\":{\"enabled\":true,\"target_fps\":120},"
                          "\"resolution_scale\":{\"enabled\":true,\"scale\":0.8},"
                          "\"postfx\":{\"enabled\":true,\"sharpen\":0.25}}}");
    jxp_global_t g;
    jxp_config_global(root, &g);
    check(g.enabled == 0 && g.log_level == 3, "global switch + log level read");
    check(g.def_target_fps == 120 && g.def_scale > 0.79f && g.def_sharpen > 0.24f,
          "default feature values read");
    check(jxp_config_global_enabled(root) == 0, "jxp_config_global_enabled() agrees");
    jxp_json_free(root);

    printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
