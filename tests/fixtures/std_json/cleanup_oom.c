// L001 - Created by RavenFrostStudios.
// Exercise the emitted runtime with a failing allocator, including its error paths.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static size_t budget, live, attempts;

static int allow_allocation(void) {
    ++attempts;
    if (budget == 0) return 0;
    --budget;
    return 1;
}

static void *test_malloc(size_t size) {
    void *result = allow_allocation() ? malloc(size) : NULL;
    if (result) ++live;
    return result;
}

static void *test_calloc(size_t count, size_t size) {
    void *result = allow_allocation() ? calloc(count, size) : NULL;
    if (result) ++live;
    return result;
}

static void *test_realloc(void *ptr, size_t size) {
    int fresh = ptr == NULL;
    void *result = allow_allocation() ? realloc(ptr, size) : NULL;
    if (fresh && result) ++live;
    return result;
}

static void test_free(void *ptr) {
    if (ptr) --live;
    free(ptr);
}

#define malloc test_malloc
#define calloc test_calloc
#define realloc test_realloc
#define free test_free
#define main l001_fixture_main
#include "ops.c"
#undef main
#undef free
#undef realloc
#undef calloc
#undef malloc

int main(void) {
    static const unsigned char input[] =
        "{\"k\":[1,{\"nested\":\"value\"}],\"k\":[null,1,2,3,4,5],\"s\":\"end\"}";
    l001_text text = {input, sizeof(input) - 1, NULL};
    for (size_t limit = 0; limit < 256; ++limit) {
        l001_json parsed = {NULL};
        budget = limit;
        attempts = 0;
        int err = l001_json_parse_text(&text, &parsed);
        if (err < 0) {
            size_t before = attempts;
            budget = 0;
            l001_json_release_node(parsed.node);
            if (attempts != before || live != 0) return 1;
            printf("JSON_OOM_CASES=%zu\n", limit + 1);
            return 0;
        }
        if (err != L001_JSON_ERR_OUT_OF_MEMORY || live != 0 || parsed.node) return 2;
    }
    fputs("fixture never parsed within its allocation budget\n", stderr);
    return 3;
}
