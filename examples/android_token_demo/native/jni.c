/* L001 - Created by RavenFrostStudios. */
#include "bridge.h"
#include <jni.h>
#include <string.h>

JNIEXPORT jbyteArray JNICALL
Java_com_ravenfroststudios_l001demo_NativeModel_predictBytes(
    JNIEnv *env, jobject self, jbyteArray path, jbyteArray prompt) {
    (void)self;
    if (!path || !prompt) return NULL;
    jsize path_size = (*env)->GetArrayLength(env, path);
    jsize prompt_size = (*env)->GetArrayLength(env, prompt);
    unsigned char path_bytes[L001_DEMO_MAX_INPUT];
    unsigned char prompt_bytes[L001_DEMO_MAX_INPUT];
    if (path_size <= L001_DEMO_MAX_INPUT && prompt_size <= L001_DEMO_MAX_INPUT) {
        (*env)->GetByteArrayRegion(env, path, 0, path_size, (jbyte *)path_bytes);
        if ((*env)->ExceptionCheck(env)) return NULL;
        (*env)->GetByteArrayRegion(env, prompt, 0, prompt_size, (jbyte *)prompt_bytes);
        if ((*env)->ExceptionCheck(env)) return NULL;
    }
    l001_demo_prediction reply = l001_demo_predict(path_bytes, (size_t)path_size,
                                                   prompt_bytes, (size_t)prompt_size);
    jbyte wire[L001_DEMO_MAX_REPLY + 2] = { (jbyte)reply.status, (jbyte)reply.id };
    jsize length = (jsize)strlen(reply.text);
    memcpy(wire + 2, reply.text, (size_t)length);
    jbyteArray response = (*env)->NewByteArray(env, length + 2);
    if (response) (*env)->SetByteArrayRegion(env, response, 0, length + 2, wire);
    return response;
}
