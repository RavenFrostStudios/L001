// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include <array>

namespace l001 {

// In-repo C17 RFC 8259 JSON runtime (conditionally emitted only when Json is used).
// Strict UTF-8 parser with bounded nesting depth (64), exact I64 integer preservation,
// UTF-16 surrogate pair decoding, deterministic key insertion order, and iterative
// destruction / deep-cloning / serialization (zero C-stack recursion risk).
inline constexpr std::array<const char*, 4> kL001JsonRuntimeC17Parts = {
R"C(
#include <errno.h>
#include <math.h>
#include <stdlib.h>

enum {
    L001_JSON_KIND_NULL = 0,
    L001_JSON_KIND_BOOL = 1,
    L001_JSON_KIND_NUMBER = 2,
    L001_JSON_KIND_STRING = 3,
    L001_JSON_KIND_ARRAY = 4,
    L001_JSON_KIND_OBJECT = 5
};

enum {
    L001_JSON_ERR_INVALID_SYNTAX = 0,
    L001_JSON_ERR_UNEXPECTED_EOF = 1,
    L001_JSON_ERR_INVALID_NUMBER = 2,
    L001_JSON_ERR_INVALID_ESCAPE = 3,
    L001_JSON_ERR_DEPTH_LIMIT = 4,
    L001_JSON_ERR_TRAILING_TOKENS = 5,
    L001_JSON_ERR_OUT_OF_MEMORY = 6
};

#define L001_JSON_MAX_DEPTH 64

typedef struct l001_json_node l001_json_node;
typedef struct {
    unsigned char *key;
    size_t key_len;
    l001_json_node *val;
} l001_json_entry;

struct l001_json_node {
    uint32_t kind;
    uint8_t bool_val;
    uint8_t has_i64;
    int64_t i64_val;
    double f64_val;
    unsigned char *str_data;
    size_t str_len;
    l001_json_node **items;
    l001_json_entry *entries;
    size_t len;
    size_t cap;
};

typedef struct {
    l001_json_node *node;
} l001_json;
_Static_assert(sizeof(l001_json) == 8 && _Alignof(l001_json) == 8, "L001 Json layout mismatch");

static L001_NORETURN void l001_json_resource_trap(int line, const char *reason) {
    fprintf(stderr, "L001 Json %s at source line %d\n", reason, line);
    exit(102);
}

static l001_json_node *l001_json_alloc_node(uint32_t kind) {
    l001_json_node *n = (l001_json_node *)calloc(1, sizeof(l001_json_node));
    if (n) n->kind = kind;
    return n;
}

static void l001_json_release_node(l001_json_node *root) {
    if (!root) return;
    size_t cap = 32;
    size_t sp = 0;
    l001_json_node **stack = (l001_json_node **)malloc(cap * sizeof(l001_json_node *));
    if (!stack) {
        /* Fallback direct free for single leaf if OOM during teardown */
        free(root->str_data);
        free(root->items);
        free(root->entries);
        free(root);
        return;
    }
    stack[sp++] = root;
    while (sp > 0) {
        l001_json_node *cur = stack[--sp];
        if (!cur) continue;
        if (cur->kind == L001_JSON_KIND_STRING) {
            free(cur->str_data);
        } else if (cur->kind == L001_JSON_KIND_ARRAY) {
            for (size_t i = 0; i < cur->len; ++i) {
                if (sp == cap) {
                    size_t next = cap * 2;
                    l001_json_node **ns = (l001_json_node **)realloc(stack, next * sizeof(l001_json_node *));
                    if (!ns) break;
                    stack = ns;
                    cap = next;
                }
                stack[sp++] = cur->items[i];
            }
            free(cur->items);
        } else if (cur->kind == L001_JSON_KIND_OBJECT) {
            for (size_t i = 0; i < cur->len; ++i) {
                free(cur->entries[i].key);
                if (sp == cap) {
                    size_t next = cap * 2;
                    l001_json_node **ns = (l001_json_node **)realloc(stack, next * sizeof(l001_json_node *));
                    if (!ns) break;
                    stack = ns;
                    cap = next;
                }
                stack[sp++] = cur->entries[i].val;
            }
            free(cur->entries);
        }
        free(cur);
    }
    free(stack);
}

static l001_json_node *l001_json_clone_node(const l001_json_node *src, int line) {
    if (!src) return NULL;
    typedef struct {
        const l001_json_node *from;
        l001_json_node **dst;
    } clone_task;
    size_t cap = 32;
    size_t sp = 0;
    clone_task *stack = (clone_task *)malloc(cap * sizeof(clone_task));
    if (!stack) l001_json_resource_trap(line, "out of memory");
    l001_json_node *root = NULL;
    stack[sp++] = (clone_task){src, &root};
    while (sp > 0) {
        clone_task t = stack[--sp];
        if (!t.from) { *t.dst = NULL; continue; }
        l001_json_node *copy = l001_json_alloc_node(t.from->kind);
        if (!copy) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
        copy->bool_val = t.from->bool_val;
        copy->has_i64 = t.from->has_i64;
        copy->i64_val = t.from->i64_val;
        copy->f64_val = t.from->f64_val;
        *t.dst = copy;
        if (t.from->kind == L001_JSON_KIND_STRING && t.from->str_len > 0) {
            copy->str_data = (unsigned char *)malloc(t.from->str_len);
            if (!copy->str_data) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
            memcpy(copy->str_data, t.from->str_data, t.from->str_len);
            copy->str_len = t.from->str_len;
        } else if (t.from->kind == L001_JSON_KIND_ARRAY && t.from->len > 0) {
            copy->items = (l001_json_node **)calloc(t.from->len, sizeof(l001_json_node *));
            if (!copy->items) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
            copy->len = t.from->len;
            copy->cap = t.from->len;
            for (size_t i = t.from->len; i > 0; --i) {
                if (sp == cap) {
                    size_t next = cap * 2;
                    clone_task *ns = (clone_task *)realloc(stack, next * sizeof(clone_task));
                    if (!ns) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
                    stack = ns;
                    cap = next;
                }
                stack[sp++] = (clone_task){t.from->items[i - 1], &copy->items[i - 1]};
            }
        } else if (t.from->kind == L001_JSON_KIND_OBJECT && t.from->len > 0) {
            copy->entries = (l001_json_entry *)calloc(t.from->len, sizeof(l001_json_entry));
            if (!copy->entries) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
            copy->len = t.from->len;
            copy->cap = t.from->len;
            for (size_t i = 0; i < t.from->len; ++i) {
                size_t kl = t.from->entries[i].key_len;
                if (kl > 0) {
                    copy->entries[i].key = (unsigned char *)malloc(kl);
                    if (!copy->entries[i].key) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
                    memcpy(copy->entries[i].key, t.from->entries[i].key, kl);
                    copy->entries[i].key_len = kl;
                }
            }
            for (size_t i = t.from->len; i > 0; --i) {
                if (sp == cap) {
                    size_t next = cap * 2;
                    clone_task *ns = (clone_task *)realloc(stack, next * sizeof(clone_task));
                    if (!ns) { free(stack); l001_json_release_node(root); l001_json_resource_trap(line, "out of memory"); }
                    stack = ns;
                    cap = next;
                }
                stack[sp++] = (clone_task){t.from->entries[i - 1].val, &copy->entries[i - 1].val};
            }
        }
    }
    free(stack);
    return root;
}

static l001_json l001_json_null_val(int line) {
    l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_NULL);
    if (!n) l001_json_resource_trap(line, "out of memory");
    return (l001_json){n};
}

static l001_json l001_json_from_bool_val(uint8_t v, int line) {
    l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_BOOL);
    if (!n) l001_json_resource_trap(line, "out of memory");
    n->bool_val = v ? 1U : 0U;
    return (l001_json){n};
}

