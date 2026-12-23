#include "Video.h"

#include <mpv/client.h>
#include <mpv/render.h>

#include <dlfcn.h>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Function table filled by dlsym. Only functions present in libmpv 1.108+
// (mpv 0.33+) are used; muOS ships mpv 0.35 (libmpv.so.2).
struct MpvApi {
    decltype(&mpv_create) create;
    decltype(&mpv_initialize) initialize;
    decltype(&mpv_set_option_string) set_option_string;
    decltype(&mpv_command) command;
    decltype(&mpv_set_property) set_property;
    decltype(&mpv_get_property) get_property;
    decltype(&mpv_wait_event) wait_event;
    decltype(&mpv_request_log_messages) request_log_messages;
    decltype(&mpv_terminate_destroy) terminate_destroy;
    decltype(&mpv_error_string) error_string;
    decltype(&mpv_render_context_create) render_create;
    decltype(&mpv_render_context_set_update_callback) render_set_update_callback;
    decltype(&mpv_render_context_update) render_update;
    decltype(&mpv_render_context_render) render_render;
    decltype(&mpv_render_context_free) render_free;
};

namespace {
MpvApi g_api;
bool g_tried = false, g_ok = false;
std::string g_error;
bool g_fast = true, g_boost = true;

std::string readLine(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return "";
    char b[256] = {0};
    if (!std::fgets(b, sizeof b, f)) b[0] = 0;
    std::fclose(f);
    std::string s = b;
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

bool writeLine(const std::string& path, const std::string& v) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    bool ok = std::fputs(v.c_str(), f) >= 0;
    ok = (std::fclose(f) == 0) && ok;
    return ok;
}

// cpufreq governors of all CPU policies (H700: one policy for 4 cores).
std::vector<std::string> governorFiles() {
    std::vector<std::string> out;
    for (int i = 0; i < 8; ++i) {
        std::string p = "/sys/devices/system/cpu/cpufreq/policy" + std::to_string(i) + "/scaling_governor";
        if (!readLine(p).empty()) out.push_back(p);
    }
    if (out.empty()) {
        std::string p = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor";
        if (!readLine(p).empty()) out.push_back(p);
    }
    return out;
}

bool load() {
    if (g_tried) return g_ok;
    g_tried = true;
    void* h = nullptr;
    for (const char* name : {"libmpv.so.2", "libmpv.so.1", "libmpv.so"}) {
        h = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (h) break;
    }
    if (!h) {
        const char* e = dlerror();
        g_error = std::string("libmpv nicht gefunden") + (e ? std::string(" (") + e + ")" : "");
        return false;
    }
    bool ok = true;
    auto sym = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(h, name));
        if (!fn) {
            ok = false;
            g_error = std::string("libmpv zu alt: ") + name + " fehlt";
        }
    };
    sym(g_api.create, "mpv_create");
    sym(g_api.initialize, "mpv_initialize");
    sym(g_api.set_option_string, "mpv_set_option_string");
    sym(g_api.command, "mpv_command");
    sym(g_api.set_property, "mpv_set_property");
    sym(g_api.get_property, "mpv_get_property");
    sym(g_api.wait_event, "mpv_wait_event");
    sym(g_api.request_log_messages, "mpv_request_log_messages");
    sym(g_api.terminate_destroy, "mpv_terminate_destroy");
    sym(g_api.error_string, "mpv_error_string");
    sym(g_api.render_create, "mpv_render_context_create");
    sym(g_api.render_set_update_callback, "mpv_render_context_set_update_callback");
    sym(g_api.render_update, "mpv_render_context_update");
    sym(g_api.render_render, "mpv_render_context_render");
    sym(g_api.render_free, "mpv_render_context_free");
    g_ok = ok;
    if (ok) std::fprintf(stderr, "video: libmpv geladen\n");
    else std::fprintf(stderr, "video: %s\n", g_error.c_str());
    return ok;
}

mpv_handle* H(void* p) { return static_cast<mpv_handle*>(p); }
mpv_render_context* R(void* p) { return static_cast<mpv_render_context*>(p); }

void onUpdate(void* ctx) {
    // Called from an mpv thread: only set a flag.
    static_cast<std::atomic<bool>*>(ctx)->store(true);
}
} // namespace

bool VideoPlayer::available() { return load(); }
void VideoPlayer::configure(bool fast, bool cpuBoost) {
    g_fast = fast;
    g_boost = cpuBoost;
}
const std::string& VideoPlayer::loadError() {
    load();
    return g_error;
}

VideoPlayer::VideoPlayer(SDL_Renderer* r) : renderer_(r), needRender_(std::make_shared<std::atomic<bool>>(false)) {}

