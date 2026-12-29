/* Android JNI entry point for platform/importer (called from Kotlin RomImporterBridge). */
#ifdef __ANDROID__
#include "srdc_importer.h"
#include "launcher_art.h"
#include <stdlib.h>

#include <android/log.h>
#include <jni.h>
#include <string.h>

JNIEXPORT jbyteArray JNICALL
Java_com_sonicrush_port_RomImporterBridge_nativeLauncherArt(JNIEnv *env, jclass cls, jstring root) {
    (void)cls;
    const char *path = (*env)->GetStringUTFChars(env, root, NULL);
    if (!path) return NULL;
    uint8_t *data = malloc(SRDC_ART_BYTES);
    jbyteArray result = NULL;
    if (data && srdc_launcher_art(path, data)) {
        result = (*env)->NewByteArray(env, SRDC_ART_BYTES);
        if (result) (*env)->SetByteArrayRegion(env, result, 0, SRDC_ART_BYTES, (const jbyte *)data);
    }
    free(data);
    (*env)->ReleaseStringUTFChars(env, root, path);
    return result;
}

#define IMP_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "SonicRushImporter", __VA_ARGS__)
#define IMP_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "SonicRushImporter", __VA_ARGS__)

typedef struct {
    JNIEnv   *env;
    jobject   listener;
    jmethodID on_progress;
} JniProgressCtx;

static int jni_progress_cb(const char *stage, uint32_t cur, uint32_t total,
                           const char *item, void *userdata) {
    JniProgressCtx *ctx = (JniProgressCtx *)userdata;
    jstring jstage, jitem;
    jboolean cancelled;
    if (!ctx || !ctx->listener || !ctx->on_progress)
        return 0;
    jstage = (*ctx->env)->NewStringUTF(ctx->env, stage ? stage : "");
    jitem  = (*ctx->env)->NewStringUTF(ctx->env, item ? item : "");
    cancelled = (*ctx->env)->CallBooleanMethod(ctx->env, ctx->listener, ctx->on_progress,
                                               jstage, (jint)cur, (jint)total, jitem);
    if ((*ctx->env)->ExceptionCheck(ctx->env)) {
        (*ctx->env)->ExceptionClear(ctx->env);
        cancelled = JNI_TRUE;
    }
    if (jstage) (*ctx->env)->DeleteLocalRef(ctx->env, jstage);
    if (jitem)  (*ctx->env)->DeleteLocalRef(ctx->env, jitem);
    return cancelled ? 1 : 0;
}

JNIEXPORT jint JNICALL
Java_com_sonicrush_port_RomImporterBridge_nativeImportNdsFd(
        JNIEnv *env, jclass cls, jint fd, jlong rom_size,
        jstring out_disc_dir, jboolean verify_sha1, jobject listener) {
    SrdcRomSource src;
    SrdcImportOptions opts;
    JniProgressCtx pctx;
    const char *out_dir_utf = NULL;
    int err;
    (void)cls;

    memset(&pctx, 0, sizeof(pctx));
    pctx.env = env;
    if (listener) {
        jclass lcls = (*env)->GetObjectClass(env, listener);
        if (lcls) {
            pctx.listener = listener;
            pctx.on_progress = (*env)->GetMethodID(env, lcls, "onProgress",
                                                   "(Ljava/lang/String;IILjava/lang/String;)Z");
            (*env)->DeleteLocalRef(env, lcls);
        }
    }

    if (!out_disc_dir)
        return (jint)SRDC_ERR_ARG;
    out_dir_utf = (*env)->GetStringUTFChars(env, out_disc_dir, NULL);
    if (!out_dir_utf)
        return (jint)SRDC_ERR_NOMEM;

    err = srdc_rom_open_fd((int)fd, rom_size > 0 ? (uint64_t)rom_size : 0u, 0, &src);
    if (err != SRDC_OK) {
        IMP_LOGE("srdc_rom_open_fd failed: %s", srdc_strerror(err));
        goto done;
    }

    memset(&opts, 0, sizeof(opts));
    opts.rom_source   = &src;
    opts.out_disc_dir = out_dir_utf;
    opts.routes_dir   = NULL; /* Kotlin copies bundled assets/vs .rte files before calling JNI */
    opts.verify_sha1  = verify_sha1 ? 1 : 0;
    opts.progress     = listener ? jni_progress_cb : NULL;
    opts.userdata     = &pctx;

    IMP_LOGI("Starting full native ROM import -> %s (size=%lld)", out_dir_utf, (long long)rom_size);
    err = srdc_import_rom(&opts);
    srdc_rom_source_close(&src);

    if (err == SRDC_OK) {
        IMP_LOGI("Full ROM import finished OK -> %s", out_dir_utf);
    } else {
        IMP_LOGE("Full ROM import failed: %s (%d)", srdc_strerror(err), err);
    }

done:
    (*env)->ReleaseStringUTFChars(env, out_disc_dir, out_dir_utf);
    return (jint)err;
}

JNIEXPORT jstring JNICALL
Java_com_sonicrush_port_RomImporterBridge_nativeErrorMessage(JNIEnv *env, jclass cls, jint code) {
    (void)cls;
    return (*env)->NewStringUTF(env, srdc_strerror((int)code));
}
#endif /* __ANDROID__ */
