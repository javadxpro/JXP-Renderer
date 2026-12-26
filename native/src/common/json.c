#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "json.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

typedef struct {
    const char *p;
    const char *end;
} jxp_json_parser;

static jxp_json_t *jp_parse_value(jxp_json_parser *ps);

static void jp_skip_ws(jxp_json_parser *ps) {
    while (ps->p < ps->end) {
        char c = *ps->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ps->p++;
        else break;
    }
}

static jxp_json_t *jp_new(jxp_json_type t) {
    jxp_json_t *n = (jxp_json_t *)calloc(1, sizeof(jxp_json_t));
    if (n) n->type = t;
    return n;
}

static jxp_json_t *jp_parse_string(jxp_json_parser *ps) {
    /* assumes current char is '"' */
    ps->p++; /* skip opening quote */
    size_t cap = 32, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    while (ps->p < ps->end) {
        char c = *ps->p++;
        if (c == '"') break;
        if (c == '\\') {
            if (ps->p >= ps->end) break;
            char e = *ps->p++;
            char out;
            switch (e) {
                case '"':  out = '"';  break;
                case '\\': out = '\\'; break;
                case '/':  out = '/';  break;
                case 'b':  out = '\b'; break;
                case 'f':  out = '\f'; break;
                case 'n':  out = '\n'; break;
                case 'r':  out = '\r'; break;
                case 't':  out = '\t'; break;
                case 'u': {
                    /* minimal: skip 4 hex, emit '?' */
                    ps->p += 4;
                    out = '?';
                    break;
                }
                default: out = e; break;
            }
            if (len + 1 >= cap) { cap *= 2; char *nb = realloc(buf, cap); if (!nb) { free(buf); return NULL; } buf = nb; }
            buf[len++] = out;
        } else {
            if (len + 1 >= cap) { cap *= 2; char *nb = realloc(buf, cap); if (!nb) { free(buf); return NULL; } buf = nb; }
            buf[len++] = c;
        }
    }
    buf[len] = '\0';
    jxp_json_t *n = jp_new(JXP_JSON_STR);
    if (!n) { free(buf); return NULL; }
    n->u.str = buf;
    return n;
}

static jxp_json_t *jp_parse_number(jxp_json_parser *ps) {
    const char *start = ps->p;
    while (ps->p < ps->end) {
        char c = *ps->p;
        if (isdigit((unsigned char)c) || c == '-' || c == '+' || c == '.' ||
            c == 'e' || c == 'E') ps->p++;
        else break;
    }
    jxp_json_t *n = jp_new(JXP_JSON_NUM);
    if (!n) return NULL;
    n->u.num = strtod(start, NULL);
    return n;
}

static jxp_json_t *jp_parse_literal(jxp_json_parser *ps, const char *lit, jxp_json_type t, int bval) {
    size_t l = strlen(lit);
    if ((size_t)(ps->end - ps->p) < l || strncmp(ps->p, lit, l) != 0) return NULL;
    ps->p += l;
    jxp_json_t *n = jp_new(t);
    if (!n) return NULL;
    if (t == JXP_JSON_BOOL) n->u.b = bval;
    return n;
}

static jxp_json_t *jp_parse_array(jxp_json_parser *ps) {
    ps->p++; /* skip '[' */
    jxp_json_t *n = jp_new(JXP_JSON_ARR);
    if (!n) return NULL;
    size_t cap = 4;
    n->u.arr.items = (jxp_json_t **)malloc(cap * sizeof(jxp_json_t *));
    if (!n->u.arr.items) { free(n); return NULL; }
    n->u.arr.count = 0;
    for (;;) {
        jp_skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ']') { ps->p++; break; }
        jxp_json_t *v = jp_parse_value(ps);
        if (!v) { jxp_json_free(n); return NULL; }
        if ((size_t)n->u.arr.count >= cap) {
            cap *= 2;
            jxp_json_t **ni = realloc(n->u.arr.items, cap * sizeof(jxp_json_t *));
            if (!ni) { jxp_json_free(v); jxp_json_free(n); return NULL; }
            n->u.arr.items = ni;
        }
        n->u.arr.items[n->u.arr.count++] = v;
        jp_skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
        if (ps->p < ps->end && *ps->p == ']') { ps->p++; break; }
        jxp_json_free(n);
        return NULL;
    }
    return n;
}

