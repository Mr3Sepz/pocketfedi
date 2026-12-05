// Video playback inside the media viewer.
#include "App.h"

#include "UiConst.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
std::string clock(double s) {
    if (s < 0 || std::isnan(s)) s = 0;
    int t = static_cast<int>(s);
    char b[16];
    if (t >= 3600) std::snprintf(b, sizeof b, "%d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60);
    else std::snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}
} // namespace

std::string App::resolveUrl(const std::string& url) const {
    // Demo data: demo://host/path -> local file in fixtures/ (mpv reads files).
    if (url.compare(0, 7, "demo://") == 0) return opt_.fixturesDir + "/" + url.substr(7);
    return url;
}

bool App::updateVideo(const Media& m) {
    Viewer& v = *viewer_;
    const Post& p = *v.post;
    int n = static_cast<int>(p.media.size());
    auto change = [&](int d) {
        int ni = v.index + d;
        if (ni < 0 || ni >= n) return;
        v.video.reset();
        v.videoIndex = -1;
        v.index = ni;
        v.zoom = 1;
        v.panX = v.panY = 0;
        v.initialised = false;
    };
    if (pressed(Btn::B)) {
        revealed_.insert(p.key());
        if (v.video) saveSettings(); // keeps the volume
        viewer_.reset();
        return true;
    }
    if (pressed(Btn::L1)) {
        change(-1);
        return true;
    }
    if (pressed(Btn::R1)) {
        change(1);
        return true;
    }
    if (pressed(Btn::Select)) v.showAlt = !v.showAlt;
    bool gif = m.kind == MediaKind::Gifv;
    if (!VideoPlayer::available()) {
        if (pressed(Btn::Left)) change(-1);
        if (pressed(Btn::Right)) change(1);
        return true;
    }
    if (!v.video || v.videoIndex != v.index) {
        v.video = std::make_unique<VideoPlayer>(renderer_);
        v.videoIndex = v.index;
        v.video->setTargetSize(W, H);
        if (!v.video->open(resolveUrl(m.videoUrl), gif, gif, volume_)) {
            std::fprintf(stderr, "video: %s\n", v.video->error().c_str());
        }
    }
    VideoPlayer& vp = *v.video;
    if (pressed(Btn::A) || pressed(Btn::X)) {
        if (vp.ended() && !gif) vp.restart();
        else vp.togglePause();
    }
    if (gif) {
        if (pressed(Btn::Left)) change(-1);
        if (pressed(Btn::Right)) change(1);
        if (!viewer_ || !viewer_->video) return true;
    } else {
        if (repeat(Btn::Left)) vp.seek(-5);
        if (repeat(Btn::Right)) vp.seek(5);
    }
    if (repeat(Btn::Up) || repeat(Btn::Down)) {
        volume_ = std::clamp(volume_ + (held(Btn::Up) ? 10 : -10), 0, 130);
        vp.setVolume(volume_);
        v.volumeUntil = nowMs_ + 1500;
    }
    vp.update();
    return true;
}

