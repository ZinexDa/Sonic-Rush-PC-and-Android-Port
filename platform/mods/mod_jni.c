/* Android launcher bridge. All text crosses JNI as UTF-8 byte arrays. */
#include "mod_internal.h"

#include <jni.h>
#include <string.h>

static jbyteArray to_bytes(JNIEnv *env, const char *text) {
    jsize n = (jsize)strlen(text);
    jbyteArray bytes = (*env)->NewByteArray(env, n);
    if (bytes && n)
        (*env)->SetByteArrayRegion(env, bytes, 0, n, (const jbyte *)text);
    return bytes;
}

static void fail(JNIEnv *env, jclass cls, const char *error) {
    if ((*env)->ExceptionCheck(env)) return;
    jmethodID fn = (*env)->GetStaticMethodID(env, cls, "fail", "([B)V");
    if (!fn) return;
    jbyteArray message = to_bytes(env, error);
    if (message) (*env)->CallStaticVoidMethod(env, cls, fn, message);
}

static int read_text(JNIEnv *env, jclass cls, jbyteArray bytes, char *out, size_t cap) {
    jsize n = bytes ? (*env)->GetArrayLength(env, bytes) : 0;
    if (n > 0 && (size_t)n < cap) {
        (*env)->GetByteArrayRegion(env, bytes, 0, n, (jbyte *)out);
        if ((*env)->ExceptionCheck(env)) return -1;
        out[n] = 0;
        if (!memchr(out, 0, n)) return 0;
    }
    fail(env, cls, "Invalid mod path or ID");
    return -1;
}

JNIEXPORT void JNICALL
Java_com_sonicrush_port_ModManagerBridge_nativeList(
        JNIEnv *env, jclass cls, jbyteArray root, jobject entries) {
    char dir[SR_MOD_PATH], error[512] = {0};
    if (read_text(env, cls, root, dir, sizeof dir)) return;
    jmethodID append = (*env)->GetStaticMethodID(env, cls, "append",
        "(Ljava/util/List;[B[B[B[B[B[B[BZZII)V");
    if (!append) return;
    SrMods *mods = sr_mods_open(dir, error, sizeof error);
    if (!mods) {
        fail(env, cls, error);
        return;
    }
    for (size_t i = 0; i < sr_mods_count(mods); ++i) {
        if ((*env)->PushLocalFrame(env, 8) != JNI_OK) break;
        const SrModInfo *m = sr_mods_get(mods, i);
        const char *fields[] = {m->id, m->name, m->author, m->version, m->description, m->folder, m->error};
        jvalue args[12] = {0};
        args[0].l = entries;
        for (size_t j = 0; j < sizeof fields / sizeof fields[0]; ++j) {
            args[j + 1].l = to_bytes(env, fields[j]);
            if (!args[j + 1].l) break;
        }
        args[8].z = m->enabled != 0;
        args[9].z = m->managed != 0;
        args[10].i = m->files;
        args[11].i = m->shadowed;
        if (!(*env)->ExceptionCheck(env))
            (*env)->CallStaticVoidMethodA(env, cls, append, args);
        jboolean failed = (*env)->ExceptionCheck(env);
        (*env)->PopLocalFrame(env, NULL);
        if (failed) break;
    }
    sr_mods_close(mods);
}

JNIEXPORT jbyteArray JNICALL
Java_com_sonicrush_port_ModManagerBridge_nativeInstall(
        JNIEnv *env, jclass cls, jbyteArray root, jbyteArray source) {
    char dir[SR_MOD_PATH], path[SR_MOD_PATH], id[64], error[512] = {0};
    if (read_text(env, cls, root, dir, sizeof dir) ||
        read_text(env, cls, source, path, sizeof path)) return NULL;
    if (sr_mods_install(dir, path, id, error, sizeof error)) {
        fail(env, cls, error);
        return NULL;
    }
    return to_bytes(env, id);
}

JNIEXPORT void JNICALL
Java_com_sonicrush_port_ModManagerBridge_nativeSetOrder(
        JNIEnv *env, jclass cls, jbyteArray root, jobjectArray order) {
    char dir[SR_MOD_PATH], error[512] = {0};
    if (read_text(env, cls, root, dir, sizeof dir)) return;
    jsize count = (*env)->GetArrayLength(env, order);
    char text[MOD_LIMIT][64];
    const char *ids[MOD_LIMIT];
    if (count > MOD_LIMIT) {
        fail(env, cls, "Too many enabled mods");
        return;
    }
    for (jsize i = 0; i < count; ++i) {
        jbyteArray value = (*env)->GetObjectArrayElement(env, order, i);
        if (read_text(env, cls, value, text[i], sizeof text[i])) return;
        (*env)->DeleteLocalRef(env, value);
        ids[i] = text[i];
    }
    if (sr_mods_set_order(dir, count ? ids : NULL, (size_t)count, error, sizeof error))
        fail(env, cls, error);
}

JNIEXPORT void JNICALL
Java_com_sonicrush_port_ModManagerBridge_nativeRemove(
        JNIEnv *env, jclass cls, jbyteArray root, jbyteArray mod_id) {
    char dir[SR_MOD_PATH], id[64], error[512] = {0};
    if (read_text(env, cls, root, dir, sizeof dir) ||
        read_text(env, cls, mod_id, id, sizeof id)) return;
    if (sr_mods_remove(dir, id, error, sizeof error))
        fail(env, cls, error);
}