static jxp_json_t *jp_parse_object(jxp_json_parser *ps) {
    ps->p++; /* skip '{' */
    jxp_json_t *n = jp_new(JXP_JSON_OBJ);
    if (!n) return NULL;
    size_t cap = 4;
    n->u.obj.keys = (char **)malloc(cap * sizeof(char *));
    n->u.obj.vals = (jxp_json_t **)malloc(cap * sizeof(jxp_json_t *));
    if (!n->u.obj.keys || !n->u.obj.vals) { jxp_json_free(n); return NULL; }
    n->u.obj.count = 0;
    for (;;) {
        jp_skip_ws(ps);
        if (ps->p < ps->end && *ps->p == '}') { ps->p++; break; }
        if (ps->p >= ps->end || *ps->p != '"') { jxp_json_free(n); return NULL; }
        jxp_json_t *k = jp_parse_string(ps);
        if (!k) { jxp_json_free(n); return NULL; }
        jp_skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') { jxp_json_free(k); jxp_json_free(n); return NULL; }
        ps->p++;
        jp_skip_ws(ps);
        jxp_json_t *v = jp_parse_value(ps);
        if (!v) { jxp_json_free(k); jxp_json_free(n); return NULL; }
        if ((size_t)n->u.obj.count >= cap) {
            cap *= 2;
            char **nk = realloc(n->u.obj.keys, cap * sizeof(char *));
            jxp_json_t **nv = realloc(n->u.obj.vals, cap * sizeof(jxp_json_t *));
            if (!nk || !nv) { free(nk?nk:n->u.obj.keys); free(nv?nv:n->u.obj.vals); jxp_json_free(k); jxp_json_free(v); jxp_json_free(n); return NULL; }
            n->u.obj.keys = nk; n->u.obj.vals = nv;
        }
        n->u.obj.keys[n->u.obj.count] = k->u.str;
        k->u.str = NULL; /* ownership transferred */
        jxp_json_free(k);
        n->u.obj.vals[n->u.obj.count] = v;
        n->u.obj.count++;
        jp_skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
        if (ps->p < ps->end && *ps->p == '}') { ps->p++; break; }
        jxp_json_free(n);
        return NULL;
    }
    return n;
}

static jxp_json_t *jp_parse_value(jxp_json_parser *ps) {
    jp_skip_ws(ps);
    if (ps->p >= ps->end) return NULL;
    char c = *ps->p;
    switch (c) {
        case '{': return jp_parse_object(ps);
        case '[': return jp_parse_array(ps);
        case '"': return jp_parse_string(ps);
        case 't': return jp_parse_literal(ps, "true",  JXP_JSON_BOOL, 1);
        case 'f': return jp_parse_literal(ps, "false", JXP_JSON_BOOL, 0);
        case 'n': return jp_parse_literal(ps, "null",  JXP_JSON_NULL, 0);
        default:
            if (c == '-' || isdigit((unsigned char)c)) return jp_parse_number(ps);
            return NULL;
    }
}

jxp_json_t *jxp_json_new_obj(void) {
    jxp_json_t *n = (jxp_json_t *)calloc(1, sizeof(jxp_json_t));
    if (n) n->type = JXP_JSON_OBJ;
    return n;
}

jxp_json_t *jxp_json_parse(const char *text) {
    if (!text) return NULL;
    jxp_json_parser ps;
    ps.p = text;
    ps.end = text + strlen(text);
    jp_skip_ws(&ps);
    jxp_json_t *n = jp_parse_value(&ps);
    return n;
}

void jxp_json_free(jxp_json_t *n) {
    if (!n) return;
    switch (n->type) {
        case JXP_JSON_STR: free(n->u.str); break;
        case JXP_JSON_ARR:
            for (int i = 0; i < n->u.arr.count; i++) jxp_json_free(n->u.arr.items[i]);
            free(n->u.arr.items);
            break;
        case JXP_JSON_OBJ:
            for (int i = 0; i < n->u.obj.count; i++) {
                free(n->u.obj.keys[i]);
                jxp_json_free(n->u.obj.vals[i]);
            }
            free(n->u.obj.keys);
            free(n->u.obj.vals);
            break;
        default: break;
    }
    free(n);
}

const jxp_json_t *jxp_json_get(const jxp_json_t *obj, const char *key) {
    if (!obj || obj->type != JXP_JSON_OBJ) return NULL;
    for (int i = 0; i < obj->u.obj.count; i++) {
        if (obj->u.obj.keys[i] && strcmp(obj->u.obj.keys[i], key) == 0)
            return obj->u.obj.vals[i];
    }
    return NULL;
}

const jxp_json_t *jxp_json_index(const jxp_json_t *arr, int i) {
    if (!arr || arr->type != JXP_JSON_ARR) return NULL;
    if (i < 0 || i >= arr->u.arr.count) return NULL;
    return arr->u.arr.items[i];
}

int jxp_json_get_int(const jxp_json_t *n, int def) {
    if (!n) return def;
    if (n->type == JXP_JSON_NUM) return (int)n->u.num;
    if (n->type == JXP_JSON_BOOL) return n->u.b;
    return def;
}