void App::drawVideo(const Media& m) {
    Viewer& v = *viewer_;
    fillRect({0, 0, W, H}, {0, 0, 0, 255});
    VideoPlayer* vp = v.video.get();
    SDL_Texture* t = vp ? vp->texture() : nullptr;
    if (t) {
        int tw = vp->width(), th = vp->height();
        double s = std::min(static_cast<double>(W) / tw, static_cast<double>(H) / th);
        int dw = static_cast<int>(tw * s), dh = static_cast<int>(th * s);
        SDL_Rect dst{(W - dw) / 2, (H - dh) / 2, dw, dh};
        SDL_RenderCopy(renderer_, t, nullptr, &dst);
    } else if (!m.previewUrl.empty()) {
        ImageEntry* e = images_->get(m.previewUrl, ImageClass::Preview);
        if (e && e->state == ImageEntry::Ready) drawImage(e, {0, 0, W, H}, false, false);
    }

    const bool gif = m.kind == MediaKind::Gifv;
    std::string centre;
    SDL_Color centreColor = kText;
    if (!VideoPlayer::available()) {
        centre = "Videos brauchen libmpv: " + VideoPlayer::loadError();
        centreColor = kWarn;
    } else if (vp && !vp->error().empty()) {
        centre = vp->error();
        centreColor = kError;
    } else if (!t && m.kind == MediaKind::Audio && vp && vp->position() > 0) {
        centre = "\xE2\x99\xAA Audio";
    } else if (!t) {
        centre = "Lade Video \xE2\x80\xA6";
    } else if (vp && vp->buffering()) {
        centre = "Puffern \xE2\x80\xA6";
    }
    if (!centre.empty()) {
        Layout cl = layoutPlain(*text_, centre, W - 80, fs_, FontStyle::Bold, centreColor);
        int bh = cl.height + 20;
        fillRect({30, H / 2 - bh / 2, W - 60, bh}, {0, 0, 0, 170});
        drawLayout(renderer_, *text_, cl, 40, H / 2 - bh / 2 + 10);
    } else if (vp && vp->paused() && !gif) {
        // big play symbol
        SDL_Rect c{W / 2 - 40, H / 2 - 40, 80, 80};
        fillRect(c, {0, 0, 0, 150});
        float tw = text_->measure("\xE2\x96\xB6", 44, FontStyle::Bold);
        text_->draw("\xE2\x96\xB6", W / 2 - tw / 2 + 4, H / 2 - 30, 44, FontStyle::Bold, kText);
    }

    if (v.showAlt && !m.alt.empty()) {
        Layout al = layoutPlain(*text_, m.alt, W - 24, fs_ - 2, FontStyle::Regular, kText);
        int ah = std::min(al.height, H - 80) + 16;
        fillRect({0, H - BOT - 10 - ah, W, ah}, {0, 0, 0, 200});
        drawLayout(renderer_, *text_, al, 12, H - BOT - 10 - ah + 8, -1, H - BOT - 10 - ah, H - BOT);
    }

    // Volume
    if (nowMs_ < v.volumeUntil) {
        SDL_Rect box{W - 60, 60, 36, 200};
        fillRect(box, {0, 0, 0, 170});
        int fillH = (box.h - 16) * volume_ / 130;
        fillRect({box.x + 12, box.y + box.h - 8 - fillH, 12, fillH}, kAccent);
        std::string vs = std::to_string(volume_);
        float vw = text_->measure(vs, 13, FontStyle::Bold);
        text_->draw(vs, box.x + (box.w - vw) / 2, box.y + box.h + 4, 13, FontStyle::Bold, kText);
    }

    bool showOsd = (vp && (vp->paused() || vp->buffering())) || nowMs_ - v.lastInput < 3000 || !t;
    if (!showOsd) return;
    const Post& p = *v.post;
    // Progress bar + time
    int barY = H - BOT - 10;
    if (vp && vp->duration() > 0 && !gif) {
        fillRect({0, barY, W, 10}, {0, 0, 0, 170});
        int px = static_cast<int>(W * std::clamp(vp->position() / vp->duration(), 0.0, 1.0));
        fillRect({0, barY + 3, px, 4}, kAccent);
        fillRect({px - 3, barY + 1, 6, 8}, kText);
    }
    fillRect({0, H - BOT, W, BOT}, {0, 0, 0, 190});
    std::string info = std::to_string(v.index + 1) + "/" + std::to_string(p.media.size()) + "  ";
    if (gif) info += "GIF";
    else if (vp) info += clock(vp->position()) + " / " + clock(vp->duration());
    if (vp && vp->videoH() > 0) info += "  \xC2\xB7  " + std::to_string(vp->videoH()) + "p";
    if (vp && vp->droppedFrames() > 0) info += "  \xC2\xB7  " + std::to_string(vp->droppedFrames()) + " verworfen";
    if (vp && vp->audioFailed() && !gif) info += "  \xC2\xB7  kein Ton";
    float iw = text_->draw(info, 8, H - BOT + 2, 13, FontStyle::Bold, kText);
    std::string hints = gif ? "A Pause  \xE2\x97\x80\xE2\x96\xB6 Medium  B Zur\xC3\xBC" "ck"
                            : "A Pause  \xE2\x97\x80\xE2\x96\xB6 5 s  \xE2\x96\xB2\xE2\x96\xBC Lautst\xC3\xA4rke  L/R Medium  B Zur\xC3\xBC" "ck";
    if (!m.alt.empty()) hints = "SELECT Alt  " + hints;
    text_->drawClipped(hints, 8 + iw + 14, H - BOT + 2, W - iw - 30, 13, FontStyle::Regular, kDim);
}
