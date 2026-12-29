// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include <array>

namespace l001 {

// Modular C17 runtime for scoped hermetic IoMock capabilities (ADR 0078).
// Split into <8 KB chunks to stay well below MSVC's 16 KB C2026 string literal limit.
inline constexpr std::array<const char*, 3> kL001IoMockRuntimeC17Parts = {
R"C(#define L001_HAS_IO_MOCK 1
#ifndef ENOSYS
#define ENOSYS 38
#endif
#ifndef EISDIR
#define EISDIR 21
#endif
typedef struct {
    unsigned char *path;
    size_t path_len;
    unsigned char *data;
    size_t data_len;
} l001_io_mock_file;
typedef struct {
    unsigned char *path;
    size_t path_len;
} l001_io_mock_dir;
typedef struct {
    unsigned char *key;
    size_t key_len;
    unsigned char *val;
    size_t val_len;
} l001_io_mock_env_entry;
typedef struct {
    unsigned char *data;
    size_t len;
} l001_io_mock_arg;
typedef struct l001_io_mock_state {
    struct l001_io_mock_state *prev;
    unsigned char *stdout_buf;
    size_t stdout_len;
    size_t stdout_cap;
    unsigned char *stderr_buf;
    size_t stderr_len;
    size_t stderr_cap;
    unsigned char *cwd;
    size_t cwd_len;
    l001_io_mock_file *files;
    size_t files_len;
    size_t files_cap;
    l001_io_mock_dir *dirs;
    size_t dirs_len;
    size_t dirs_cap;
    l001_io_mock_env_entry *envs;
    size_t envs_len;
    size_t envs_cap;
    l001_io_mock_arg *args;
    size_t args_len;
} l001_io_mock_state;
typedef struct {
    l001_io_mock_state *state;
} l001_io_mock;
_Static_assert(sizeof(l001_io_mock) == 8 && _Alignof(l001_io_mock) == 8, "L001 IoMock layout mismatch");
extern l001_io_mock_state *l001_active_io_mock;
static unsigned char *l001_io_mock_dup_bytes(const unsigned char *src, size_t len) {
    unsigned char *buf = (unsigned char *)malloc(len ? len : 1);
    if (!buf) return NULL;
    if (len && src) memcpy(buf, src, len);
    return buf;
}
static int l001_io_mock_bytes_eq(const unsigned char *a, size_t alen,
                                 const unsigned char *b, size_t blen) {
    return alen == blen && (alen == 0 || memcmp(a, b, alen) == 0);
}
static int l001_io_mock_norm_path(const l001_io_mock_state *s, const l001_text *path,
                                  unsigned char **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    if (!path || path->length == 0) return ENOENT;
    if (memchr(path->data, 0, path->length)) return EINVAL;
    if (path->length == SIZE_MAX) return ENAMETOOLONG;
    unsigned char *buf = (unsigned char *)malloc(path->length + 1);
    if (!buf) return ENOMEM;
    size_t len = 0;
    for (size_t i = 0; i < path->length; ++i) {
        unsigned char c = path->data[i];
        if (c == '\\') c = '/';
        if (c == '/' && len > 0 && buf[len - 1] == '/') continue;
        buf[len++] = c;
    }
    while (len > 1 && buf[len - 1] == '/') --len;
    size_t start = 0;
    while (len - start >= 2 && buf[start] == '.' && buf[start + 1] == '/') {
        start += 2;
        while (start < len && buf[start] == '/') ++start;
    }
    if (start > 0) {
        len -= start;
        if (len > 0) memmove(buf, buf + start, len);
    }
    if (len == 0 || (len == 1 && buf[0] == '.')) {
        free(buf);
        if (s && s->cwd && s->cwd_len > 0) {
            unsigned char *copy = l001_io_mock_dup_bytes(s->cwd, s->cwd_len);
            if (!copy) return ENOMEM;
            *out_buf = copy;
            *out_len = s->cwd_len;
            return 0;
        }
        unsigned char *dot = l001_io_mock_dup_bytes((const unsigned char *)".", 1);
        if (!dot) return ENOMEM;
        *out_buf = dot;
        *out_len = 1;
        return 0;
    }
    *out_buf = buf;
    *out_len = len;
    return 0;
}
static size_t l001_io_mock_find_file(const l001_io_mock_state *s,
                                     const unsigned char *norm, size_t len) {
    for (size_t i = 0; i < s->files_len; ++i) {
        if (l001_io_mock_bytes_eq(s->files[i].path, s->files[i].path_len, norm, len))
            return i;
    }
    return SIZE_MAX;
}
static size_t l001_io_mock_find_dir(const l001_io_mock_state *s,
                                    const unsigned char *norm, size_t len) {
    for (size_t i = 0; i < s->dirs_len; ++i) {
        if (l001_io_mock_bytes_eq(s->dirs[i].path, s->dirs[i].path_len, norm, len))
            return i;
    }
    return SIZE_MAX;
}
static int l001_io_mock_ensure_dir(l001_io_mock_state *s,
                                   const unsigned char *norm, size_t len) {
    if (l001_io_mock_find_dir(s, norm, len) != SIZE_MAX) return 0;
    if (s->dirs_len == s->dirs_cap) {
        size_t next = s->dirs_cap ? s->dirs_cap * 2 : 8;
        if (next > SIZE_MAX / sizeof(l001_io_mock_dir)) return EOVERFLOW;
        l001_io_mock_dir *grown = (l001_io_mock_dir *)realloc(s->dirs, next * sizeof(l001_io_mock_dir));
        if (!grown) return ENOMEM;
        s->dirs = grown;
        s->dirs_cap = next;
    }
    unsigned char *copy = l001_io_mock_dup_bytes(norm, len);
    if (!copy) return ENOMEM;
    s->dirs[s->dirs_len].path = copy;
    s->dirs[s->dirs_len].path_len = len;
    ++s->dirs_len;
    return 0;
}
static int l001_io_mock_ensure_parents(l001_io_mock_state *s,
                                       const unsigned char *norm, size_t len) {
    if (len > 0 && norm[0] == '/') {
        int err = l001_io_mock_ensure_dir(s, (const unsigned char *)"/", 1);
        if (err) return err;
    }
    for (size_t i = 1; i < len; ++i) {
        if (norm[i] == '/') {
            int err = l001_io_mock_ensure_dir(s, norm, i);
            if (err) return err;
        }
    }
    return 0;
}
)C",
R"C(static int l001_io_mock_upsert_file(l001_io_mock_state *s,
                                    const unsigned char *norm, size_t norm_len,
                                    const unsigned char *data, size_t data_len) {
    size_t idx = l001_io_mock_find_file(s, norm, norm_len);
    unsigned char *copy_data = l001_io_mock_dup_bytes(data, data_len);
    if (!copy_data) return ENOMEM;
    if (idx != SIZE_MAX) {
        free(s->files[idx].data);
        s->files[idx].data = copy_data;
        s->files[idx].data_len = data_len;
        return 0;
    }
    if (s->files_len == s->files_cap) {
        size_t next = s->files_cap ? s->files_cap * 2 : 8;
        if (next > SIZE_MAX / sizeof(l001_io_mock_file)) { free(copy_data); return EOVERFLOW; }
        l001_io_mock_file *grown = (l001_io_mock_file *)realloc(s->files, next * sizeof(l001_io_mock_file));
        if (!grown) { free(copy_data); return ENOMEM; }
        s->files = grown;
        s->files_cap = next;
    }
    unsigned char *copy_path = l001_io_mock_dup_bytes(norm, norm_len);
    if (!copy_path) { free(copy_data); return ENOMEM; }
    s->files[s->files_len].path = copy_path;
    s->files[s->files_len].path_len = norm_len;
    s->files[s->files_len].data = copy_data;
    s->files[s->files_len].data_len = data_len;
    ++s->files_len;
    return 0;
}
static int l001_io_mock_append_console(l001_io_mock_state *s, int is_err,
                                       const unsigned char *bytes, size_t len) {
    if (!len) return 1;
    unsigned char **buf = is_err ? &s->stderr_buf : &s->stdout_buf;
    size_t *cur_len = is_err ? &s->stderr_len : &s->stdout_len;
    size_t *cur_cap = is_err ? &s->stderr_cap : &s->stdout_cap;
    if (len > SIZE_MAX - *cur_len) return 0;
    size_t req = *cur_len + len;
    if (req > *cur_cap) {
        size_t next = *cur_cap ? *cur_cap : 64;
        while (next < req) {
            if (next > SIZE_MAX / 2) { next = req; break; }
            next *= 2;
        }
        unsigned char *grown = (unsigned char *)realloc(*buf, next);
        if (!grown) return 0;
        *buf = grown;
        *cur_cap = next;
    }
    memcpy(*buf + *cur_len, bytes, len);
    *cur_len = req;
    return 1;
}
static int l001_io_mock_fs_read(const l001_io_mock_state *s, const l001_text *path,
                                l001_fs_buffer *output) {
    *output = (l001_fs_buffer){NULL, 0, 0};
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(s, path, &norm, &norm_len);
    if (err) return err;
    if (l001_io_mock_find_dir(s, norm, norm_len) != SIZE_MAX) { free(norm); return EISDIR; }
    size_t idx = l001_io_mock_find_file(s, norm, norm_len);
    free(norm);
    if (idx == SIZE_MAX) return ENOENT;
    size_t n = s->files[idx].data_len;
    if (n > 0) {
        unsigned char *buf = (unsigned char *)malloc(n);
        if (!buf) return ENOMEM;
        memcpy(buf, s->files[idx].data, n);
        output->data = buf;
        output->length = n;
        output->capacity = n;
    }
    return 0;
}
static int l001_io_mock_fs_write(l001_io_mock_state *s, const l001_text *path,
                                 const unsigned char *bytes, size_t length) {
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(s, path, &norm, &norm_len);
    if (err) return err;
    if (l001_io_mock_find_dir(s, norm, norm_len) != SIZE_MAX) { free(norm); return EISDIR; }
    size_t slash = SIZE_MAX;
    for (size_t i = norm_len; i > 0; --i) {
        if (norm[i - 1] == '/') { slash = i - 1; break; }
    }
    if (slash != SIZE_MAX) {
        const unsigned char *parent = (slash == 0) ? (const unsigned char *)"/" : norm;
        size_t parent_len = (slash == 0) ? 1 : slash;
        if (l001_io_mock_find_file(s, parent, parent_len) != SIZE_MAX) { free(norm); return ENOTDIR; }
        if (l001_io_mock_find_dir(s, parent, parent_len) == SIZE_MAX) { free(norm); return ENOENT; }
    }
    err = l001_io_mock_upsert_file(s, norm, norm_len, bytes, length);
    free(norm);
    return err;
}
static uint8_t l001_io_mock_fs_exists(const l001_io_mock_state *s, const l001_text *path) {
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    if (l001_io_mock_norm_path(s, path, &norm, &norm_len) != 0) return 0;
    uint8_t ok = (l001_io_mock_find_file(s, norm, norm_len) != SIZE_MAX ||
                  l001_io_mock_find_dir(s, norm, norm_len) != SIZE_MAX) ? 1 : 0;
    free(norm);
    return ok;
}
static uint8_t l001_io_mock_fs_is_file(const l001_io_mock_state *s, const l001_text *path) {
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    if (l001_io_mock_norm_path(s, path, &norm, &norm_len) != 0) return 0;
    uint8_t ok = (l001_io_mock_find_file(s, norm, norm_len) != SIZE_MAX) ? 1 : 0;
    free(norm);
    return ok;
}
static uint8_t l001_io_mock_fs_is_dir(const l001_io_mock_state *s, const l001_text *path) {
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    if (l001_io_mock_norm_path(s, path, &norm, &norm_len) != 0) return 0;
    uint8_t ok = (l001_io_mock_find_dir(s, norm, norm_len) != SIZE_MAX) ? 1 : 0;
    free(norm);
    return ok;
}
static int l001_io_mock_fs_mkdir_all(l001_io_mock_state *s, const l001_text *path) {
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(s, path, &norm, &norm_len);
    if (err) return err;
    for (size_t i = 1; i < norm_len; ++i) {
        if (norm[i] == '/' && l001_io_mock_find_file(s, norm, i) != SIZE_MAX) {
            free(norm);
            return ENOTDIR;
        }
    }
    if (l001_io_mock_find_file(s, norm, norm_len) != SIZE_MAX) { free(norm); return EEXIST; }
    err = l001_io_mock_ensure_parents(s, norm, norm_len);
    if (!err) err = l001_io_mock_ensure_dir(s, norm, norm_len);
    free(norm);
    return err;
}
)C",
R"C(static int l001_io_mock_text_cmp(const void *a, const void *b) {
    const l001_text *ta = (const l001_text *)a;
    const l001_text *tb = (const l001_text *)b;
    size_t n = ta->length < tb->length ? ta->length : tb->length;
    int cmp = n ? memcmp(ta->data, tb->data, n) : 0;
    if (cmp != 0) return cmp;
    return ta->length < tb->length ? -1 : (ta->length > tb->length ? 1 : 0);
}
static int l001_io_mock_direct_child(const unsigned char *dir, size_t dir_len,
                                     const unsigned char *cand, size_t cand_len,
                                     const unsigned char **child_out, size_t *child_len_out) {
    size_t start = 0;
    if (dir_len == 1 && dir[0] == '/') {
        if (cand_len <= 1 || cand[0] != '/') return 0;
        start = 1;
    } else {
        if (cand_len <= dir_len + 1 || memcmp(cand, dir, dir_len) != 0 || cand[dir_len] != '/')
            return 0;
        start = dir_len + 1;
    }
    size_t clen = cand_len - start;
    if (memchr(cand + start, '/', clen) != NULL) return 0;
    *child_out = cand + start;
    *child_len_out = clen;
    return 1;
}
static int l001_io_mock_list_push_unique(l001_text **items, size_t *len, size_t *cap,
                                         const unsigned char *name, size_t name_len) {
    for (size_t i = 0; i < *len; ++i) {
        if (l001_io_mock_bytes_eq((*items)[i].data, (*items)[i].length, name, name_len)) return 0;
    }
    if (!l001_valid_utf8(name, name_len)) return EILSEQ;
    if (*len == *cap) {
        size_t next = *cap ? *cap * 2 : 8;
        if (next > SIZE_MAX / sizeof(l001_text)) return EOVERFLOW;
        l001_text *grown = (l001_text *)realloc(*items, next * sizeof(l001_text));
        if (!grown) return ENOMEM;
        *items = grown;
        *cap = next;
    }
    l001_text item = {NULL, 0, NULL};
    int err = l001_text_try_copy_valid(name, name_len, &item);
    if (err) return err;
    (*items)[(*len)++] = item;
    return 0;
}
static int l001_io_mock_fs_list_dir(const l001_io_mock_state *s, const l001_text *path,
                                    l001_text **out_items, size_t *out_len, size_t *out_cap) {
    *out_items = NULL;
    *out_len = 0;
    *out_cap = 0;
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(s, path, &norm, &norm_len);
    if (err) return err;
    if (l001_io_mock_find_file(s, norm, norm_len) != SIZE_MAX) { free(norm); return ENOTDIR; }
    if (l001_io_mock_find_dir(s, norm, norm_len) == SIZE_MAX) { free(norm); return ENOENT; }
    l001_text *items = NULL;
    size_t len = 0, cap = 0;
    for (size_t i = 0; !err && i < s->files_len; ++i) {
        const unsigned char *child = NULL;
        size_t clen = 0;
        if (l001_io_mock_direct_child(norm, norm_len, s->files[i].path, s->files[i].path_len, &child, &clen))
            err = l001_io_mock_list_push_unique(&items, &len, &cap, child, clen);
    }
    for (size_t i = 0; !err && i < s->dirs_len; ++i) {
        const unsigned char *child = NULL;
        size_t clen = 0;
        if (l001_io_mock_direct_child(norm, norm_len, s->dirs[i].path, s->dirs[i].path_len, &child, &clen))
            err = l001_io_mock_list_push_unique(&items, &len, &cap, child, clen);
    }
    free(norm);
    if (err) {
        for (size_t i = 0; i < len; ++i) free(items[i].owner);
        free(items);
        return err;
    }
    if (len > 1) qsort(items, len, sizeof(l001_text), l001_io_mock_text_cmp);
    *out_items = items;
    *out_len = len;
    *out_cap = cap;
    return 0;
}
static int l001_io_mock_env_get(const l001_io_mock_state *s, const l001_text *name,
                                l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
    if (!name || name->length == 0) return 0;
    for (size_t i = 0; i < s->envs_len; ++i) {
        if (l001_io_mock_bytes_eq(s->envs[i].key, s->envs[i].key_len, name->data, name->length)) {
            *out = l001_text_from_utf8(s->envs[i].val, s->envs[i].val_len, line);
            return 1;
        }
    }
    return 0;
}
static int l001_io_mock_cwd_get(const l001_io_mock_state *s, l001_text *out) {
    *out = (l001_text){NULL, 0, NULL};
    return l001_text_try_copy_valid(s->cwd, s->cwd_len, out);
}
static l001_io_mock l001_io_mock_begin(int line) {
    l001_io_mock_state *s = (l001_io_mock_state *)calloc(1, sizeof(l001_io_mock_state));
    if (!s) l001_text_resource_trap(line, "out of memory");
    const unsigned char def_cwd[] = "/mock";
    s->cwd = l001_io_mock_dup_bytes(def_cwd, 5);
    if (!s->cwd) { free(s); l001_text_resource_trap(line, "out of memory"); }
    s->cwd_len = 5;
    if (l001_io_mock_ensure_dir(s, (const unsigned char *)"/", 1) != 0 ||
        l001_io_mock_ensure_dir(s, def_cwd, 5) != 0) {
        for (size_t i = 0; i < s->dirs_len; ++i) free(s->dirs[i].path);
        free(s->dirs);
        free(s->cwd);
        free(s);
        l001_text_resource_trap(line, "out of memory");
    }
    s->prev = l001_active_io_mock;
    l001_active_io_mock = s;
    return (l001_io_mock){s};
}
static void l001_io_mock_release(l001_io_mock_state *s) {
    if (!s) return;
    l001_io_mock_state **cur = &l001_active_io_mock;
    while (*cur) {
        if (*cur == s) { *cur = s->prev; break; }
        cur = &((*cur)->prev);
    }
    s->prev = NULL;
    free(s->stdout_buf);
    free(s->stderr_buf);
    free(s->cwd);
    for (size_t i = 0; i < s->files_len; ++i) {
        free(s->files[i].path);
        free(s->files[i].data);
    }
    free(s->files);
    for (size_t i = 0; i < s->dirs_len; ++i) free(s->dirs[i].path);
    free(s->dirs);
    for (size_t i = 0; i < s->envs_len; ++i) {
        free(s->envs[i].key);
        free(s->envs[i].val);
    }
    free(s->envs);
    for (size_t i = 0; i < s->args_len; ++i) free(s->args[i].data);
    free(s->args);
    free(s);
}
static void l001_io_mock_set_file(l001_io_mock *mock, const l001_text *path,
                                  const l001_text *content, int line) {
    if (!mock || !mock->state) return;
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(mock->state, path, &norm, &norm_len);
    if (err) l001_text_resource_trap(line, "invalid mock file path");
    err = l001_io_mock_ensure_parents(mock->state, norm, norm_len);
    if (!err) err = l001_io_mock_upsert_file(mock->state, norm, norm_len, content->data, content->length);
    free(norm);
    if (err) l001_text_resource_trap(line, "out of memory");
}
static void l001_io_mock_set_env(l001_io_mock *mock, const l001_text *key,
                                 const l001_text *val, int line) {
    if (!mock || !mock->state || !key) return;
    l001_io_mock_state *s = mock->state;
    unsigned char *val_copy = l001_io_mock_dup_bytes(val->data, val->length);
    if (!val_copy) l001_text_resource_trap(line, "out of memory");
    for (size_t i = 0; i < s->envs_len; ++i) {
        if (l001_io_mock_bytes_eq(s->envs[i].key, s->envs[i].key_len, key->data, key->length)) {
            free(s->envs[i].val);
            s->envs[i].val = val_copy;
            s->envs[i].val_len = val->length;
            return;
        }
    }
    if (s->envs_len == s->envs_cap) {
        size_t next = s->envs_cap ? s->envs_cap * 2 : 8;
        if (next > SIZE_MAX / sizeof(l001_io_mock_env_entry)) { free(val_copy); l001_text_resource_trap(line, "allocation overflow"); }
        l001_io_mock_env_entry *grown = (l001_io_mock_env_entry *)realloc(s->envs, next * sizeof(l001_io_mock_env_entry));
        if (!grown) { free(val_copy); l001_text_resource_trap(line, "out of memory"); }
        s->envs = grown;
        s->envs_cap = next;
    }
    unsigned char *key_copy = l001_io_mock_dup_bytes(key->data, key->length);
    if (!key_copy) { free(val_copy); l001_text_resource_trap(line, "out of memory"); }
    s->envs[s->envs_len].key = key_copy;
    s->envs[s->envs_len].key_len = key->length;
    s->envs[s->envs_len].val = val_copy;
    s->envs[s->envs_len].val_len = val->length;
    ++s->envs_len;
}
static void l001_io_mock_set_cwd(l001_io_mock *mock, const l001_text *path, int line) {
    if (!mock || !mock->state) return;
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    int err = l001_io_mock_norm_path(mock->state, path, &norm, &norm_len);
    if (err) l001_text_resource_trap(line, "invalid mock cwd path");
    err = l001_io_mock_ensure_parents(mock->state, norm, norm_len);
    if (!err) err = l001_io_mock_ensure_dir(mock->state, norm, norm_len);
    if (err) { free(norm); l001_text_resource_trap(line, "out of memory"); }
    free(mock->state->cwd);
    mock->state->cwd = norm;
    mock->state->cwd_len = norm_len;
}
static void l001_io_mock_set_args(l001_io_mock *mock, const l001_text *items,
                                  size_t count, int line) {
    if (!mock || !mock->state) return;
    l001_io_mock_state *s = mock->state;
    l001_io_mock_arg *next_args = NULL;
    if (count > 0) {
        if (count > SIZE_MAX / sizeof(l001_io_mock_arg)) l001_text_resource_trap(line, "allocation overflow");
        next_args = (l001_io_mock_arg *)calloc(count, sizeof(l001_io_mock_arg));
        if (!next_args) l001_text_resource_trap(line, "out of memory");
        for (size_t i = 0; i < count; ++i) {
            next_args[i].data = l001_io_mock_dup_bytes(items[i].data, items[i].length);
            if (!next_args[i].data) {
                for (size_t j = 0; j < i; ++j) free(next_args[j].data);
                free(next_args);
                l001_text_resource_trap(line, "out of memory");
            }
            next_args[i].len = items[i].length;
        }
    }
    for (size_t i = 0; i < s->args_len; ++i) free(s->args[i].data);
    free(s->args);
    s->args = next_args;
    s->args_len = count;
}
static l001_text l001_io_mock_stdout(const l001_io_mock *mock, int line) {
    if (!mock || !mock->state || mock->state->stdout_len == 0)
        return l001_text_allocate(0, line);
    return l001_text_from_utf8(mock->state->stdout_buf, mock->state->stdout_len, line);
}
static l001_text l001_io_mock_stderr(const l001_io_mock *mock, int line) {
    if (!mock || !mock->state || mock->state->stderr_len == 0)
        return l001_text_allocate(0, line);
    return l001_text_from_utf8(mock->state->stderr_buf, mock->state->stderr_len, line);
}
static int l001_io_mock_get_file(const l001_io_mock *mock, const l001_text *path,
                                 l001_text *out, int line) {
    *out = (l001_text){NULL, 0, NULL};
    if (!mock || !mock->state) return 0;
    unsigned char *norm = NULL;
    size_t norm_len = 0;
    if (l001_io_mock_norm_path(mock->state, path, &norm, &norm_len) != 0) return 0;
    size_t idx = l001_io_mock_find_file(mock->state, norm, norm_len);
    free(norm);
    if (idx == SIZE_MAX) return 0;
    const l001_io_mock_file *f = &mock->state->files[idx];
    if (!l001_valid_utf8(f->data, f->data_len)) return 0;
    *out = l001_text_from_utf8(f->data, f->data_len, line);
    return 1;
}
)C"
};

} // namespace l001