static l001_json l001_json_from_i64_val(int64_t v, int line) {
    l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_NUMBER);
    if (!n) l001_json_resource_trap(line, "out of memory");
    n->has_i64 = 1U;
    n->i64_val = v;
    n->f64_val = (double)v;
    return (l001_json){n};
}

static int l001_json_from_f64_val(double v, l001_json *out) {
    if (!isfinite(v)) return L001_JSON_ERR_INVALID_NUMBER;
    l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_NUMBER);
    if (!n) return L001_JSON_ERR_OUT_OF_MEMORY;
    n->has_i64 = 0U;
    n->i64_val = 0;
    n->f64_val = v;
    out->node = n;
    return -1;
}

static l001_json l001_json_from_text_val(const l001_text *src, int line) {
    l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_STRING);
    if (!n) l001_json_resource_trap(line, "out of memory");
    if (src->length > 0) {
        n->str_data = (unsigned char *)malloc(src->length);
        if (!n->str_data) { free(n); l001_json_resource_trap(line, "out of memory"); }
        memcpy(n->str_data, src->data, src->length);
        n->str_len = src->length;
    }
    return (l001_json){n};
}

static int l001_json_obj_put(l001_json_node *obj, unsigned char *key, size_t key_len, l001_json_node *val) {
    for (size_t i = 0; i < obj->len; ++i) {
        if (obj->entries[i].key_len == key_len &&
            (key_len == 0 || memcmp(obj->entries[i].key, key, key_len) == 0)) {
            l001_json_release_node(obj->entries[i].val);
            obj->entries[i].val = val;
            free(key);
            return 0;
        }
    }
    if (obj->len == obj->cap) {
        size_t next = obj->cap ? obj->cap * 2 : 4;
        if (next > SIZE_MAX / sizeof(l001_json_entry)) return -1;
        l001_json_entry *ne = (l001_json_entry *)realloc(obj->entries, next * sizeof(l001_json_entry));
        if (!ne) return -1;
        obj->entries = ne;
        obj->cap = next;
    }
    obj->entries[obj->len].key = key;
    obj->entries[obj->len].key_len = key_len;
    obj->entries[obj->len].val = val;
    obj->len++;
    return 0;
}

