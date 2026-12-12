// 在同目录原子发布初始化成功的 SQLCipher 文件。内核同时检查目标不存在，避免抢占和覆盖。
#include <jni.h>
#include <cerrno>
#include <fcntl.h>
#include <linux/fs.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>

namespace {
std::string pathBytes(JNIEnv* env, jbyteArray path) {
    std::string bytes(static_cast<size_t>(env->GetArrayLength(path)), '\0');
    env->GetByteArrayRegion(path, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<jbyte*>(bytes.data()));
    return bytes;
}
}

extern "C" JNIEXPORT jint JNICALL
Java_org_gcsa_pbsync_android_SqlVault_publish(JNIEnv* env, jclass, jbyteArray source, jbyteArray target) {
    try {
        const auto from = pathBytes(env, source);
        const auto to = pathBytes(env, target);
        if (env->ExceptionCheck() || from.find('\0') != std::string::npos || to.find('\0') != std::string::npos)
            return EINVAL;
        // 应用沙盒可以限制硬链接。RENAME_NOREPLACE 由文件系统完成，失败时原目标保持完整。
        if (syscall(__NR_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) != 0)
            return errno;
        return 0;
    } catch (...) { return ENOMEM; }
}
