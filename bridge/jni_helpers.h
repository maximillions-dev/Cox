/* Included by the generated bindings. Cox strings are UTF-8 byte sequences.
 * Never pass their contents to NewStringUTF (which takes modified UTF-8).
 * A standard Java decoder handles U+0000, non-BMP characters and malformed input. */
#ifndef COX_JNI_HELPERS
#define COX_JNI_HELPERS
#include <jni.h>
#include <stdlib.h>
#include "embed.h"

static inline void cox_throw(JNIEnv *env, const char *name, const char *message) {
    if ((*env)->ExceptionCheck(env)) return;
    jclass ex = (*env)->FindClass(env, name);
    if (ex) (*env)->ThrowNew(env, ex, message);
}

static inline int cox_input(JNIEnv *env, jbyteArray input, CxArg *arg) {
    if (!input) {
        cox_throw(env, "java/lang/NullPointerException", "Missing string argument");
        return 0;
    }
    jsize n = (*env)->GetArrayLength(env, input);
    char *buf = malloc(n ? (size_t)n : 1);
    if (!buf) {
        cox_throw(env, "java/lang/OutOfMemoryError", "Cox string input");
        return 0;
    }
    *arg = (CxArg){CX_ABI_STR, 0, buf, (size_t)n};
    if (n) (*env)->GetByteArrayRegion(env, input, 0, n, (jbyte *)buf);
    return !(*env)->ExceptionCheck(env);
}

static inline jstring cox_text(JNIEnv *env, Value value) {
    size_t n = 0;
    const char *s = cx_bytes(value,&n);
    if (!s || n>INT32_MAX) {
        cox_throw(env, "java/lang/IllegalStateException", "Invalid Cox string result");
        return NULL;
    }
    jbyteArray bytes = (*env)->NewByteArray(env,(jsize)n);
    if (!bytes) return NULL;
    if (n) (*env)->SetByteArrayRegion(env,bytes,0,(jsize)n,(const jbyte *)s);
    if ((*env)->ExceptionCheck(env)) return NULL;
    jclass cls = (*env)->FindClass(env,"java/lang/String");
    if (!cls) return NULL;
    jmethodID init = (*env)->GetMethodID(env,cls,"<init>","([BLjava/lang/String;)V");
    if (!init) return NULL;
    jstring charset = (*env)->NewStringUTF(env,"UTF-8");
    if (!charset) return NULL;
    jstring out = (jstring)(*env)->NewObject(env,cls,init,bytes,charset);
    (*env)->DeleteLocalRef(env,bytes);
    (*env)->DeleteLocalRef(env,charset);
    (*env)->DeleteLocalRef(env,cls);
    return out;
}
#endif