VideoPlayer::~VideoPlayer() {
    if (mpv_ && frameCount_ > 0)
        std::fprintf(stderr, "video: %dx%d, %lld Bilder verworfen\n", vw_, vh_, dropped_);
    for (const auto& g : savedGovernors_) writeLine(g.first, g.second); // CPU back to normal
    if (render_) g_api.render_free(R(render_)); // must happen before the core goes
    if (mpv_) g_api.terminate_destroy(H(mpv_));
    if (texture_) SDL_DestroyTexture(texture_);
    std::free(buffer_);
}

bool VideoPlayer::open(const std::string& url, bool loop, bool mute, int volume) {
    if (!load()) {
        error_ = g_error;
        return false;
    }
    std::setlocale(LC_NUMERIC, "C"); // libmpv requirement
    mpv_handle* m = g_api.create();
    if (!m) {
        error_ = "mpv_create fehlgeschlagen";
        return false;
    }
    mpv_ = m;
    volume_ = std::clamp(volume, 0, 130);
    auto opt = [&](const char* k, const std::string& v) {
        int rc = g_api.set_option_string(m, k, v.c_str());
        if (rc < 0) std::fprintf(stderr, "mpv option %s=%s: %s\n", k, v.c_str(), g_api.error_string(rc));
    };
    opt("vo", "libmpv");
    opt("hwdec", "no");                 // no usable hardware decoder on the H700 firmwares
    opt("vd-lavc-threads", "4");
    opt("hls-bitrate", "min");          // Bluesky: smallest rendition
    opt("cache", "yes");
    opt("demuxer-max-bytes", "24MiB");
    opt("demuxer-max-back-bytes", "8MiB");
    opt("keep-open", "yes");            // stay on the last frame
    opt("loop-file", loop ? "inf" : "no");
    opt("mute", mute ? "yes" : "no");
    opt("volume", std::to_string(volume_));
    if (g_fast) {
        opt("vd-lavc-skiploopfilter", "all"); // biggest H.264 speed-up
        opt("vd-lavc-fast", "yes");
        opt("framedrop", "vo");
    }
    opt("input-default-bindings", "no");
    opt("input-vo-keyboard", "no");
    opt("terminal", "no");
    opt("audio-display", "no");
    opt("user-agent", "pocketfedi/0.3 (handheld fediverse viewer)");
    opt("network-timeout", "20");
    int rc = g_api.initialize(m);
    if (rc < 0) {
        error_ = std::string("mpv: ") + g_api.error_string(rc);
        return false;
    }
    if (g_boost) {
        for (const std::string& f : governorFiles()) {
            std::string cur = readLine(f);
            std::string avail = readLine(f.substr(0, f.rfind('/')) + "/scaling_available_governors");
            if (cur == "performance" || avail.find("performance") == std::string::npos) continue;
            if (writeLine(f, "performance")) {
                savedGovernors_.push_back({f, cur});
                std::fprintf(stderr, "video: CPU %s -> performance\n", cur.c_str());
            }
        }
    }
    g_api.request_log_messages(m, "warn");

    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context* rctx = nullptr;
    rc = g_api.render_create(&rctx, m, params);
    if (rc < 0) {
        error_ = std::string("mpv render: ") + g_api.error_string(rc);
        return false;
    }
    render_ = rctx;
    g_api.render_set_update_callback(rctx, onUpdate, needRender_.get());

    const char* cmd[] = {"loadfile", url.c_str(), nullptr};
    rc = g_api.command(m, cmd);
    if (rc < 0) {
        error_ = std::string("mpv loadfile: ") + g_api.error_string(rc);
        return false;
    }
    std::fprintf(stderr, "video: %s\n", url.c_str());
    return true;
}

void VideoPlayer::setTargetSize(int w, int h) {
    targetW_ = std::max(16, w);
    targetH_ = std::max(16, h);
}

void VideoPlayer::renderFrame() {
    // Render size: the video's aspect ratio fitted into the target size.
    int w = targetW_, h = targetH_;
    if (vw_ > 0 && vh_ > 0) {
        double s = std::min(static_cast<double>(targetW_) / vw_, static_cast<double>(targetH_) / vh_);
        w = std::max(16, static_cast<int>(vw_ * s) & ~1);
        h = std::max(16, static_cast<int>(vh_ * s) & ~1);
    }
    if (w != texW_ || h != texH_ || !texture_) {
        if (texture_) SDL_DestroyTexture(texture_);
        // "rgb0" = bytes R,G,B,X -> SDL's XBGR8888 on little endian.
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XBGR8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureScaleMode(texture_, SDL_ScaleModeLinear);
        texW_ = w;
        texH_ = h;
        std::free(buffer_);
        stride_ = (static_cast<size_t>(w) * 4 + 63) & ~static_cast<size_t>(63);
        void* mem = nullptr;
        if (posix_memalign(&mem, 64, stride_ * static_cast<size_t>(h)) != 0) mem = nullptr;
        buffer_ = static_cast<uint8_t*>(mem);
        std::memset(buffer_, 0, stride_ * h);
    }
    int size[2] = {w, h};
    char format[] = "rgb0";
    size_t stride = stride_;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, format},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, buffer_},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    int rc = g_api.render_render(R(render_), params);
    if (rc < 0) {
        std::fprintf(stderr, "mpv render: %s\n", g_api.error_string(rc));
        return;
    }
    SDL_UpdateTexture(texture_, nullptr, buffer_, static_cast<int>(stride_));
    ++frameCount_;
}

