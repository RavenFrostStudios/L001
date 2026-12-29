/* L001 - Created by RavenFrostStudios. */
/* Native bridge calling the exported C17 L001 prediction function (ADR 0076). */
#include "model.c"
#include "bridge.h"
#include <pthread.h>

static pthread_mutex_t prediction_lock = PTHREAD_MUTEX_INITIALIZER;
static l001_demo_prediction reply;
static unsigned int replies;

void l001_demo_reply(size_t id, l001_slice_const_u8 view) {
    if (++replies != 1 || id > 8 || view.length == 0 || view.length >= sizeof reply.text ||
        !view.data || memchr(view.data, 0, view.length) ||
        !l001_valid_utf8(view.data, view.length)) return;
    reply.id = (unsigned char)id;
    reply.status = id == 8 ? 1 : 0;
    memcpy(reply.text, view.data, view.length);
    reply.text[view.length] = 0;
}

static l001_demo_prediction failure(const char *text) {
    l001_demo_prediction prediction = { .status = 1, .id = 8 };
    strcpy(prediction.text, text);
    return prediction;
}

static int valid_arg(const unsigned char *bytes, size_t size) {
    return bytes && !memchr(bytes, 0, size) && l001_valid_utf8(bytes, size);
}

l001_demo_prediction l001_demo_predict(const unsigned char *path, size_t path_size,
                                      const unsigned char *prompt, size_t prompt_size) {
    if (prompt_size > L001_DEMO_MAX_INPUT) return failure("input_too_large");
    if (!path_size || path_size > L001_DEMO_MAX_INPUT ||
        !valid_arg(path, path_size) || path[0] != '/') return failure("invalid_checkpoint_path");
    if (!valid_arg(prompt, prompt_size)) return failure("invalid_prompt_encoding");

    l001_slice_const_u8 path_view = { path, path_size };
    l001_slice_const_u8 prompt_view = { prompt, prompt_size };

    if (pthread_mutex_lock(&prediction_lock) != 0) return failure("bridge_failure");
    reply = (l001_demo_prediction){ .status = -1 };
    replies = 0;
    int exit_code = (int)l001_demo_run_predict(path_view, prompt_view);
    l001_demo_prediction prediction = replies == 1 && exit_code == reply.status
        ? reply : failure("bridge_failure");
    replies = 0;
    reply = (l001_demo_prediction){0};
    pthread_mutex_unlock(&prediction_lock);
    return prediction;
}