static int l001_json_arr_push(l001_json_node *arr, l001_json_node *val) {
    if (arr->len == arr->cap) {
        size_t next = arr->cap ? arr->cap * 2 : 4;
        if (next > SIZE_MAX / sizeof(l001_json_node *)) return -1;
        l001_json_node **ni = (l001_json_node **)realloc(arr->items, next * sizeof(l001_json_node *));
        if (!ni) return -1;
        arr->items = ni;
        arr->cap = next;
    }
    arr->items[arr->len++] = val;
    return 0;
}

typedef struct {
    const unsigned char *data;
    size_t len;
)C",
R"C(    size_t pos;
    int err;
} l001_json_parser;

static void l001_json_skip_ws(l001_json_parser *p) {
    while (p->pos < p->len) {
        unsigned char c = p->data[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') p->pos++;
        else break;
    }
}

static int l001_json_hex_digit(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return 10 + (int)(c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (int)(c - 'A');
    return -1;
}

static int l001_json_parse_hex4(l001_json_parser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) { p->err = L001_JSON_ERR_UNEXPECTED_EOF; return 0; }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        int d = l001_json_hex_digit(p->data[p->pos + (size_t)i]);
        if (d < 0) { p->err = L001_JSON_ERR_INVALID_ESCAPE; return 0; }
        v = (v << 4) | (uint32_t)d;
    }
    p->pos += 4;
    *out = v;
    return 1;
}

static int l001_json_buf_append(unsigned char **buf, size_t *len, size_t *cap,
                                const unsigned char *src, size_t n) {
    if (n == 0) return 1;
    if (n > SIZE_MAX - *len) return 0;
    size_t need = *len + n;
    if (need > *cap) {
        size_t next = *cap ? *cap : 32;
        while (next < need) {
            if (next > SIZE_MAX / 2) { next = need; break; }
            next *= 2;
        }
        unsigned char *nb = (unsigned char *)realloc(*buf, next);
        if (!nb) return 0;
        *buf = nb;
        *cap = next;
    }
    memcpy(*buf + *len, src, n);
    *len += n;
    return 1;
}

