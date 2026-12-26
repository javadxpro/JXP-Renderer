/*
 * Minimal JSON parser — sufficient for the JXP-Renderer config file.
 *
 * Supports: objects, arrays, strings (with basic escapes), numbers
 * (int/float), booleans, null. Not a validating parser; tolerant of
 * trailing content. No external dependencies.
 */
#ifndef JXP_JSON_H
#define JXP_JSON_H

#include <stdio.h>

typedef enum {
    JXP_JSON_NULL = 0,
    JXP_JSON_BOOL,
    JXP_JSON_NUM,
    JXP_JSON_STR,
    JXP_JSON_ARR,
    JXP_JSON_OBJ
} jxp_json_type;

typedef struct jxp_json {
    jxp_json_type type;
    union {
        int      b;
        double   num;
        char    *str;
        struct {
            struct jxp_json **items;
            int count;
        } arr;
        struct {
            char **keys;
            struct jxp_json **vals;
            int count;
        } obj;
    } u;
} jxp_json_t;

/* Parse `text`. Returns NULL on failure. Caller must jxp_json_free(). */
jxp_json_t *jxp_json_parse(const char *text);

/* Allocate a new empty object node. */
jxp_json_t *jxp_json_new_obj(void);

/* Free a tree. */
void jxp_json_free(jxp_json_t *n);

/* Object/array accessors. */
const jxp_json_t *jxp_json_get(const jxp_json_t *obj, const char *key);
const jxp_json_t *jxp_json_index(const jxp_json_t *arr, int i);

/* Typed getters with defaults. */
int          jxp_json_get_int(const jxp_json_t *n, int def);
double       jxp_json_get_num(const jxp_json_t *n, double def);
int          jxp_json_get_bool(const jxp_json_t *n, int def);
const char  *jxp_json_get_str(const jxp_json_t *n, const char *def);

/* ----------------------------- mutation / serialization ------------------ */
/* Ensure `obj` (must be an object) has a child `key`. Returns the existing or
 * newly-created value node. When creating, `type` selects the node kind. */
jxp_json_t *jxp_json_obj_ensure(jxp_json_t *obj, const char *key, jxp_json_type type);

/* Set a boolean/number/string child (creating the node if needed). */
void jxp_json_obj_set_bool(jxp_json_t *obj, const char *key, int v);
void jxp_json_obj_set_num(jxp_json_t *obj, const char *key, double v);
void jxp_json_obj_set_str(jxp_json_t *obj, const char *key, const char *v);

/* Remove a child by key (frees it). */
void jxp_json_obj_remove(jxp_json_t *obj, const char *key);

/* Serialize to `out` (compact JSON). */
void jxp_json_serialize(const jxp_json_t *n, FILE *out);

#endif /* JXP_JSON_H */
