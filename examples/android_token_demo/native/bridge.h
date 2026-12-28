/* L001 - Created by RavenFrostStudios. */
#ifndef L001_DEMO_BRIDGE_H
#define L001_DEMO_BRIDGE_H

#include <stddef.h>

enum { L001_DEMO_MAX_INPUT = 4096, L001_DEMO_MAX_REPLY = 128 };

typedef struct {
    int status;
    unsigned char id;
    char text[L001_DEMO_MAX_REPLY];
} l001_demo_prediction;

l001_demo_prediction l001_demo_predict(const unsigned char *path, size_t path_size,
                                      const unsigned char *prompt, size_t prompt_size);

#endif