static int l001_json_parse_raw_string(l001_json_parser *p, unsigned char **out_buf, size_t *out_len) {
    if (p->pos >= p->len || p->data[p->pos] != '"') {
        p->err = p->pos >= p->len ? L001_JSON_ERR_UNEXPECTED_EOF : L001_JSON_ERR_INVALID_SYNTAX;
        return 0;
    }
    p->pos++;
    unsigned char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    while (p->pos < p->len) {
        unsigned char c = p->data[p->pos++];
        if (c == '"') {
            *out_buf = buf;
            *out_len = len;
            return 1;
        }
        if (c < 0x20U) {
            free(buf);
            p->err = L001_JSON_ERR_INVALID_SYNTAX;
            return 0;
        }
        if (c == '\\') {
            if (p->pos >= p->len) { free(buf); p->err = L001_JSON_ERR_UNEXPECTED_EOF; return 0; }
            unsigned char e = p->data[p->pos++];
            unsigned char out[4];
            size_t out_n = 1;
            switch (e) {
                case '"': out[0] = '"'; break;
                case '\\': out[0] = '\\'; break;
                case '/': out[0] = '/'; break;
                case 'b': out[0] = '\b'; break;
                case 'f': out[0] = '\f'; break;
                case 'n': out[0] = '\n'; break;
                case 'r': out[0] = '\r'; break;
                case 't': out[0] = '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!l001_json_parse_hex4(p, &cp)) { free(buf); return 0; }
                    if (cp >= 0xD800U && cp <= 0xDBFFU) {
                        if (p->pos + 2 > p->len || p->data[p->pos] != '\\' || p->data[p->pos + 1] != 'u') {
                            free(buf); p->err = L001_JSON_ERR_INVALID_ESCAPE; return 0;
                        }
                        p->pos += 2;
                        uint32_t low = 0;
                        if (!l001_json_parse_hex4(p, &low)) { free(buf); return 0; }
                        if (low < 0xDC00U || low > 0xDFFFU) {
                            free(buf); p->err = L001_JSON_ERR_INVALID_ESCAPE; return 0;
                        }
                        cp = 0x10000U + (((cp - 0xD800U) << 10) | (low - 0xDC00U));
                    } else if (cp >= 0xDC00U && cp <= 0xDFFFU) {
                        free(buf); p->err = L001_JSON_ERR_INVALID_ESCAPE; return 0;
                    }
                    if (cp <= 0x7FU) {
                        out[0] = (unsigned char)cp; out_n = 1;
                    } else if (cp <= 0x7FFU) {
                        out[0] = (unsigned char)(0xC0U | (cp >> 6));
                        out[1] = (unsigned char)(0x80U | (cp & 0x3FU));
                        out_n = 2;
                    } else if (cp <= 0xFFFFU) {
                        out[0] = (unsigned char)(0xE0U | (cp >> 12));
                        out[1] = (unsigned char)(0x80U | ((cp >> 6) & 0x3FU));
                        out[2] = (unsigned char)(0x80U | (cp & 0x3FU));
                        out_n = 3;
                    } else {
                        out[0] = (unsigned char)(0xF0U | (cp >> 18));
                        out[1] = (unsigned char)(0x80U | ((cp >> 12) & 0x3FU));
                        out[2] = (unsigned char)(0x80U | ((cp >> 6) & 0x3FU));
                        out[3] = (unsigned char)(0x80U | (cp & 0x3FU));
                        out_n = 4;
                    }
                    break;
                }
                default:
                    free(buf); p->err = L001_JSON_ERR_INVALID_ESCAPE; return 0;
            }
            if (!l001_json_buf_append(&buf, &len, &cap, out, out_n)) {
                free(buf); p->err = L001_JSON_ERR_OUT_OF_MEMORY; return 0;
            }
        } else {
            if (!l001_json_buf_append(&buf, &len, &cap, &c, 1)) {
                free(buf); p->err = L001_JSON_ERR_OUT_OF_MEMORY; return 0;
            }
        }
    }
    free(buf);
    p->err = L001_JSON_ERR_UNEXPECTED_EOF;
    return 0;
}