void VideoPlayer::pollProperties() {
    mpv_handle* m = H(mpv_);
    double d = 0;
    if (g_api.get_property(m, "time-pos", MPV_FORMAT_DOUBLE, &d) >= 0) pos_ = d;
    if (g_api.get_property(m, "duration", MPV_FORMAT_DOUBLE, &d) >= 0) dur_ = d;
    int f = 0;
    if (g_api.get_property(m, "pause", MPV_FORMAT_FLAG, &f) >= 0) paused_ = f;
    if (g_api.get_property(m, "paused-for-cache", MPV_FORMAT_FLAG, &f) >= 0) buffering_ = f;
    if (g_api.get_property(m, "eof-reached", MPV_FORMAT_FLAG, &f) >= 0) ended_ = f;
    int64_t v = 0;
    if (g_api.get_property(m, "width", MPV_FORMAT_INT64, &v) >= 0) vw_ = static_cast<int>(v);
    if (g_api.get_property(m, "height", MPV_FORMAT_INT64, &v) >= 0) vh_ = static_cast<int>(v);
    // Display aspect (anamorphic videos)
    if (g_api.get_property(m, "dwidth", MPV_FORMAT_INT64, &v) >= 0 && v > 0) vw_ = static_cast<int>(v);
    if (g_api.get_property(m, "dheight", MPV_FORMAT_INT64, &v) >= 0 && v > 0) vh_ = static_cast<int>(v);
    if (g_api.get_property(m, "frame-drop-count", MPV_FORMAT_INT64, &v) >= 0) dropped_ = v;
}

void VideoPlayer::update() {
    if (!mpv_) return;
    mpv_handle* m = H(mpv_);
    for (;;) {
        mpv_event* e = g_api.wait_event(m, 0);
        if (!e || e->event_id == MPV_EVENT_NONE) break;
        switch (e->event_id) {
        case MPV_EVENT_LOG_MESSAGE: {
            auto* msg = static_cast<mpv_event_log_message*>(e->data);
            std::fprintf(stderr, "mpv [%s] %s: %s", msg->prefix, msg->level, msg->text);
            std::string text = msg->text ? msg->text : "";
            if (text.find("audio") != std::string::npos &&
                (text.find("ailed") != std::string::npos || text.find("Could not") != std::string::npos))
                audioFailed_ = true;
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            std::fprintf(stderr, "video: geladen\n");
            break;
        case MPV_EVENT_END_FILE: {
            auto* ef = static_cast<mpv_event_end_file*>(e->data);
            if (ef->reason == MPV_END_FILE_REASON_ERROR) {
                error_ = std::string("Video nicht abspielbar: ") + g_api.error_string(ef->error);
                std::fprintf(stderr, "video: %s\n", error_.c_str());
            }
            ended_ = true;
            break;
        }
        default: break;
        }
    }
    pollProperties();
    if (needRender_->exchange(false)) {
        uint64_t flags = g_api.render_update(R(render_));
        if (flags & MPV_RENDER_UPDATE_FRAME) renderFrame();
    }
}

void VideoPlayer::togglePause() {
    if (!mpv_) return;
    const char* cmd[] = {"cycle", "pause", nullptr};
    g_api.command(H(mpv_), cmd);
}

void VideoPlayer::restart() {
    if (!mpv_) return;
    const char* cmd[] = {"seek", "0", "absolute", nullptr};
    g_api.command(H(mpv_), cmd);
    int no = 0;
    g_api.set_property(H(mpv_), "pause", MPV_FORMAT_FLAG, &no);
    ended_ = false;
}

void VideoPlayer::seek(double seconds) {
    if (!mpv_) return;
    std::string s = std::to_string(seconds);
    const char* cmd[] = {"seek", s.c_str(), "relative", nullptr};
    g_api.command(H(mpv_), cmd);
    ended_ = false;
}

void VideoPlayer::setVolume(int v) {
    volume_ = std::clamp(v, 0, 130);
    if (!mpv_) return;
    double d = volume_;
    g_api.set_property(H(mpv_), "volume", MPV_FORMAT_DOUBLE, &d);
    int mute = 0;
    g_api.set_property(H(mpv_), "mute", MPV_FORMAT_FLAG, &mute);
}
