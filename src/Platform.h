// What the operating system does for the app: text input screens, browser,
// sharing, video player, picture gallery. On Android these are native
// screens (Java, see android/); on the handheld and on a PC the app uses its
// own on-screen keyboard and mpv instead (native() == false).
//
// Both directions use small JSON messages:
//   call({"do":"form", ...})       app -> system
//   poll(ev) with {"ev":"form"...} system -> app
#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace platform {

bool native();
void call(const nlohmann::json& msg);
bool poll(nlohmann::json& ev);
void push(const std::string& jsonText); // called by the system (any thread)

// Tests: pretend to have native screens and remember the last call.
void setFake(bool on);
const nlohmann::json& lastCall();

inline void openUrl(const std::string& url) { call({{"do", "url"}, {"url", url}}); }
inline void share(const std::string& text) { call({{"do", "share"}, {"text", text}}); }
inline void playVideo(const std::string& url, const std::string& title, bool loop) {
    call({{"do", "video"}, {"url", url}, {"title", title}, {"loop", loop}});
}

} // namespace platform