static l001_json_node *l001_json_parse_number(l001_json_parser *p) {
    size_t start = p->pos;
    int neg = 0;
    if (p->pos < p->len && p->data[p->pos] == '-') { neg = 1; p->pos++; }
    if (p->pos >= p->len) { p->err = L001_JSON_ERR_INVALID_NUMBER; return NULL; }
    size_t int_start = p->pos;
    if (p->data[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->len && p->data[p->pos] >= '0' && p->data[p->pos] <= '9') {
            p->err = L001_JSON_ERR_INVALID_NUMBER; return NULL;
        }
    } else if (p->data[p->pos] >= '1' && p->data[p->pos] <= '9') {
        while (p->pos < p->len && p->data[p->pos] >= '0' && p->data[p->pos] <= '9') p->pos++;
    } else {
        p->err = L001_JSON_ERR_INVALID_NUMBER; return NULL;
    }
    int is_float = 0;
    if (p->pos < p->len && p->data[p->pos] == '.') {
        is_float = 1;
        p->pos++;
        if (p->pos >= p->len || p->data[p->pos] < '0' || p->data[p->pos] > '9') {
            p->err = L001_JSON_ERR_INVALID_NUMBER; return NULL;
        }
        while (p->pos < p->len && p->data[p->pos] >= '0' && p->data[p->pos] <= '9') p->pos++;
    }
    if (p->pos < p->len && (p->data[p->pos] == 'e' || p->data[p->pos] == 'E')) {
        is_float = 1;
        p->pos++;
        if (p->pos < p->len && (p->data[p->pos] == '+' || p->data[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || p->data[p->pos] < '0' || p->data[p->pos] > '9') {
            p->err = L001_JSON_ERR_INVALID_NUMBER; return NULL;
        }
        while (p->pos < p->len && p->data[p->pos] >= '0' && p->data[p->pos] <= '9') p->pos++;
    }
    size_t nlen = p->pos - start;
    l001_json_node *node = l001_json_alloc_node(L001_JSON_KIND_NUMBER);
    if (!node) { p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
    if (!is_float) {
        uint64_t acc = 0;
        uint64_t limit = neg ? ((uint64_t)INT64_MAX + 1ULL) : (uint64_t)INT64_MAX;
        int overflow = 0;
        for (size_t i = int_start; i < p->pos; ++i) {
            uint64_t digit = (uint64_t)(p->data[i] - '0');
            if (acc > (limit - digit) / 10ULL) { overflow = 1; break; }
            acc = acc * 10ULL + digit;
        }
        if (!overflow) {
            node->has_i64 = 1U;
            if (neg) {
                node->i64_val = (acc == (uint64_t)INT64_MAX + 1ULL) ? INT64_MIN : -(int64_t)acc;
            } else {
                node->i64_val = (int64_t)acc;
            }
            node->f64_val = (double)node->i64_val;
            return node;
        }
    }
    char stack_buf[128];
    char *tmp = nlen < sizeof(stack_buf) ? stack_buf : (char *)malloc(nlen + 1);
    if (!tmp) { free(node); p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
    memcpy(tmp, p->data + start, nlen);
    tmp[nlen] = '\0';
    errno = 0;
    char *endptr = NULL;
    double dv = strtod(tmp, &endptr);
    int bad = (endptr != tmp + nlen) || !isfinite(dv) || (errno == ERANGE && fabs(dv) > 1.0);
    if (tmp != stack_buf) free(tmp);
    if (bad) {
        free(node);
        p->err = L001_JSON_ERR_INVALID_NUMBER;
        return NULL;
    }
    node->has_i64 = 0U;
    node->i64_val = 0;
    node->f64_val = dv;
    return node;
}

static l001_json_node *l001_json_parse_value(l001_json_parser *p, int depth) {
    l001_json_skip_ws(p);
    if (p->pos >= p->len) { p->err = L001_JSON_ERR_UNEXPECTED_EOF; return NULL; }
    unsigned char c = p->data[p->pos];
    if (c == 'n') {
        if (p->pos + 4 <= p->len && memcmp(p->data + p->pos, "null", 4) == 0) {
            p->pos += 4;
            l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_NULL);
            if (!n) p->err = L001_JSON_ERR_OUT_OF_MEMORY;
            return n;
        }
        p->err = p->pos + 4 > p->len ? L001_JSON_ERR_UNEXPECTED_EOF : L001_JSON_ERR_INVALID_SYNTAX;
        return NULL;
    }
    if (c == 't') {
        if (p->pos + 4 <= p->len && memcmp(p->data + p->pos, "true", 4) == 0) {
            p->pos += 4;
            l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_BOOL);
            if (!n) { p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
            n->bool_val = 1U;
            return n;
        }
        p->err = p->pos + 4 > p->len ? L001_JSON_ERR_UNEXPECTED_EOF : L001_JSON_ERR_INVALID_SYNTAX;
        return NULL;
    }
    if (c == 'f') {
        if (p->pos + 5 <= p->len && memcmp(p->data + p->pos, "false", 5) == 0) {
            p->pos += 5;
            l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_BOOL);
)C",
R"C(            if (!n) { p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
            n->bool_val = 0U;
            return n;
        }
        p->err = p->pos + 5 > p->len ? L001_JSON_ERR_UNEXPECTED_EOF : L001_JSON_ERR_INVALID_SYNTAX;
        return NULL;
    }
    if (c == '"') {
        unsigned char *sbuf = NULL;
        size_t slen = 0;
        if (!l001_json_parse_raw_string(p, &sbuf, &slen)) return NULL;
        l001_json_node *n = l001_json_alloc_node(L001_JSON_KIND_STRING);
        if (!n) { free(sbuf); p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
        n->str_data = sbuf;
        n->str_len = slen;
        return n;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return l001_json_parse_number(p);
    }
    if (c == '[') {
        if (depth >= L001_JSON_MAX_DEPTH) { p->err = L001_JSON_ERR_DEPTH_LIMIT; return NULL; }
        p->pos++;
        l001_json_node *arr = l001_json_alloc_node(L001_JSON_KIND_ARRAY);
        if (!arr) { p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
        l001_json_skip_ws(p);
        if (p->pos < p->len && p->data[p->pos] == ']') { p->pos++; return arr; }
        for (;;) {
            l001_json_node *elem = l001_json_parse_value(p, depth + 1);
            if (!elem) { l001_json_release_node(arr); return NULL; }
            if (l001_json_arr_push(arr, elem) != 0) {
                l001_json_release_node(elem);
                l001_json_release_node(arr);
                p->err = L001_JSON_ERR_OUT_OF_MEMORY;
                return NULL;
            }
            l001_json_skip_ws(p);
            if (p->pos >= p->len) { l001_json_release_node(arr); p->err = L001_JSON_ERR_UNEXPECTED_EOF; return NULL; }
            if (p->data[p->pos] == ']') { p->pos++; return arr; }
            if (p->data[p->pos] != ',') { l001_json_release_node(arr); p->err = L001_JSON_ERR_INVALID_SYNTAX; return NULL; }
            p->pos++;
        }
    }
    if (c == '{') {
        if (depth >= L001_JSON_MAX_DEPTH) { p->err = L001_JSON_ERR_DEPTH_LIMIT; return NULL; }
        p->pos++;
        l001_json_node *obj = l001_json_alloc_node(L001_JSON_KIND_OBJECT);
        if (!obj) { p->err = L001_JSON_ERR_OUT_OF_MEMORY; return NULL; }
        l001_json_skip_ws(p);
        if (p->pos < p->len && p->data[p->pos] == '}') { p->pos++; return obj; }
        for (;;) {
            l001_json_skip_ws(p);
            if (p->pos >= p->len) { l001_json_release_node(obj); p->err = L001_JSON_ERR_UNEXPECTED_EOF; return NULL; }
            if (p->data[p->pos] != '"') { l001_json_release_node(obj); p->err = L001_JSON_ERR_INVALID_SYNTAX; return NULL; }
            unsigned char *kbuf = NULL;
            size_t klen = 0;
            if (!l001_json_parse_raw_string(p, &kbuf, &klen)) { l001_json_release_node(obj); return NULL; }
            l001_json_skip_ws(p);
            if (p->pos >= p->len || p->data[p->pos] != ':') {
                free(kbuf);
                l001_json_release_node(obj);
                p->err = p->pos >= p->len ? L001_JSON_ERR_UNEXPECTED_EOF : L001_JSON_ERR_INVALID_SYNTAX;
                return NULL;
            }
            p->pos++;
            l001_json_node *val = l001_json_parse_value(p, depth + 1);
            if (!val) { free(kbuf); l001_json_release_node(obj); return NULL; }
            if (l001_json_obj_put(obj, kbuf, klen, val) != 0) {
                free(kbuf);
                l001_json_release_node(val);
                l001_json_release_node(obj);
                p->err = L001_JSON_ERR_OUT_OF_MEMORY;
                return NULL;
            }
            l001_json_skip_ws(p);
            if (p->pos >= p->len) { l001_json_release_node(obj); p->err = L001_JSON_ERR_UNEXPECTED_EOF; return NULL; }
            if (p->data[p->pos] == '}') { p->pos++; return obj; }
            if (p->data[p->pos] != ',') { l001_json_release_node(obj); p->err = L001_JSON_ERR_INVALID_SYNTAX; return NULL; }
            p->pos++;
        }
    }
    p->err = L001_JSON_ERR_INVALID_SYNTAX;
    return NULL;
}

static int l001_json_parse_text(const l001_text *input, l001_json *out) {
    l001_json_parser p = { input->data, input->length, 0, -1 };
    l001_json_node *root = l001_json_parse_value(&p, 0);
    if (!root) return p.err >= 0 ? p.err : L001_JSON_ERR_INVALID_SYNTAX;
    l001_json_skip_ws(&p);
    if (p.pos != p.len) {
        l001_json_release_node(root);
        return L001_JSON_ERR_TRAILING_TOKENS;
    }
    out->node = root;
    return -1;
}

static int l001_json_emit_escaped(unsigned char **buf, size_t *len, size_t *cap,
                                  const unsigned char *s, size_t slen) {
    unsigned char q = '"';
    if (!l001_json_buf_append(buf, len, cap, &q, 1)) return 0;
    for (size_t i = 0; i < slen; ++i) {
        unsigned char c = s[i];
        const char *esc = NULL;
        char hexbuf[7];
        size_t elen = 0;
        switch (c) {
            case '"': esc = "\\\""; elen = 2; break;
            case '\\': esc = "\\\\"; elen = 2; break;
            case '\b': esc = "\\b"; elen = 2; break;
            case '\f': esc = "\\f"; elen = 2; break;
            case '\n': esc = "\\n"; elen = 2; break;
            case '\r': esc = "\\r"; elen = 2; break;
            case '\t': esc = "\\t"; elen = 2; break;
            default:
                if (c < 0x20U) {
                    snprintf(hexbuf, sizeof(hexbuf), "\\u%04x", (unsigned)c);
                    esc = hexbuf;
                    elen = 6;
                }
                break;
        }
        if (esc) {
            if (!l001_json_buf_append(buf, len, cap, (const unsigned char *)esc, elen)) return 0;
        } else {
            if (!l001_json_buf_append(buf, len, cap, &c, 1)) return 0;
        }
    }
    return l001_json_buf_append(buf, len, cap, &q, 1);
}

static l001_text l001_json_stringify_val(const l001_json *src, int line) {
    typedef struct {
        const l001_json_node *node;
        size_t idx;
    } fmt_frame;
    unsigned char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    size_t scap = 32;
    size_t sp = 0;
    fmt_frame *stack = (fmt_frame *)malloc(scap * sizeof(fmt_frame));
    if (!stack) l001_json_resource_trap(line, "out of memory");
    stack[sp++] = (fmt_frame){src->node, 0};
    int ok = 1;
    while (sp > 0 && ok) {
        fmt_frame *top = &stack[sp - 1];
        const l001_json_node *n = top->node;
        if (!n || n->kind == L001_JSON_KIND_NULL) {
            ok = l001_json_buf_append(&buf, &len, &cap, (const unsigned char *)"null", 4);
            sp--;
        } else if (n->kind == L001_JSON_KIND_BOOL) {
            if (n->bool_val) ok = l001_json_buf_append(&buf, &len, &cap, (const unsigned char *)"true", 4);
            else ok = l001_json_buf_append(&buf, &len, &cap, (const unsigned char *)"false", 5);
            sp--;
        } else if (n->kind == L001_JSON_KIND_NUMBER) {
            char nbuf[64];
            int w = n->has_i64
                ? snprintf(nbuf, sizeof(nbuf), "%" PRId64, n->i64_val)
                : snprintf(nbuf, sizeof(nbuf), "%.17g", n->f64_val);
            if (w < 0 || (size_t)w >= sizeof(nbuf)) ok = 0;
            else ok = l001_json_buf_append(&buf, &len, &cap, (const unsigned char *)nbuf, (size_t)w);
            sp--;
        } else if (n->kind == L001_JSON_KIND_STRING) {
            ok = l001_json_emit_escaped(&buf, &len, &cap, n->str_data, n->str_len);
            sp--;
        } else if (n->kind == L001_JSON_KIND_ARRAY) {
            if (top->idx == 0) {
                unsigned char lb = '[';
                ok = l001_json_buf_append(&buf, &len, &cap, &lb, 1);
            }
            if (!ok) break;
            if (top->idx < n->len) {
                if (top->idx > 0) {
                    unsigned char cm = ',';
                    ok = l001_json_buf_append(&buf, &len, &cap, &cm, 1);
                }
                const l001_json_node *child = n->items[top->idx++];
                if (ok) {
                    if (sp == scap) {
                        size_t next = scap * 2;
                        fmt_frame *ns = (fmt_frame *)realloc(stack, next * sizeof(fmt_frame));
                        if (!ns) { ok = 0; break; }
                        stack = ns;
                        scap = next;
                    }
                    stack[sp++] = (fmt_frame){child, 0};
                }
            } else {
                unsigned char rb = ']';
                ok = l001_json_buf_append(&buf, &len, &cap, &rb, 1);
                sp--;
            }
        } else if (n->kind == L001_JSON_KIND_OBJECT) {
            if (top->idx == 0) {
                unsigned char lb = '{';
                ok = l001_json_buf_append(&buf, &len, &cap, &lb, 1);
            }
            if (!ok) break;
            if (top->idx < n->len) {
                if (top->idx > 0) {
                    unsigned char cm = ',';
                    ok = l001_json_buf_append(&buf, &len, &cap, &cm, 1);
                }
                const l001_json_entry *ent = &n->entries[top->idx++];
                if (ok) ok = l001_json_emit_escaped(&buf, &len, &cap, ent->key, ent->key_len);
                if (ok) {
                    unsigned char cl = ':';
                    ok = l001_json_buf_append(&buf, &len, &cap, &cl, 1);
                }
                if (ok) {
                    if (sp == scap) {
                        size_t next = scap * 2;
                        fmt_frame *ns = (fmt_frame *)realloc(stack, next * sizeof(fmt_frame));
                        if (!ns) { ok = 0; break; }
                        stack = ns;
                        scap = next;
                    }
                    stack[sp++] = (fmt_frame){ent->val, 0};
                }
            } else {
                unsigned char rb = '}';
                ok = l001_json_buf_append(&buf, &len, &cap, &rb, 1);
                sp--;
            }
        } else {
            sp--;
        }
    }
    free(stack);
)C",
R"C(    if (!ok) { free(buf); l001_json_resource_trap(line, "out of memory"); }
    l001_text res = l001_text_from_utf8(buf, len, line);
    free(buf);
    return res;
}

static const l001_json_node *l001_json_find_key(const l001_json_node *obj, const l001_text *key) {
    if (!obj || obj->kind != L001_JSON_KIND_OBJECT) return NULL;
    for (size_t i = 0; i < obj->len; ++i) {
        if (obj->entries[i].key_len == key->length &&
            (key->length == 0 || memcmp(obj->entries[i].key, key->data, key->length) == 0))
            return obj->entries[i].val;
    }
    return NULL;
}
)C"
};

} // namespace l001
