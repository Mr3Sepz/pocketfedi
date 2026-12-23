#include "Platform.h"

#include <SDL.h>

#include <cstdio>
#include <deque>
#include <mutex>

#ifdef __ANDROID__
#include <jni.h>
#endif

namespace platform {
namespace {
std::mutex g_m;
std::deque<std::string> g_events;
bool g_fake = false;
nlohmann::json g_last;
} // namespace

void push(const std::string& text) {
    {
        std::lock_guard<std::mutex> lock(g_m);
        g_events.push_back(text);
    }
    // Wake the main loop.
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_USEREVENT;
    if (SDL_WasInit(SDL_INIT_EVENTS)) SDL_PushEvent(&e);
}

bool poll(nlohmann::json& ev) {
    std::string t;
    {
        std::lock_guard<std::mutex> lock(g_m);
        if (g_events.empty()) return false;
        t = std::move(g_events.front());
        g_events.pop_front();
    }
    ev = nlohmann::json::parse(t, nullptr, false);
    return true;
}

void setFake(bool on) { g_fake = on; }
const nlohmann::json& lastCall() { return g_last; }

#ifdef __ANDROID__
bool native() { return true; }

void call(const nlohmann::json& msg) {
    g_last = msg;
    std::string text = msg.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "fromNative", "([B)V");
    if (m) {
        jbyteArray arr = env->NewByteArray(static_cast<jsize>(text.size()));
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(text.size()), reinterpret_cast<const jbyte*>(text.data()));
        env->CallVoidMethod(activity, m, arr);
        env->DeleteLocalRef(arr);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}
#else
bool native() { return g_fake; }

void call(const nlohmann::json& msg) {
    g_last = msg;
    if (g_fake) {
        std::fprintf(stderr, "platform: %s\n", msg.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
        return;
    }
#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (msg.value("do", "") == "url") SDL_OpenURL(msg.value("url", "").c_str());
#endif
}
#endif

} // namespace platform

#ifdef __ANDROID__
extern "C" JNIEXPORT void JNICALL Java_io_github_mr3sepz_pocketfedi_MainActivity_toNative(JNIEnv* env, jclass, jbyteArray data) {
    jsize n = env->GetArrayLength(data);
    std::string s(static_cast<size_t>(n), '\0');
    env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(&s[0]));
    platform::push(s);
}
#endif