double jxp_json_get_num(const jxp_json_t *n, double def) {
    if (!n) return def;
    if (n->type == JXP_JSON_NUM) return n->u.num;
    if (n->type == JXP_JSON_BOOL) return n->u.b;
    return def;
}

int jxp_json_get_bool(const jxp_json_t *n, int def) {
    if (!n) return def;
    if (n->type == JXP_JSON_BOOL) return n->u.b;
    if (n->type == JXP_JSON_NUM) return n->u.num != 0.0;
    return def;
}

const char *jxp_json_get_str(const jxp_json_t *n, const char *def) {
    if (!n || n->type != JXP_JSON_STR) return def;
    return n->u.str;
}

/* ----------------------------------------------------------------- mutation */
static void obj_insert(jxp_json_t *obj, char *key, jxp_json_t *val) {
    int i = obj->u.obj.count;
    obj->u.obj.keys = realloc(obj->u.obj.keys, (i + 1) * sizeof(char *));
    obj->u.obj.vals = realloc(obj->u.obj.vals, (i + 1) * sizeof(jxp_json_t *));
    obj->u.obj.keys[i] = key;
    obj->u.obj.vals[i] = val;
    obj->u.obj.count++;
}

jxp_json_t *jxp_json_obj_ensure(jxp_json_t *obj, const char *key, jxp_json_type type) {
    if (!obj || obj->type != JXP_JSON_OBJ) return NULL;
    for (int i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.keys[i], key) == 0)
            return obj->u.obj.vals[i];
    }
    jxp_json_t *v = jp_new(type);
    if (!v) return NULL;
    obj_insert(obj, strdup(key), v);
    return v;
}

void jxp_json_obj_set_bool(jxp_json_t *obj, const char *key, int v) {
    jxp_json_t *n = jxp_json_obj_ensure(obj, key, JXP_JSON_BOOL);
    if (n) { n->type = JXP_JSON_BOOL; n->u.b = v; }
}
void jxp_json_obj_set_num(jxp_json_t *obj, const char *key, double v) {
    jxp_json_t *n = jxp_json_obj_ensure(obj, key, JXP_JSON_NUM);
    if (n) { n->type = JXP_JSON_NUM; n->u.num = v; }
}
void jxp_json_obj_set_str(jxp_json_t *obj, const char *key, const char *v) {
    jxp_json_t *n = jxp_json_obj_ensure(obj, key, JXP_JSON_STR);
    if (!n) return;
    if (n->type == JXP_JSON_STR) free(n->u.str);
    n->type = JXP_JSON_STR;
    n->u.str = strdup(v ? v : "");
}

void jxp_json_obj_remove(jxp_json_t *obj, const char *key) {
    if (!obj || obj->type != JXP_JSON_OBJ) return;
    for (int i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.keys[i], key) == 0) {
            free(obj->u.obj.keys[i]);
            jxp_json_free(obj->u.obj.vals[i]);
            for (int j = i; j < obj->u.obj.count - 1; j++) {
                obj->u.obj.keys[j] = obj->u.obj.keys[j + 1];
                obj->u.obj.vals[j] = obj->u.obj.vals[j + 1];
            }
            obj->u.obj.count--;
            return;
        }
    }
}

/* ------------------------------------------------------------- serialization */
static void serialize_node(const jxp_json_t *n, FILE *out) {
    if (!n) return;
    switch (n->type) {
        case JXP_JSON_NULL: fputs("null", out); break;
        case JXP_JSON_BOOL: fputs(n->u.b ? "true" : "false", out); break;
        case JXP_JSON_NUM:  fprintf(out, "%.6g", n->u.num); break;
        case JXP_JSON_STR: {
            fputc('"', out);
            for (char *p = n->u.str; p && *p; p++) {
                if (*p == '"' || *p == '\\') { fputc('\\', out); fputc(*p, out); }
                else if (*p == '\n') fputs("\\n", out);
                else if (*p == '\t') fputs("\\t", out);
                else if (*p == '\r') fputs("\\r", out);
                else fputc(*p, out);
            }
            fputc('"', out);
            break;
        }
        case JXP_JSON_ARR: {
            fputc('[', out);
            for (int i = 0; i < n->u.arr.count; i++) {
                if (i) fputc(',', out);
                serialize_node(n->u.arr.items[i], out);
            }
            fputc(']', out);
            break;
        }
        case JXP_JSON_OBJ: {
            fputc('{', out);
            for (int i = 0; i < n->u.obj.count; i++) {
                if (i) fputc(',', out);
                fputc('"', out); fputs(n->u.obj.keys[i], out); fputc('"', out);
                fputc(':', out);
                serialize_node(n->u.obj.vals[i], out);
            }
            fputc('}', out);
            break;
        }
    }
}

void jxp_json_serialize(const jxp_json_t *n, FILE *out) {
    serialize_node(n, out);
}
