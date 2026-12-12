#include "bookmark_reader.h"
#include <cstring>
#include <jni.h>
#include <memory>
#include <string>

namespace {
std::string bytes(JNIEnv *env, jbyteArray b) {
    std::string text(env->GetArrayLength(b), '\0');
    env->GetByteArrayRegion(b, 0, text.size(), reinterpret_cast<jbyte *>(text.data()));
    return text;
}
jbyteArray array(JNIEnv *env, const char *s) {
    if (!s)
        return nullptr;
    auto n = static_cast<jsize>(std::strlen(s));
    auto out = env->NewByteArray(n);
    if (out)
        env->SetByteArrayRegion(out, 0, n, reinterpret_cast<const jbyte *>(s));
    return out;
}
PBArchive *page(jlong handle) { return reinterpret_cast<PBArchive *>(handle); }
} // namespace
#define PAGES(name) Java_org_gcsa_pbsync_android_BookmarkPages_##name
extern "C" JNIEXPORT jlong JNICALL PAGES(openArchive)(JNIEnv *e, jclass, jbyteArray format, jbyteArray title,
                                                      jbyteArray url, jbyteArray body, jboolean html) {
    auto text = bytes(e, body);
    return reinterpret_cast<jlong>(pb_archive_new(bytes(e, format).c_str(), bytes(e, title).c_str(),
                                                  bytes(e, url).c_str(), text.data(), text.size(), html));
}
extern "C" JNIEXPORT jint JNICALL PAGES(count)(JNIEnv *, jclass, jlong p) { return pb_archive_count(page(p)); }
extern "C" JNIEXPORT jbyteArray JNICALL PAGES(address)(JNIEnv *e, jclass, jlong p, jint i) {
    return array(e, pb_archive_url(page(p), i));
}
extern "C" JNIEXPORT jboolean JNICALL PAGES(allowed)(JNIEnv *e, jclass, jbyteArray doc, jbyteArray url) {
    return pb_archive_accepts_url(bytes(e, doc).c_str(), bytes(e, url).c_str()) != 0;
}
extern "C" JNIEXPORT void JNICALL PAGES(supply)(JNIEnv *e, jclass, jlong p, jint i, jbyteArray url,
                                                jbyteArray mime, jbyteArray body) {
    auto data = bytes(e, body);
    pb_archive_supply(page(p), i, bytes(e, url).c_str(), bytes(e, mime).c_str(), data.data(), data.size());
}
extern "C" JNIEXPORT jbyteArray JNICALL PAGES(finish)(JNIEnv *e, jclass, jlong p, jbyteArray dir,
                                                      jbyteArray folder) {
    std::unique_ptr<char, decltype(&pb_free_page)> data(
        pb_archive_finish(page(p), bytes(e, dir).c_str(), bytes(e, folder).c_str()), pb_free_page);
    return array(e, data.get());
}
extern "C" JNIEXPORT void JNICALL PAGES(fail)(JNIEnv *e, jclass, jlong p, jint i, jbyteArray reason) {
    pb_archive_fail(page(p), i, bytes(e, reason).c_str());
}
extern "C" JNIEXPORT void JNICALL PAGES(failHttp)(JNIEnv *, jclass, jlong p, jint i, jint code) {
    pb_archive_fail_http(page(p), i, code);
}
extern "C" JNIEXPORT void JNICALL PAGES(markUsed)(JNIEnv *, jclass, jlong p, jint id) {
    pb_archive_mark_used(page(p), id);
}
extern "C" JNIEXPORT jint JNICALL PAGES(referenceCount)(JNIEnv *, jclass, jlong p) {
    return pb_archive_reference_count(page(p));
}
extern "C" JNIEXPORT jobjectArray JNICALL PAGES(issueFields)(JNIEnv *e, jclass, jlong p, jint id) {
    PBResourceIssue issue{};
    if (!pb_archive_issue(page(p), id, &issue)) return nullptr;
    auto fields = e->NewObjectArray(3, e->FindClass("[B"), nullptr);
    if (!fields) return nullptr;
    int n = 0;
    for (const char *text : {issue.name, issue.url, issue.reason}) {
        auto value = array(e, text);
        if (!value) return nullptr;
        e->SetObjectArrayElement(fields, n++, value);
        e->DeleteLocalRef(value);
    }
    return fields;
}
extern "C" JNIEXPORT jboolean JNICALL PAGES(needsUsage)(JNIEnv *, jclass, jlong p) {
    return pb_archive_needs_usage(page(p)) != 0;
}
extern "C" JNIEXPORT jbyteArray JNICALL PAGES(usageDocument)(JNIEnv *e, jclass, jlong p) {
    std::unique_ptr<char, decltype(&pb_free_page)> data(pb_archive_usage_document(page(p), PB_CHROMIUM_SCREEN), pb_free_page);
    return array(e, data.get());
}
extern "C" JNIEXPORT void JNICALL PAGES(closeArchive)(JNIEnv *, jclass, jlong p) { pb_archive_free(page(p)); }
extern "C" JNIEXPORT jstring JNICALL PAGES(httpStatus)(JNIEnv *e, jclass, jint status) {
    return e->NewStringUTF(pb_http_status(status));
}
#define AI(name) Java_org_gcsa_pbsync_android_BookmarkAI_##name
extern "C" JNIEXPORT jbyteArray JNICALL AI(readPage)(JNIEnv *e, jclass, jbyteArray url, jbyteArray body, jboolean html) {
    auto text = bytes(e, body);
    std::unique_ptr<char, decltype(&pb_free_page)> data(
        pb_ai_page(bytes(e, url).c_str(), text.data(), text.size(), html), pb_free_page);
    return array(e, data.get());
}
extern "C" JNIEXPORT jbyteArray JNICALL AI(chunks)(JNIEnv *e, jclass, jbyteArray body) {
    auto text = bytes(e, body);
    std::unique_ptr<char, decltype(&pb_free_page)> data(pb_ai_chunks(text.data(), text.size()), pb_free_page);
    return array(e, data.get());
}
extern "C" JNIEXPORT jbyteArray JNICALL AI(prompt)(JNIEnv *e, jclass, jint stage) {
    return array(e, pb_ai_prompt(stage));
}
extern "C" JNIEXPORT jbyteArray JNICALL AI(responseFormat)(JNIEnv *e, jclass, jint stage) {
    return array(e, pb_ai_response_format(stage));
}
extern "C" JNIEXPORT jbyteArray JNICALL AI(renderCommonClaim)(JNIEnv *e, jclass, jbyteArray relation,
                                                             jbyteArray subject, jbyteArray object, jboolean singleSource) {
    auto render = singleSource ? pb_ai_common_check : pb_ai_common_claim;
    std::unique_ptr<char, decltype(&pb_free_page)> result(
        render(bytes(e, relation).c_str(), bytes(e, subject).c_str(), bytes(e, object).c_str()), pb_free_page);
    return array(e, result.get());
}
extern "C" JNIEXPORT jboolean JNICALL AI(strengthSupported)(JNIEnv *e, jclass, jbyteArray text, jbyteArray evidence) {
    return pb_ai_strength_supported(bytes(e, text).c_str(), bytes(e, evidence).c_str()) != 0;
}
