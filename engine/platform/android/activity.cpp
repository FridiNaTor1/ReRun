#include "activity.h"

#include <SDL.h>
#include <jni.h>

#include <utility>

namespace rerun::activity {
namespace {
// SDL's native thread lives as long as the activity. Drop all local references on each call.
struct Launcher {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject object = static_cast<jobject>(SDL_AndroidGetActivity());
    jclass type = env->GetObjectClass(object);
    jmethodID method(const char* name, const char* signature) { return env->GetMethodID(type, name, signature); }
    ~Launcher() {
        env->DeleteLocalRef(type);
        env->DeleteLocalRef(object);
    }
};
}  // namespace

void play(const std::string& folder, const std::string& later) {
    Launcher a;
    jstring path = a.env->NewStringUTF(folder.c_str());
    jstring extra = a.env->NewStringUTF(later.c_str());
    a.env->CallVoidMethod(a.object, a.method("play", "(Ljava/lang/String;Ljava/lang/String;)V"), path, extra);
    a.env->DeleteLocalRef(extra);
    a.env->DeleteLocalRef(path);
}

bool playing() {
    Launcher a;
    return a.env->CallBooleanMethod(a.object, a.method("playing", "()Z"));
}

void chooseDisc(bool folder) {
    Launcher a;
    a.env->CallVoidMethod(a.object, a.method("chooseDisc", "(Z)V"), static_cast<jboolean>(folder));
}

std::optional<std::string> disc() {
    Launcher a;
    auto path = static_cast<jstring>(a.env->CallObjectMethod(a.object, a.method("disc", "()Ljava/lang/String;")));
    if (!path) return std::nullopt;
    const char* text = a.env->GetStringUTFChars(path, nullptr);
    std::string result(text);
    a.env->ReleaseStringUTFChars(path, text);
    a.env->DeleteLocalRef(path);
    return result;
}

void share(const std::string& report) {
    Launcher a;
    jstring path = a.env->NewStringUTF(report.c_str());
    a.env->CallVoidMethod(a.object, a.method("share", "(Ljava/lang/String;)V"), path);
    a.env->DeleteLocalRef(path);
}

bool open(const std::string& address) { return SDL_OpenURL(address.c_str()) == 0; }

std::string get(const std::string& url, bool api, bool secure, const std::string& agent, size_t most, std::string& why) {
    Launcher a;
    jstring address = a.env->NewStringUTF(url.c_str()), name = a.env->NewStringUTF(agent.c_str());
    auto answer = static_cast<jbyteArray>(a.env->CallObjectMethod(a.object, a.method("get", "(Ljava/lang/String;ZZLjava/lang/String;I)[B"), address,
                                                                  static_cast<jboolean>(api), static_cast<jboolean>(secure), name, static_cast<jint>(most)));
    std::string text;
    if (answer) {  // the first byte says whether it is the page or the reason
        text.resize(static_cast<size_t>(a.env->GetArrayLength(answer)));
        a.env->GetByteArrayRegion(answer, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
        a.env->DeleteLocalRef(answer);
    }
    a.env->DeleteLocalRef(name);
    a.env->DeleteLocalRef(address);
    const bool good = !text.empty() && text[0] == 1;
    if (!text.empty()) text.erase(0, 1);
    why = good ? "" : text.empty() ? "net_unreachable" : std::exchange(text, {});
    return text;
}
}  // namespace rerun::activity
