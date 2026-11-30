#include "android_permissions.h"

#ifdef __ANDROID__
#include <jni.h>

/* JavaVM и класс-хелпер кэшируются в JNI_OnLoad: libdenchiku загружается
 * через System.loadLibrary, поэтому JNI_OnLoad вызывается один раз с уже
 * установленным классовым загрузчиком приложения (FindClass работает). */
static JavaVM *g_vm = NULL;
static jclass g_permissions_class = NULL;

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)reserved;
    g_vm = vm;

    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK)
        return JNI_ERR;

    jclass cls = (*env)->FindClass(env, "org/denchiku/Permissions");
    if (cls && !(*env)->ExceptionCheck(env))
        g_permissions_class = (jclass)(*env)->NewGlobalRef(env, cls);
    else if ((*env)->ExceptionCheck(env))
        (*env)->ExceptionClear(env);

    /* Не отказываем в загрузке библиотеки, если хелпера нет. */
    return JNI_VERSION_1_6;
}

void denchiku_android_request_audio_permission(void) {
    if (!g_vm || !g_permissions_class)
        return;

    JNIEnv *env = NULL;
    jint rc = (*g_vm)->GetEnv(g_vm, (void **)&env, JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if ((*g_vm)->AttachCurrentThread(g_vm, &env, NULL) != JNI_OK)
            return;
    } else if (rc != JNI_OK) {
        return;
    }

    jmethodID mid = (*env)->GetStaticMethodID(env, g_permissions_class,
                                              "requestAudio", "()V");
    if (mid)
        (*env)->CallStaticVoidMethod(env, g_permissions_class, mid);

    if ((*env)->ExceptionCheck(env))
        (*env)->ExceptionClear(env);
}

#else
void denchiku_android_request_audio_permission(void) {}
#endif
