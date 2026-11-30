#include "bookmark_reader.h"
#include <jni.h>
#include <cstring>
#include <string>
#include <memory>

static std::string bytes(JNIEnv *env, jbyteArray input) {
    std::string out(env->GetArrayLength(input), '\0');
    env->GetByteArrayRegion(input, 0, out.size(), reinterpret_cast<jbyte *>(out.data()));
    return out;
}
extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_gcsa_pbsync_android_BookmarkPages_render(JNIEnv *env, jclass, jbyteArray format,
        jbyteArray name, jbyteArray url, jbyteArray content, jboolean html) {
    auto text = bytes(env, content);
    std::unique_ptr<char, decltype(&pb_free_page)> output(pb_read_page(bytes(env, format).c_str(),
        bytes(env, name).c_str(), bytes(env, url).c_str(), text.data(), text.size(), html), pb_free_page);
    if (!output) return nullptr;
    auto length = static_cast<jsize>(std::strlen(output.get()));
    auto array = env->NewByteArray(length);
    if (array) env->SetByteArrayRegion(array, 0, length, reinterpret_cast<const jbyte *>(output.get()));
    return array;
}
extern "C" JNIEXPORT jstring JNICALL
Java_org_gcsa_pbsync_android_BookmarkPages_httpStatus(JNIEnv *env, jclass, jint code) {
    return env->NewStringUTF(pb_http_status(code));
}
