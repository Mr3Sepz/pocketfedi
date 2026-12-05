// Video playback through the firmware's libmpv (loaded at runtime with
// dlopen, so pocketfedi still runs where it is missing). mpv decodes and
// plays the sound; frames are rendered in software into a buffer and shown
// in an SDL texture, so pocketfedi keeps its window and its controls.
#pragma once

#include <SDL.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

struct MpvApi;

class VideoPlayer {
public:
    // Loads libmpv once. False if it is not available (reason in loadError).
    static bool available();
    static const std::string& loadError();
    // fast: cheaper H.264 decoding (no loop filter, frame dropping) - much
    // smoother on the H700, slightly blockier. cpuBoost: switch the CPU
    // governor to "performance" while a video plays (restored afterwards).
    static void configure(bool fast, bool cpuBoost);

    explicit VideoPlayer(SDL_Renderer* r);
    ~VideoPlayer();

    // loop: GIF-like videos (Mastodon "gifv"); mute: start without sound.
    bool open(const std::string& url, bool loop, bool mute, int volume);
    // Call once per frame: handles mpv events and renders a new frame.
    void update();

    SDL_Texture* texture() const { return frameCount_ > 0 ? texture_ : nullptr; }
    int width() const { return texW_; }
    int height() const { return texH_; }

    double position() const { return pos_; }
    double duration() const { return dur_; }
    bool paused() const { return paused_; }
    bool buffering() const { return buffering_; }
    bool ended() const { return ended_; }
    bool audioFailed() const { return audioFailed_; }
    const std::string& error() const { return error_; }
    int volume() const { return volume_; }
    int videoW() const { return vw_; }
    int videoH() const { return vh_; }
    long long droppedFrames() const { return dropped_; }

    void togglePause();
    void restart();               // from the beginning, playing
    void seek(double seconds);   // relative
    void setVolume(int v);       // 0..130
    void setTargetSize(int w, int h); // render size (fits the screen)

private:
    void renderFrame();
    void pollProperties();

    SDL_Renderer* renderer_;
    void* mpv_ = nullptr;     // mpv_handle*
    void* render_ = nullptr;  // mpv_render_context*
    std::shared_ptr<std::atomic<bool>> needRender_;
    SDL_Texture* texture_ = nullptr;
    int texW_ = 0, texH_ = 0;
    int targetW_ = 640, targetH_ = 480;
    uint8_t* buffer_ = nullptr;
    size_t stride_ = 0;
    int frameCount_ = 0;
    double pos_ = 0, dur_ = 0;
    bool paused_ = false, buffering_ = false, ended_ = false, audioFailed_ = false;
    int vw_ = 0, vh_ = 0;
    int volume_ = 80;
    long long dropped_ = 0;
    std::string error_;
    std::vector<std::pair<std::string, std::string>> savedGovernors_;
};
