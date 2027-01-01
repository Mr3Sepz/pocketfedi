// The phone interface: gestures, navigation, sheets, settings-like pages and
// the picture viewer. Lists and cards are the same as on the handheld.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ui;

namespace {
const SDL_Color kBar{20, 20, 26, 255}, kLine{44, 44, 56, 255}, kSheet{32, 32, 42, 255}, kChip{36, 36, 46, 255};
SDL_Color dim(SDL_Color c, int pct) {
    return {static_cast<Uint8>(c.r * pct / 100 + kBar.r * (100 - pct) / 100), static_cast<Uint8>(c.g * pct / 100 + kBar.g * (100 - pct) / 100),
            static_cast<Uint8>(c.b * pct / 100 + kBar.b * (100 - pct) / 100), 255};
}
} // namespace

// ================================================================ layout

void App::relayout() {
    if (!touch) return;
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    int oldW = W;
    setTouchLayout(w, h, density_, true);
    gTextScale = scale;
    fs_ = S(savedFs_);
    theme_.size = fs_;
    applyChrome();
    if (oldW != W) cardCache_.clear();
    SDL_RendererInfo info;
    int maxTex = 4096;
    if (SDL_GetRendererInfo(renderer_, &info) == 0 && info.max_texture_height > 0) maxTex = info.max_texture_height;
    images_->setSizes(S(48), std::min(CARD_W, 1440), std::min(2048, maxTex), std::min(8192, maxTex));
    dirty_ = true;
}

bool App::navVisible() const {
    if (views_.empty()) return true;
    return views_.size() == 1 && (views_[0]->kind == ViewKind::Notifications || views_[0]->root);
}

void App::applyChrome() {
    int bot = navVisible() ? SAFE_BOTTOM + S(56) : SAFE_BOTTOM;
    BOT = bot;
    LIST_BOTTOM = H - BOT - S(8);
    // The search has two more rows below its field.
    TOP = SAFE_TOP + S(52) + (!views_.empty() && views_.back()->box ? S(views_.back()->box->sortable() ? 121 : 82) : 0);
    int top = TOP + S(8);
    if (views_.empty()) {
        bool error = false;
        for (const SourceState& s : sources_) error |= !s.error.empty();
        if (error) top += S(40);
    }
    CardList& l = views_.empty() ? feed_ : views_.back()->list;
    int from = l.top < 0 ? LIST_TOP : l.top; // each list remembers its own
    LIST_TOP = top;
    if (from != top) {
        l.y += top - from;
        l.target = l.y;
    }
    l.top = top;
}

// ============================================================== gestures

void App::onFinger(const SDL_Event& e) {
    if (!touch) return;
    float x = e.tfinger.x * W, y = e.tfinger.y * H;
    // Fingers whose "up" got lost (another screen came in front) are forgotten,
    // otherwise the next tap would count as a second finger.
    if (e.type == SDL_FINGERDOWN && SDL_GetNumTouchFingers(e.tfinger.touchId) <= 1) fingers_.clear();
    if (e.type == SDL_FINGERDOWN) fingerDown(e.tfinger.fingerId, x, y);
    else if (e.type == SDL_FINGERMOTION) fingerMove(e.tfinger.fingerId, x, y);
    else if (e.type == SDL_FINGERUP) fingerUp(e.tfinger.fingerId, x, y, false);
}

void App::fingerDown(SDL_FingerID id, float x, float y) {
    dirty_ = true;
    // A new touch sequence: forget fingers whose "up" got lost.
    if (fingers_.size() >= 2) fingers_.clear();
    fingers_.push_back({id, x, y});
    if (fingers_.size() == 1) {
        downX_ = x;
        downY_ = y;
        downMs_ = nowMs_;
        downFrames_ = 0;
        dragging_ = holdDone_ = multi_ = false;
        // Touching a rolling list only stops it; the bars stay usable.
        stoppedFling_ = std::fabs(fling_) > S(60) && (viewer_ || actions_ || (y > TOP && y < H - BOT));
        fling_ = 0;
        moves_.clear();
        moves_.push_back({nowMs_, x, y});
    } else {
        multi_ = true;
        pinchDist_ = std::hypot(fingers_[0].x - fingers_[1].x, fingers_[0].y - fingers_[1].y);
    }
}

void App::fingerMove(SDL_FingerID id, float x, float y) {
    dirty_ = true;
    Finger* f = nullptr;
    for (Finger& g : fingers_)
        if (g.id == id) f = &g;
    if (!f) return;
    float dx = x - f->x, dy = y - f->y;

    if (fingers_.size() == 2 && viewer_) {
        // Pinch: zoom around the middle of the two fingers.
        f->x = x;
        f->y = y;
        float d = std::hypot(fingers_[0].x - fingers_[1].x, fingers_[0].y - fingers_[1].y);
        float mx = (fingers_[0].x + fingers_[1].x) / 2, my = (fingers_[0].y + fingers_[1].y) / 2;
        Viewer& v = *viewer_;
        if (pinchDist_ > S(10) && d > 0) {
            float old = v.zoom;
            v.zoom = std::clamp(v.zoom * d / pinchDist_, 0.5f, 10.0f);
            float k = v.zoom / old;
            v.panX = (v.panX + mx) * k - mx;
            v.panY = (v.panY + my) * k - my;
        }
        // Both fingers moving together shift the picture.
        v.panX -= dx / 2;
        v.panY -= dy / 2;
        pinchDist_ = d;
        return;
    }
    if (!dragging_ && fingers_.size() == 1 && !multi_) {
        float tx = x - downX_, ty = y - downY_;
        if (std::hypot(tx, ty) < S(9) || holdDone_) return;
        dragging_ = true;
        dragVertical_ = std::fabs(ty) >= std::fabs(tx) * 0.8f;
        // Without a jump: the first few pixels count as start.
        dx = dy = 0;
    }
    f->x = x;
    f->y = y;
    moves_.push_back({nowMs_, x, y});
    while (moves_.size() > 2 && nowMs_ - moves_.front().t > 100) moves_.pop_front();
    if (!dragging_ || multi_) return;

    if (viewer_) {
        Viewer& v = *viewer_;
        bool zoomed = v.zoom > 1.01f;
        if (zoomed || (dragVertical_ && v.fitWidth)) {
            v.panX -= dx;
            v.panY -= dy;
        } else if (dragVertical_) v.dragY += dy;
        else v.dragX += dx;
        return;
    }
    if (!actions_ && !dragVertical_ && views_.empty() && downY_ > SAFE_TOP && downY_ < TOP) {
        chipsX_ = std::clamp(chipsX_ - dx, 0.0f, static_cast<float>(std::max(0, chipsW_ - W)));
        return;
    }
    if (ListView* v = !dragVertical_ && !actions_ ? searchView() : nullptr) {
        int line = downY_ > SAFE_TOP + S(52) && downY_ < TOP ? std::clamp(static_cast<int>(downY_ - SAFE_TOP - S(52)) / S(39), 0, 2) : -1;
        if (line >= 0) {
            v->box->scroll[line] = std::clamp(v->box->scroll[line] - dx, 0.0f, static_cast<float>(std::max(0, v->box->width[line] - W)));
            return;
        }
    }
    if (dragVertical_) scrollBy(dy);
}

void App::fingerUp(SDL_FingerID id, float x, float y, bool cancelled) {
    dirty_ = true;
    // A fast flick may have only a few events: the last position counts, so
    // that it is a drag and not a tap.
    if (!cancelled && fingers_.size() == 1 && std::hypot(x - fingers_[0].x, y - fingers_[0].y) > 1) fingerMove(id, x, y);
    bool known = false;
    for (size_t i = 0; i < fingers_.size(); ++i)
        if (fingers_[i].id == id) {
            fingers_.erase(fingers_.begin() + static_cast<long>(i));
            known = true;
            break;
        }
    if (!known || !fingers_.empty()) return;
    if (multi_) {
        if (viewer_ && viewer_->zoom < 1) viewer_->zoom = 1;
        return;
    }
    if (!dragging_) {
        if (cancelled || holdDone_ || stoppedFling_) return;
        if (viewer_) {
            // Double tap zooms, single tap (after a moment) shows/hides the bars.
            bool twice = nowMs_ - lastTapMs_ < 320 && std::hypot(x - lastTapX_, y - lastTapY_) < S(40);
            for (size_t i = hits_.size(); i-- > 0;) {
                SDL_Point p{static_cast<int>(x), static_cast<int>(y)};
                if (hits_[i].id != "viewer" && SDL_PointInRect(&p, &hits_[i].r) && hits_[i].tap) {
                    auto fn = hits_[i].tap;
                    fn();
                    return;
                }
            }
            if (twice) {
                Viewer& v = *viewer_;
                float old = v.zoom;
                v.zoom = v.zoom > 1.2f ? 1.0f : 2.5f;
                float k = v.zoom / old;
                v.panX = (v.panX + x) * k - x;
                v.panY = (v.panY + y) * k - y;
                v.overlay = v.zoom <= 1.0f;
                lastTapMs_ = 0;
            } else {
                viewer_->overlay = !viewer_->overlay;
                lastTapMs_ = nowMs_;
                lastTapX_ = x;
                lastTapY_ = y;
            }
            return;
        }
        SDL_Point p{static_cast<int>(x), static_cast<int>(y)};
        for (size_t i = hits_.size(); i-- > 0;) {
            if (!SDL_PointInRect(&p, &hits_[i].r)) continue;
            auto fn = hits_[i].tap; // the action may rebuild hits_
            if (!opt_.hitsFile.empty()) SDL_Log("Geste: tippen %s", hits_[i].id.c_str());
            if (fn) fn();
            return;
        }
        return;
    }
    // End of a drag
    if (!opt_.hitsFile.empty()) SDL_Log("Geste: ziehen %.0f,%.0f nach %.0f,%.0f in %u ms", downX_, downY_, x, y, nowMs_ - downMs_);
    float vx = 0, vy = 0;
    if (moves_.size() >= 2) {
        const Move &a = moves_.front(), &b = moves_.back();
        float dt = static_cast<float>(std::max<uint32_t>(1, b.t - a.t)) / 1000;
        if (nowMs_ - b.t < 80) {
            vx = (b.x - a.x) / dt;
            vy = (b.y - a.y) / dt;
        }
    }
    if (viewer_) {
        Viewer& v = *viewer_;
        int n = static_cast<int>(v.post->media.size());
        if (v.dragY > S(110) || v.dragY < -S(110) || (std::fabs(v.dragY) > S(30) && std::fabs(vy) > S(900))) {
            viewer_.reset();
            return;
        }
        int d = 0;
        if (v.dragX < -W / 4.0f || (v.dragX < -S(20) && vx < -S(400))) d = 1;
        if (v.dragX > W / 4.0f || (v.dragX > S(20) && vx > S(400))) d = -1;
        if (d && v.index + d >= 0 && v.index + d < n) {
            v.index += d;
            v.zoom = 1;
            v.panX = v.panY = 0;
            v.initialised = false;
        }
        v.dragX = v.dragY = 0;
        if (dragVertical_ && v.fitWidth && v.zoom <= 1.01f) fling_ = vy;
        return;
    }
    if (pull_ > S(64) && views_.empty()) {
        pull_ = 0;
        images_->forgetFailed();
        refresh();
        return;
    }
    if (dragVertical_) fling_ = std::clamp(vy, -static_cast<float>(S(6000)), static_cast<float>(S(6000)));
    else if (!views_.empty() && !actions_ && dragging_ && x - downX_ > W * 0.3f && vx > S(300) && !(views_.back()->box && downY_ < TOP)) goBack(); // swipe right: back
}

void App::scrollBy(float dy) {
    if (actions_) {
        actions_->y -= dy;
        return;
    }
    if (!views_.empty() && views_.back()->page) {
        views_.back()->page->y -= dy;
        return;
    }
    CardList& l = views_.empty() ? feed_ : views_.back()->list;
    scrollList(l, dy);
}

void App::scrollList(CardList& l, float dy) {
    int n = static_cast<int>(l.items.size());
    if (n == 0) return;
    l.sel = std::clamp(l.sel, 0, n - 1);
    const bool isFeed = views_.empty();
    if (isFeed && dy != 0) userMoved_ = true;
    if (pull_ > 0) { // release the pulled gap first
        float p = std::max(0.0f, pull_ + dy * 0.5f);
        if (dy < 0) {
            pull_ = p;
            return;
        }
    }
    auto height = [&](int i) {
        return cardHeight(l.items[static_cast<size_t>(i)], l.modes[static_cast<size_t>(i)],
                          std::min(l.items[static_cast<size_t>(i)]->depth, MAX_DEPTH) * DEPTH_INDENT);
    };
    l.y += dy;
    // The first card that is still visible becomes the anchor.
    while (l.y > LIST_TOP && l.sel > 0) {
        --l.sel;
        l.y -= height(l.sel) + GAP;
    }
    while (l.sel + 1 < n) {
        int h = height(l.sel) + GAP;
        if (l.y + h > LIST_TOP) break;
        l.y += h;
        ++l.sel;
    }
    // Not beyond the end.
    float bottom = l.y;
    bool end = true;
    for (int i = l.sel; i < n; ++i) {
        bottom += height(i) + (i + 1 < n ? GAP : 0);
        if (isFeed && i + 1 == n)
            if (std::string note = coverageNote(); !note.empty())
                bottom += layoutPlain(*text_, note, CARD_W - S(24), S(13), FontStyle::Regular, kDim).height + S(24);
        if (bottom > LIST_BOTTOM) {
            end = false;
            break;
        }
    }
    if (end && bottom < LIST_BOTTOM) {
        l.y += LIST_BOTTOM - bottom;
        while (l.y > LIST_TOP && l.sel > 0) {
            --l.sel;
            l.y -= height(l.sel) + GAP;
        }
        if (dy < 0) fling_ = 0;
    }
    if (l.sel == 0 && l.y > LIST_TOP) {
        if (isFeed && dy > 0 && dragging_ && !fingers_.empty()) pull_ = std::min(static_cast<float>(S(110)), pull_ + (l.y - LIST_TOP) * 0.5f);
        else fling_ = 0;
        l.y = static_cast<float>(LIST_TOP);
    }
    l.target = l.y;
}

// Moves on slowly until the end; stops while a finger is down.
void App::autoScrollStep(CardList& l, uint32_t dt) {
    if (!autoScroll_ || autoPaused_ || nowMs_ < autoHoldUntil_ || l.items.empty()) return;
    const int sel = l.sel;
    const float y = l.y;
    scrollList(l, -static_cast<float>(S(autoSpeed_ * 8)) * static_cast<float>(dt) / 1000);
    autoMoving_ = l.sel != sel || std::fabs(l.y - y) > 0.01f;
    if (autoMoving_) dirty_ = true;
}

void App::drawAutoScroll() {
    const int d = S(44), x = W - d - S(12), y = H - BOT - d - S(12);
    shapes_->roundRect({x, y, d, d}, d / 2, autoPaused_ ? SDL_Color{70, 92, 140, 235} : SDL_Color{44, 44, 58, 215});
    if (autoPaused_) {
        shapes_->icon(Icon::Play, x + S(11), y + S(11), S(22), kText);
    } else {
        const int bw = S(4), bh = S(16);
        fillRect({x + d / 2 - S(3) - bw, y + (d - bh) / 2, bw, bh}, kText);
        fillRect({x + d / 2 + S(3), y + (d - bh) / 2, bw, bh}, kText);
    }
    addHit({x - S(4), y - S(4), d + S(8), d + S(8)}, "autoscroll", [this] {
        autoPaused_ = !autoPaused_;
        autoHoldUntil_ = 0;
        toast(autoPaused_ ? "Automatisches Scrollen angehalten" : "Weiter geht\xE2\x80\x99s", 1500);
    });
}

void App::goFeed() {
    if (views_.empty()) {
        if (feed_.sel == 0 && feed_.y >= LIST_TOP - 1) {
            images_->forgetFailed();
            refresh();
        } else {
            feed_.sel = 0;
            feed_.y = feed_.target = static_cast<float>(LIST_TOP);
        }
    }
    views_.clear();
    applyChrome();
}

void App::goBack() {
    dirty_ = true;
    fling_ = 0;
    if (viewer_) viewer_.reset();
    else if (actions_) actions_.reset();
    else if (keyboard_) keyboard_.reset();
    else if (!views_.empty()) views_.pop_back();
    else if (filter_ != 0) {
        cycleFilter(-filter_);
    } else {
        saveState();
        SDL_MinimizeWindow(window_);
    }
}

void App::updateTouch() {
    uint32_t dt = std::min<uint32_t>(50, nowMs_ - pausedMs_);
    pausedMs_ = nowMs_;
    applyChrome();
    // Long press (a hiccup of the phone does not count as holding still)
    ++downFrames_;
    // Injected touches in a busy emulator pause up to a second after "down".
    const uint32_t holdMs = opt_.hitsFile.empty() ? 450 : 1500;
    if (fingers_.size() == 1 && !dragging_ && !multi_ && !holdDone_ && nowMs_ - downMs_ > holdMs && downFrames_ > 9 && !viewer_ &&
        !SDL_HasEvent(SDL_FINGERUP) && !SDL_HasEvent(SDL_FINGERMOTION)) { // a slow frame must not turn a tap into a long press
        SDL_Point p{static_cast<int>(downX_), static_cast<int>(downY_)};
        for (size_t i = hits_.size(); i-- > 0;) {
            if (!SDL_PointInRect(&p, &hits_[i].r)) continue;
            if (hits_[i].hold) {
                auto fn = hits_[i].hold;
                holdDone_ = true; // only now: without an action it stays a tap
                if (!opt_.hitsFile.empty()) SDL_Log("Geste: halten %s", hits_[i].id.c_str());
                fn();
                dirty_ = true;
                break;
            }
            if (hits_[i].id == "scrim") break;
        }
    }
    if (fling_ != 0 && fingers_.empty()) {
        float d = fling_ * static_cast<float>(dt) / 1000;
        if (viewer_) viewer_->panY -= d;
        else scrollBy(d);
        fling_ *= std::exp(-static_cast<float>(dt) / 1000 * 2.2f);
        if (std::fabs(fling_) < S(15)) fling_ = 0;
        dirty_ = true;
    }
    if (pull_ > 0 && fingers_.empty()) {
        pull_ = pull_ * 0.7f < 2 ? 0 : pull_ * 0.7f;
        dirty_ = true;
    }
    autoMoving_ = false;
    if (viewer_) touchViewer();
    if (viewer_ || actions_ || keyboard_ || !fingers_.empty() || fling_ != 0 || pull_ > 0) autoHoldUntil_ = nowMs_ + 2500;
    if (viewer_ || actions_ || keyboard_) return;

    if (views_.empty()) {
        if (feed_.items.empty()) return;
        scrollList(feed_, 0); // heights may have changed
        if (!initialPhase_ && !restorePending_) autoScrollStep(feed_, dt);
        if (lastVisible_ >= static_cast<int>(feed_.items.size()) - 8) loadMore();
        if (!restorePending_ && !initialPhase_) {
            const PostPtr& cur = feed_.items[static_cast<size_t>(feed_.sel)];
            if (cur->sortTime > seenTime_ && cur->sortTime < 4102444800LL) seenTime_ = cur->sortTime;
            if (cur->key() != lastSavedKey_ && nowMs_ - lastStateSave_ > 5000) {
                saveState();
                lastStateSave_ = nowMs_;
            }
        }
    } else {
        ListView& v = *views_.back();
        if (v.page) return;
        scrollList(v.list, 0);
        autoScrollStep(v.list, dt);
        if (v.kind != ViewKind::Thread && !v.insidePaused && lastVisible_ >= static_cast<int>(v.list.items.size()) - 6) loadView(&v, true);
    }
}

void App::touchViewer() {
    Viewer& v = *viewer_;
    const Media& m = v.post->media[static_cast<size_t>(std::clamp(v.index, 0, static_cast<int>(v.post->media.size()) - 1))];
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = full && full->state == ImageEntry::Ready ? full : images_->get(m.previewUrl, ImageClass::Preview);
    int iw = m.width, ih = m.height;
    if (e && e->state == ImageEntry::Ready) {
        iw = e->srcW;
        ih = e->srcH;
    }
    if (iw <= 0 || ih <= 0) return;
    double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
    if (!v.initialised) {
        // Pictures much longer than the screen start at full width, at the top.
        v.fitWidth = static_cast<double>(ih) / iw > static_cast<double>(H) / W * 1.15 && m.videoUrl.empty();
        v.initialised = true;
    }
    double sc = (v.fitWidth ? static_cast<double>(W) / iw : fit) * v.zoom;
    double dw = iw * sc, dh = ih * sc;
    v.panX = dw > W + 1 ? std::clamp(v.panX, 0.0f, static_cast<float>(dw - W)) : 0;
    v.panY = dh > H + 1 ? std::clamp(v.panY, 0.0f, static_cast<float>(dh - H)) : 0;
}

// =============================================================== drawing

void App::button(const SDL_Rect& r, const std::string& label, bool filled, const std::string& id, std::function<void()> fn) {
    if (filled) shapes_->roundRect(r, r.h / 2, kAccent);
    else shapes_->roundOutline(r, r.h / 2, {92, 92, 112, 255}, kBg);
    int ts = S(15);
    float tw = std::min<float>(text_->measure(label, ts, FontStyle::Bold), r.w - S(16));
    text_->drawClipped(label, r.x + (r.w - tw) / 2, r.y + (r.h - text_->lineHeight(ts)) / 2, r.w - S(16), ts, FontStyle::Bold,
                       filled ? kBg : kText);
    addHit(r, id, std::move(fn));
}

void App::drawTouchTop() {
    fillRect({0, 0, W, TOP}, kBar);
    fillRect({0, TOP - 1, W, 1}, kLine);
    addHit({0, 0, W, TOP}, "top", [this] {
        // Like on other phones: tapping the bar goes to the top.
        if (!views_.empty() && !views_.back()->page) {
            views_.back()->list.sel = 0;
            views_.back()->list.y = views_.back()->list.target = static_cast<float>(LIST_TOP);
        }
    });
    const int y = SAFE_TOP, h = TOP - SAFE_TOP;
    if (!views_.empty()) {
        ListView& v = *views_.back();
        if (v.box) {
            drawSearchTop(v);
            return;
        }
        int x = S(16);
        if (!v.root) {
            int is = S(24);
            shapes_->icon(Icon::Back, S(14), y + (h - is) / 2, is, kText);
            addHit({0, y, S(56), h}, "back", [this] { goBack(); });
            x = S(54);
        }
        std::string title = v.title;
        // The handheld titles carry small symbols in front.
        size_t sp = title.find(' ');
        if (sp != std::string::npos && sp <= 4 && static_cast<unsigned char>(title[0]) >= 0xE2) title.erase(0, sp + 1);
        text_->drawClipped(title, x, y + (h - text_->lineHeight(S(18))) / 2, W - x - S(16), S(18), FontStyle::Bold, kText);
        return;
    }
    // Filter row
    const int ch = S(34), ts = S(14);
    int x = S(10) - static_cast<int>(chipsX_);
    const int x0 = x;
    // Order of the feed
    {
        const bool on = order_ != Order::New;
        const int is = S(18);
        std::string label = on ? orderName(order_) : "";
        int w = S(12) + is + (on ? S(7) + static_cast<int>(text_->measure(label, ts, FontStyle::Bold)) : 0) + S(12);
        SDL_Rect r{x, y + (h - ch) / 2, w, ch};
        shapes_->roundRect(r, ch / 2, on ? dim(kAccent, 45) : kChip);
        shapes_->icon(Icon::Sort, x + S(12), r.y + (ch - is) / 2, is, on ? kText : kDim);
        if (on) text_->draw(label, x + S(19) + is, r.y + (ch - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, kText);
        addHit({x - S(3), y, w + S(6), h}, "order", [this] { openOrderMenu(); });
        x += w + S(7);
        if (ranged()) {
            std::string per = periodName(period_);
            int pw = static_cast<int>(text_->measure(per, ts, FontStyle::Bold)) + S(26);
            shapes_->roundRect({x, r.y, pw, ch}, ch / 2, dim(kAccent, 45));
            text_->draw(per, x + S(13), r.y + (ch - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, kText);
            addHit({x - S(3), y, pw + S(6), h}, "period", [this] { openPeriodMenu(order_); });
            x += pw + S(7);
        }
    }
    for (size_t i = 0; i < filters_.size(); ++i) {
        const FilterOption& f = filters_[i];
        bool on = static_cast<int>(i) == filter_;
        bool error = false, loading = false;
        for (size_t k = 0; k < sources_.size(); ++k) {
            bool match = f.source >= 0 ? static_cast<int>(k) == f.source
                                       : f.platform < 0 || static_cast<int>(sources_[k].src->platform()) == f.platform;
            if (match && f.platform >= 0) error |= !sources_[k].error.empty();
            if (match) loading |= sources_[k].loading;
        }
        SDL_Color c = f.platform < 0 ? kAccent : platformColor(static_cast<Platform>(f.platform));
        std::string label = f.label;
        float tw = text_->measure(label, ts, FontStyle::Bold);
        int w = static_cast<int>(tw) + S(26);
        SDL_Rect r{x, y + (h - ch) / 2, w, ch};
        if (on) shapes_->roundRect(r, ch / 2, dim(c, 45));
        else shapes_->roundRect(r, ch / 2, kChip);
        text_->draw(label, x + S(13), r.y + (ch - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, on ? kText : kDim);
        if (error) shapes_->roundRect({x + w - S(9), r.y, S(9), S(9)}, S(5), kError);
        else if (loading && on) {
            int bw = w - S(26);
            int p = static_cast<int>(nowMs_ / 4 % static_cast<uint32_t>(std::max(1, bw * 2)));
            int bx = p < bw ? p : 2 * bw - p;
            fillRect({x + S(13) + std::max(0, bx - S(12)), r.y + ch - S(4), S(12), S(2)}, c);
        }
        int idx = static_cast<int>(i);
        addHit({x - S(3), y, w + S(6), h}, "chip|" + label, [this, idx] {
            if (idx == filter_) {
                goFeed();
                return;
            }
            cycleFilter(idx - filter_);
        });
        x += w + S(7);
    }
    chipsW_ = x - x0 + S(12);
}

void App::drawNav() {
    int top = H - BOT;
    fillRect({0, top, W, BOT}, kBar);
    fillRect({0, top, W, 1}, kLine);
    addHit({0, top, W, BOT}, "navbar", nullptr);
    const bool notif = !views_.empty() && views_[0]->kind == ViewKind::Notifications;
    const bool search = !views_.empty() && views_[0]->box != nullptr && views_[0]->root;
    const bool page = !views_.empty() && views_[0]->root && !search;
    struct Item {
        Icon icon;
        const char* label;
        const char* id;
        bool on;
        std::function<void()> fn;
    };
    const Item items[] = {
        {Icon::Home, "Feed", "nav|feed", views_.empty(), [this] { goFeed(); }},
        {Icon::Search, "Suche", "nav|search", search, [this] { openSearchPage(); }},
        {Icon::Edit, "Schreiben", "nav|write", false, [this] { openNewPostPicker(); }},
        {Icon::Bell, "Mitteilungen", "nav|bell", notif, [this] {
             if (!views_.empty() && views_[0]->kind == ViewKind::Notifications) views_.clear();
             size_t before = views_.size();
             openNotifications();
             if (views_.size() > before && before > 0) views_.erase(views_.begin(), views_.begin() + static_cast<long>(before));
         }},
        {Icon::Menu, "Men\xC3\xBC", "nav|menu", page, [this] {
             views_.clear();
             openMenuPage();
         }},
    };
    const int n = 5, cw = W / n, is = S(23), ts = S(11);
    for (int i = 0; i < n; ++i) {
        const Item& it = items[i];
        SDL_Color c = it.on ? kAccent : kDim;
        int x = i * cw;
        shapes_->icon(it.icon, x + (cw - is) / 2, top + S(8), is, c);
        float tw = std::min<float>(text_->measure(it.label, ts, FontStyle::Regular), cw - S(2));
        text_->drawClipped(it.label, x + (cw - tw) / 2, top + S(34), cw - S(2), ts, it.on ? FontStyle::Bold : FontStyle::Regular, c);
        addHit({x, top, cw, S(56)}, it.id, it.fn);
    }
}

void App::drawSheet() {
    ActionMenu& m = *actions_;
    fillRect({0, 0, W, H}, {0, 0, 0, 150});
    addHit({0, 0, W, H}, "scrim", [this] { actions_.reset(); });
    const int rowH = S(50), ts = S(16), side = std::max(0, (W - S(560)) / 2);
    Layout tl = layoutPlain(*text_, m.title, W - 2 * side - S(40), S(15), FontStyle::Bold, kDim);
    int tlines = std::min<int>(6, static_cast<int>(tl.lines.size()));
    int th = tlines ? tlines * text_->lineHeight(S(15)) + S(10) : 0;
    int n = static_cast<int>(m.items.size());
    int content = n * rowH;
    int maxH = (H - SAFE_TOP) * 3 / 4;
    int view = std::min(content, maxH - th - S(28));
    m.y = std::clamp(m.y, 0.0f, static_cast<float>(content - view));
    int boxH = S(22) + th + view + S(10) + SAFE_BOTTOM;
    SDL_Rect box{side, H - boxH, W - 2 * side, boxH + S(20)};
    shapes_->roundRect(box, S(20), kSheet);
    addHit({box.x, box.y, box.w, boxH}, "sheet", nullptr);
    shapes_->roundRect({W / 2 - S(18), box.y + S(8), S(36), S(4)}, S(2), kFaint);
    int y = box.y + S(20);
    if (tlines) drawLayout(renderer_, *text_, tl, box.x + S(20), y, tlines);
    y += th;
    SDL_Rect clip{box.x, y, box.w, view};
    SDL_RenderSetClipRect(renderer_, &clip);
    hitClip_ = clip;
    bool anyIcon = false;
    for (const ActionItem& it : m.items) anyIcon |= it.icon >= 0 || (!it.label.empty() && static_cast<unsigned char>(it.label[0]) >= 0xE2);
    for (int i = 0; i < n; ++i) {
        const ActionItem& it = m.items[static_cast<size_t>(i)];
        int ry = y + i * rowH - static_cast<int>(m.y);
        if (ry + rowH < clip.y || ry > clip.y + clip.h) continue;
        bool explained = it.label.find('(') != std::string::npos;
        // The handheld labels start with a symbol; here an icon takes its place.
        std::string label = it.label;
        int icon = it.icon;
        static const std::pair<const char*, Icon> kSymbols[] = {
            {"\xE2\x86\xA9 ", Icon::Reply}, {"\xF0\x9F\x92\xAC ", Icon::Chat}, {"\xF0\x9F\x91\xA4 ", Icon::User}, {"\xF0\x9F\x91\xA5 ", Icon::Users},
            {"\xF0\x9F\x96\xBC ", Icon::Search}, {"\xE2\x9E\x95 ", Icon::Plus}, {"\xE2\x9E\x96 ", Icon::Close}, {"\xE2\x9C\x8F ", Icon::Edit}, {"\xE2\x9C\x93 ", Icon::Check}};
        for (const auto& sy : kSymbols)
            if (label.compare(0, std::strlen(sy.first), sy.first) == 0) {
                label.erase(0, std::strlen(sy.first));
                icon = static_cast<int>(sy.second);
            }
        while (!label.empty() && label[0] == ' ') label.erase(0, 1);
        int indent = anyIcon ? S(38) : 0;
        if (icon >= 0) shapes_->icon(static_cast<Icon>(icon), box.x + S(20), ry + (rowH - S(21)) / 2, S(21), it.enabled ? kDim : kFaint);
        text_->drawClipped(label + (it.enabled || explained ? "" : "  (Anmeldung n\xC3\xB6tig)"), box.x + S(20) + indent,
                           ry + (rowH - text_->lineHeight(ts)) / 2, box.w - S(40) - indent, ts, FontStyle::Regular, it.enabled ? kText : kFaint);
        addHit({box.x, ry, box.w, rowH}, "sheet|" + it.label, [this, i] {
            ActionItem item = actions_->items[static_cast<size_t>(i)];
            if (!item.enabled) return;
            actions_.reset();
            if (item.run) item.run();
        });
    }
    SDL_RenderSetClipRect(renderer_, nullptr);
    hitClip_ = {0, 0, 0, 0};
    if (content > view) {
        int bh = std::max(S(24), view * view / content);
        int by = clip.y + static_cast<int>((view - bh) * (m.y / std::max(1, content - view)));
        shapes_->roundRect({box.x + box.w - S(6), by, S(3), bh}, S(2), {255, 255, 255, 90});
    }
}

void App::drawPage(ListView& v) {
    Page& pg = *v.page;
    std::vector<Row> rows;
    pg.build(rows);
    const int left = CARD_X + S(4), w = CARD_W - S(8), pad = S(14);
    const int ts = S(16), ss = S(13);
    int viewTop = TOP, viewH = H - BOT - TOP;
    pg.y = std::clamp(pg.y, 0.0f, static_cast<float>(std::max(0, pg.height - viewH)));
    int y0 = viewTop + S(10) - static_cast<int>(pg.y), y = y0;
    for (const Row& r : rows) {
        int ih = r.icon >= 0 ? S(22) : 0;
        int tx = left + pad + (ih ? ih + S(14) : 0);
        int right = left + w - pad;
        if (r.type == Row::Section) {
            y += S(12);
            text_->draw(r.label, left + S(4), y, S(13), FontStyle::Bold, kAccent);
            y += text_->lineHeight(S(13)) + S(6);
            continue;
        }
        if (r.type == Row::Text) {
            Layout l = layoutPlain(*text_, r.label, w - S(8), S(14), FontStyle::Regular, r.on ? kWarn : kDim);
            if (y + l.height > 0 && y < H) drawLayout(renderer_, *text_, l, left + S(4), y);
            y += l.height + S(10);
            continue;
        }
        if (r.type == Row::Button) {
            SDL_Rect b{left, y, w, S(46)};
            button(b, r.label, r.on, "row|" + r.label, r.tap);
            y += b.h + S(10);
            continue;
        }
        float vw = r.value.empty() || r.type == Row::Stepper ? 0 : text_->measure(r.value, ss, FontStyle::Regular) + S(8);
        int ctl = r.type == Row::Toggle ? S(56) : r.type == Row::Stepper ? S(124) : r.chevron ? S(18) : 0;
        int tw = right - tx - ctl - static_cast<int>(vw);
        Layout sub;
        int subH = 0;
        if (!r.sub.empty()) {
            sub = layoutPlain(*text_, r.sub, tw, ss, FontStyle::Regular, kDim);
            subH = sub.height + S(2);
        }
        int h = std::max(S(54), text_->lineHeight(ts) + subH + S(20));
        SDL_Rect box{left, y, w, h};
        if (y + h > 0 && y < H) {
            shapes_->roundRect(box, S(12), kCard);
            if (ih) shapes_->icon(static_cast<Icon>(r.icon), left + pad, y + (h - ih) / 2, ih, r.tint);
            int ty = y + (h - text_->lineHeight(ts) - subH) / 2;
            text_->drawClipped(r.label, tx, ty, tw, ts, FontStyle::Regular, kText);
            if (subH) drawLayout(renderer_, *text_, sub, tx, ty + text_->lineHeight(ts) + S(2));
            if (vw > 0) text_->draw(r.value, right - vw + S(8) - (r.chevron ? S(16) : 0), y + (h - text_->lineHeight(ss)) / 2, ss, FontStyle::Regular, kDim);
            addHit(box, "row|" + r.label, r.tap);
            if (r.type == Row::Toggle) {
                SDL_Rect t{right - S(48), y + (h - S(28)) / 2, S(48), S(28)};
                shapes_->roundRect(t, t.h / 2, r.on ? kAccent : SDL_Color{70, 70, 86, 255});
                int d = S(22);
                shapes_->roundRect({r.on ? t.x + t.w - d - S(3) : t.x + S(3), t.y + S(3), d, d}, d / 2, r.on ? kBg : kDim);
            } else if (r.type == Row::Stepper) {
                int d = S(36);
                SDL_Rect a{right - S(116), y + (h - d) / 2, d, d}, b{right - d, y + (h - d) / 2, d, d};
                shapes_->roundRect(a, d / 2, {54, 54, 70, 255});
                shapes_->roundRect(b, d / 2, {54, 54, 70, 255});
                text_->draw("\xE2\x88\x92", a.x + (d - text_->measure("\xE2\x88\x92", ts, FontStyle::Bold)) / 2, a.y + (d - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, kText);
                text_->draw("+", b.x + (d - text_->measure("+", ts, FontStyle::Bold)) / 2, b.y + (d - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, kText);
                float vw2 = text_->measure(r.value, ts, FontStyle::Bold);
                text_->draw(r.value, a.x + d + (S(44) - vw2) / 2, y + (h - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, kText);
                addHit({a.x - S(6), y, d + S(12), h}, "minus|" + r.label, r.minus);
                addHit({b.x - S(6), y, d + S(12), h}, "plus|" + r.label, r.plus);
            } else if (r.chevron) {
                int is = S(16);
                // small "go on" arrow: the back arrow's head, mirrored by a text sign
                text_->draw("\xE2\x80\xBA", right - S(8), y + (h - text_->lineHeight(S(20))) / 2, S(20), FontStyle::Regular, kDim);
                (void)is;
            }
        }
        y += h + S(8);
    }
    pg.height = y - y0 + S(20);
}

void App::drawWelcome() {
    int w = std::min(W - S(48), S(420)), x = (W - w) / 2;
    int y = TOP + (H - TOP - BOT) / 2 - S(170);
    y = std::max(y, TOP + S(20));
    const Platform ps[] = {Platform::Mastodon, Platform::Bluesky, Platform::Lemmy, Platform::Pixelfed};
    for (int i = 0; i < 4; ++i) shapes_->roundRect({W / 2 - S(58) + i * S(32), y, S(22), S(22)}, S(11), platformColor(ps[i]));
    y += S(44);
    Layout t = layoutPlain(*text_, "Willkommen bei pocketfedi", w, S(23), FontStyle::Bold, kText);
    drawLayout(renderer_, *text_, t, x, y);
    y += t.height + S(10);
    Layout l = layoutPlain(*text_,
                           "Mastodon, Bluesky, Lemmy und Pixelfed in einem gemeinsamen Feed. F\xC3\xBCge dein erstes Konto hinzu, oder "
                           "sieh dir vorher die App mit Beispielbeitr\xC3\xA4gen an.",
                           w, S(16), FontStyle::Regular, kDim);
    drawLayout(renderer_, *text_, l, x, y);
    y += l.height + S(24);
    button({x, y, w, S(50)}, "Konto hinzuf\xC3\xBCgen", true, "welcome|add", [this] { openAddAccount(); });
    y += S(62);
    button({x, y, w, S(50)}, "Beispiele ansehen", false, "welcome|demo", [this] { setDemo(true); });
}

void App::drawTouchToast() {
    if (toast_.empty() || nowMs_ > toastUntil_) return;
    Layout l = layoutPlain(*text_, toast_, std::min(W - S(64), S(460)), S(14), FontStyle::Regular, kText);
    float tw = 0;
    for (const LaidLine& ln : l.lines)
        for (const LaidRun& r : ln.runs) tw = std::max(tw, r.x + r.w);
    SDL_Rect r{static_cast<int>((W - tw) / 2) - S(16), H - (viewer_ ? SAFE_BOTTOM + S(60) : BOT) - S(20) - l.height - S(18), static_cast<int>(tw) + S(32), l.height + S(18)};
    shapes_->roundRect(r, S(16), {62, 62, 80, 245});
    drawLayout(renderer_, *text_, l, r.x + S(16), r.y + S(9));
}

void App::drawTouchViewer() {
    Viewer& v = *viewer_;
    int n = static_cast<int>(v.post->media.size());
    v.index = std::clamp(v.index, 0, n - 1);
    const Media& m = v.post->media[static_cast<size_t>(v.index)];
    Uint8 back = static_cast<Uint8>(255 - std::min(150.0f, std::fabs(v.dragY) / S(2)));
    fillRect({0, 0, W, H}, {0, 0, 0, back});
    addHit({0, 0, W, H}, "viewer", nullptr);
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = full;
    if (!full || full->state != ImageEntry::Ready) {
        ImageEntry* pre = images_->get(m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl, ImageClass::Preview);
        if (pre && pre->state == ImageEntry::Ready) e = pre;
    }
    int cx = W / 2, cy = H / 2;
    if (e && e->state == ImageEntry::Ready) {
        if (e->animated()) animating_ = true;
        int iw = e->srcW, ih = e->srcH;
        double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
        double sc = (v.fitWidth ? static_cast<double>(W) / iw : fit) * v.zoom;
        int dw = static_cast<int>(iw * sc), dh = static_cast<int>(ih * sc);
        SDL_Rect dst{(dw > W + 1 ? -static_cast<int>(v.panX) : (W - dw) / 2) + static_cast<int>(v.dragX),
                     (dh > H + 1 ? -static_cast<int>(v.panY) : (H - dh) / 2) + static_cast<int>(v.dragY), dw, dh};
        SDL_RenderCopy(renderer_, images_->texture(e, nowMs_), nullptr, &dst);
        cx = dst.x + dst.w / 2;
        cy = dst.y + dst.h / 2;
        if (dh > H + 1) {
            int bh = std::max(S(24), static_cast<int>(static_cast<double>(H) * H / dh));
            int by = static_cast<int>((H - bh) * (v.panY / std::max(1.0f, static_cast<float>(dh - H))));
            shapes_->roundRect({W - S(6), by, S(3), bh}, S(2), {255, 255, 255, 110});
        }
    } else {
        std::string s = e && e->state == ImageEntry::Failed ? "Bild nicht ladbar: " + e->error : e ? "Lade Bild \xE2\x80\xA6" : "Keine Vorschau";
        float tw = std::min<float>(text_->measure(s, S(15), FontStyle::Regular), W - S(40));
        text_->drawClipped(s, (W - tw) / 2, H / 2 - S(10), W - S(40), S(15), FontStyle::Regular, kDim);
    }
    PostPtr post = v.post;
    int index = v.index;
    if (!m.videoUrl.empty()) {
        int d = S(76);
        shapes_->roundRect({cx - d / 2, cy - d / 2, d, d}, d / 2, {0, 0, 0, 170});
        shapes_->icon(Icon::Play, cx - d / 4, cy - d / 4, d / 2, kText);
        addHit({cx - d, cy - d, 2 * d, 2 * d}, "play", [this, post, index] {
            const Media& md = post->media[static_cast<size_t>(index)];
            platform::playVideo(resolveUrl(md.videoUrl), post->author.displayName, md.kind == MediaKind::Gifv);
        });
    }
    if (v.showAlt && !m.alt.empty()) {
        Layout al = layoutPlain(*text_, m.alt, W - S(32), S(15), FontStyle::Regular, kText);
        int ah = std::min(al.height, H * 2 / 5) + S(24);
        int ay = H - SAFE_BOTTOM - S(52) - ah;
        fillRect({0, ay, W, ah}, {0, 0, 0, 205});
        drawLayout(renderer_, *text_, al, S(16), ay + S(12), -1, ay, ay + ah - text_->lineHeight(S(15)));
    }
    if (!v.overlay) return;
    int th = SAFE_TOP + S(52), is = S(24);
    fillRect({0, 0, W, th}, {0, 0, 0, 140});
    shapes_->icon(Icon::Close, S(16), SAFE_TOP + S(14), is, kText);
    addHit({0, 0, S(64), th}, "viewer|close", [this] { viewer_.reset(); });
    if (n > 1) {
        std::string c = std::to_string(v.index + 1) + " / " + std::to_string(n);
        float tw = text_->measure(c, S(15), FontStyle::Bold);
        text_->draw(c, (W - tw) / 2, SAFE_TOP + (S(52) - text_->lineHeight(S(15))) / 2, S(15), FontStyle::Bold, kText);
    }
    int bh = SAFE_BOTTOM + S(52), by = H - bh;
    fillRect({0, by, W, bh}, {0, 0, 0, 140});
    addHit({0, by, W, bh}, "viewer|bar", [] {});
    struct B {
        std::string label;
        std::function<void()> fn;
        bool on;
    };
    std::vector<B> bs;
    if (!m.alt.empty()) bs.push_back({"Bildtext", [this] { viewer_->showAlt = !viewer_->showAlt; }, v.showAlt});
    if (m.videoUrl.empty()) {
        std::string url = m.fullUrl;
        auto file = [this, url](const char* what) {
            std::string path = url.compare(0, 7, "demo://") == 0 ? resolveUrl(url) : images_->cachedFile(url);
            if (path.empty()) {
                toast("Das Bild ist noch nicht fertig geladen");
                return;
            }
            platform::call({{"do", what}, {"path", path}, {"url", url}});
        };
        bs.push_back({"Speichern", [file] { file("saveImage"); }, false});
        bs.push_back({"Teilen", [file] { file("shareImage"); }, false});
    } else {
        std::string url = post->url;
        bs.push_back({"Teilen", [url] { platform::share(url); }, false});
    }
    int cw = W / static_cast<int>(bs.size());
    for (size_t i = 0; i < bs.size(); ++i) {
        float tw = text_->measure(bs[i].label, S(15), FontStyle::Bold);
        text_->draw(bs[i].label, static_cast<int>(i) * cw + (cw - tw) / 2, by + (S(52) - text_->lineHeight(S(15))) / 2, S(15), FontStyle::Bold,
                    bs[i].on ? kAccent : kText);
        addHit({static_cast<int>(i) * cw, by, cw, S(52)}, "viewer|" + bs[i].label, bs[i].fn);
    }
}

void App::renderTouch() {
    applyChrome();
    hits_.clear();
    pendingHits_.clear();
    animating_ = false;
    cardBg_ = kCard;
    fillRect({0, 0, W, H}, kBg);
    if (!views_.empty() && views_.back()->page) {
        hitClip_ = {0, TOP, W, H - TOP - BOT};
        drawPage(*views_.back());
    } else {
        CardList& l = views_.empty() ? feed_ : views_.back()->list;
        hitClip_ = {0, TOP, W, H - TOP - BOT};
        lastVisible_ = 0;
        if (views_.empty() && sources_.empty()) {
            drawWelcome();
        } else if (l.items.empty()) {
            bool loading = false;
            std::string error;
            if (views_.empty()) {
                for (size_t i = 0; i < sources_.size(); ++i)
                    if (filterMatchesSource(static_cast<int>(i))) {
                        loading |= sources_[i].loading;
                        if (!sources_[i].error.empty()) error += (error.empty() ? "" : "\n") + std::string(platformName(sources_[i].src->platform())) + ": " + sources_[i].error;
                    }
            } else {
                loading = views_.back()->loading;
                error = views_.back()->error;
            }
            if (loading) {
                if (views_.empty()) drawFeedLoading(LIST_TOP);
                else drawViewLoading(*views_.back(), LIST_TOP);
            }
            std::string msg = loading ? "" : !error.empty() ? error : views_.empty() ? emptyFeedText() : views_.back()->box ? nothingFound(*views_.back()->box) : "Nichts gefunden.";
            Layout ml = layoutPlain(*text_, msg, W - S(64), S(16), FontStyle::Regular, error.empty() ? kDim : kError);
            drawLayout(renderer_, *text_, ml, S(32), TOP + S(90));
            if (views_.empty() && !loading) {
                SDL_Rect r{S(32), TOP + S(110) + ml.height, W - S(64), S(46)};
                if (ranged() && error.empty()) button(r, "Anderer Zeitraum", true, "otherperiod", [this] { openPeriodMenu(order_); });
                else button(r, "Neu laden", true, "reload", [this] { refresh(); });
            }
        } else {
            drawList(l);
            // last (partly) visible card
            float y = l.y;
            for (int i = l.sel; i < static_cast<int>(l.items.size()) && y < H; ++i) {
                lastVisible_ = i;
                y += cardHeight(l.items[static_cast<size_t>(i)], l.modes[static_cast<size_t>(i)],
                                std::min(l.items[static_cast<size_t>(i)]->depth, MAX_DEPTH) * DEPTH_INDENT) + GAP;
            }
            if (views_.empty() && y < H) {
                Layout note = layoutPlain(*text_, coverageNote(), CARD_W - S(24), S(13), FontStyle::Regular, kDim);
                if (note.height > 0) drawLayout(renderer_, *text_, note, CARD_X + S(12), static_cast<int>(y) + S(10));
            }
        }
        // Strip with a loading error, tap for details
        if (views_.empty() && LIST_TOP > TOP + S(20)) {
            for (const SourceState& s : sources_) {
                if (s.error.empty()) continue;
                hitClip_ = {0, 0, 0, 0};
                SDL_Rect r{CARD_X, TOP + S(6), CARD_W, S(34)};
                fillRect({0, TOP, W, S(44)}, kBg);
                shapes_->roundRect(r, S(10), {74, 36, 42, 255});
                shapes_->icon(Icon::Info, r.x + S(9), r.y + S(8), S(18), {255, 170, 170, 255});
                text_->drawClipped(std::string(platformName(s.src->platform())) + ": " + s.error, r.x + S(34), r.y + (r.h - text_->lineHeight(S(13))) / 2,
                                   r.w - S(44), S(13), FontStyle::Regular, kText);
                addHit(r, "error", [this] { openStatusPage(); });
                break;
            }
        }
        if (pull_ > 0) {
            int d = S(26);
            float p = std::min(1.0f, pull_ / S(64));
            SDL_Color c = p >= 1 ? kAccent : kDim;
            shapes_->icon(Icon::Refresh, (W - d) / 2, LIST_TOP + static_cast<int>(pull_) - d - S(6), d, c);
        }
        // new posts above
        if (views_.empty() && order_ == Order::New && feed_.sel > 0 && !feed_.items.empty()) {
            int n = 0;
            for (int i = 0; i < feed_.sel; ++i)
                if (seenTime_ > 0 && feed_.items[static_cast<size_t>(i)]->sortTime > seenTime_) ++n;
            if (n > 0) {
                std::string s = std::to_string(n) + (n == 1 ? " neuer Beitrag" : " neue Beitr\xC3\xA4ge");
                float tw = text_->measure(s, S(14), FontStyle::Bold);
                SDL_Rect r{static_cast<int>((W - tw) / 2) - S(24), LIST_TOP + S(4), static_cast<int>(tw) + S(48), S(36)};
                shapes_->roundRect(r, S(18), kAccent);
                shapes_->icon(Icon::Up, r.x + S(12), r.y + S(10), S(16), kBg);
                text_->draw(s, r.x + S(33), r.y + (r.h - text_->lineHeight(S(14))) / 2, S(14), FontStyle::Bold, kBg);
                hitClip_ = {0, 0, 0, 0};
                addHit(r, "newposts", [this] {
                    feed_.sel = 0;
                    feed_.y = feed_.target = static_cast<float>(LIST_TOP);
                });
            }
        }
        if (!views_.empty() && views_.back()->loading && !l.items.empty()) {
            animating_ = true;
            drawPill(viewLoadingText(*views_.back()));
        } else if (!views_.empty() && views_.back()->loading) {
            animating_ = true;
        } else if (views_.empty() && !l.items.empty()) {
            drawPill(feedProgress());
        }
        hitClip_ = {0, 0, 0, 0};
        if (!views_.empty() && views_.back()->dice) drawDiceButton(*views_.back());
        if (autoScroll_ && !l.items.empty()) {
            drawAutoScroll();
        }
    }
    hitClip_ = {0, 0, 0, 0};
    drawTouchTop();
    if (navVisible()) drawNav();
    else if (SAFE_BOTTOM > 0) fillRect({0, H - SAFE_BOTTOM, W, SAFE_BOTTOM}, kBg);
    if (actions_) drawSheet();
    if (viewer_) drawTouchViewer();
    // Pressed feedback
    if (fingers_.size() == 1 && !dragging_ && !holdDone_ && !viewer_) {
        SDL_Point p{static_cast<int>(downX_), static_cast<int>(downY_)};
        for (size_t i = hits_.size(); i-- > 0;) {
            if (!SDL_PointInRect(&p, &hits_[i].r)) continue;
            if (hits_[i].tap && hits_[i].id != "scrim" && hits_[i].id != "top" && hits_[i].r.h < H / 3)
                shapes_->roundRect(hits_[i].r, S(10), {255, 255, 255, 22});
            break;
        }
    }
    drawTouchToast();
}

void App::confirm(const std::string& question, const std::string& yes, std::function<void()> fn) {
    auto m = std::make_unique<ActionMenu>();
    m->title = question;
    m->items.push_back({yes, std::move(fn), true});
    m->items.push_back({"Abbrechen", nullptr, true});
    m->sel = 1;
    actions_ = std::move(m);
}

// ========================================================== test scripts

void App::writeHits() {
    if (opt_.hitsFile.empty()) return;
    std::string tmp = opt_.hitsFile + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    bool busy = !jobs_->idle() || http::active > 0 || images_->pending() > 0;
    std::fprintf(f, "#%s\n", busy ? "busy" : "idle");
    if (!toast_.empty() && nowMs_ < toastUntil_) std::fprintf(f, "!%s\n", toast_.c_str());
    for (const Hit& h : hits_) {
        std::string id = h.id;
        for (char& c : id)
            if (c == '\n' || c == '\t') c = ' ';
        std::fprintf(f, "%d\t%d\t%d\t%d\t%s\n", h.r.x, h.r.y, h.r.w, h.r.h, id.c_str());
    }
    std::fclose(f);
    std::rename(tmp.c_str(), opt_.hitsFile.c_str());
}

// tap:ID / hold:ID (part of a tappable area's name, topmost match),
// scroll:N (layout units, positive = further down), swipe:left|right|up|down,
// back, form:key=value;key=value, compose:key=value;..., cancel,
// expect:ID, gone:ID, toast:text, called:text, event:{json without commas}
bool App::scriptTouch(const std::string& t) {
    if (!touch) return false;
    auto arg = [&](const char* name) -> const char* {
        size_t n = std::strlen(name);
        return t.compare(0, n, name) == 0 ? t.c_str() + n : nullptr;
    };
    auto fail = [&](const std::string& what) {
        ++scriptFails_;
        std::fprintf(stderr, "script FAIL: %s (%s)\n", what.c_str(), t.c_str());
    };
    auto find = [&](const std::string& id) -> const Hit* {
        for (size_t i = hits_.size(); i-- > 0;) {
            if (hits_[i].id.find(id) == std::string::npos) continue;
            // covered by something else?
            SDL_Point c{hits_[i].r.x + hits_[i].r.w / 2, hits_[i].r.y + hits_[i].r.h / 2};
            for (size_t k = hits_.size(); k-- > i + 1;)
                if (SDL_PointInRect(&c, &hits_[k].r) && (hits_[k].id == "scrim" || hits_[k].id == "sheet" || hits_[k].id == "viewer")) return nullptr;
            return &hits_[i];
        }
        return nullptr;
    };
    auto values = [](const std::string& s) {
        std::map<std::string, std::string> m;
        size_t i = 0;
        while (i < s.size()) {
            size_t e = s.find(';', i);
            std::string kv = s.substr(i, e == std::string::npos ? std::string::npos : e - i);
            size_t q = kv.find('=');
            if (q != std::string::npos) m[kv.substr(0, q)] = kv.substr(q + 1);
            if (e == std::string::npos) break;
            i = e + 1;
        }
        return m;
    };
    if (const char* a = arg("tap:")) {
        const Hit* h = find(a);
        if (!h) fail("nicht gefunden");
        else if (h->tap) {
            auto fn = h->tap;
            fn();
        }
        dirty_ = true;
        return true;
    }
    if (const char* a = arg("hold:")) {
        const Hit* h = find(a);
        if (!h || !h->hold) fail("nicht gefunden");
        else {
            auto fn = h->hold;
            fn();
        }
        dirty_ = true;
        return true;
    }
    if (const char* a = arg("expect:")) {
        if (!find(a)) fail("fehlt");
        return true;
    }
    if (const char* a = arg("gone:")) {
        if (find(a)) fail("noch da");
        return true;
    }
    if (const char* a = arg("toast:")) {
        if (toast_.find(a) == std::string::npos) fail("Meldung ist: " + toast_);
        return true;
    }
    if (const char* a = arg("called:")) {
        std::string l = platform::lastCall().dump();
        if (l.find(a) == std::string::npos) fail("letzter Aufruf: " + l);
        return true;
    }
    if (const char* a = arg("first:")) { // the first post of the feed contains this text
        std::string f = feed_.items.empty() ? "" : feed_.items[0]->title + feed_.items[0]->body.plain();
        if (f.find(a) == std::string::npos) fail("erster Beitrag ist: " + f);
        return true;
    }
    if (const char* a = arg("top:")) { // order of the profiles: parts of handle or name, "" = an empty profile
        std::vector<std::string> want(1);
        for (const char* c = a; *c; ++c)
            if (*c == '|') want.emplace_back();
            else want.back() += *c;
        size_t i = 0;
        for (const PostPtr& x : views_.back()->list.items) {
            if (x->kind != ItemKind::Account || i >= want.size()) continue;
            const std::string& w = want[i++];
            if (w.empty() ? x->postsCount != 0 : (x->author.handle + " " + x->author.displayName).find(w) == std::string::npos) fail("Platz " + std::to_string(i) + ": " + x->author.handle);
        }
        if (i < want.size()) fail("nur " + std::to_string(i) + " Profile");
        return true;
    }
    if (const char* a = arg("found:")) { // the first post of the open list contains this text
        std::string f;
        if (!views_.empty())
            for (const PostPtr& x : views_.back()->list.items)
                if (x->kind == ItemKind::Post) {
                    f = x->title + x->body.plain();
                    break;
                }
        if (f.find(a) == std::string::npos) fail("erster Beitrag ist: " + f);
        return true;
    }
    if (const char* a = arg("mixed:")) { // the first N posts come from N accounts
        std::set<int> from;
        for (size_t i = 0; i < std::min<size_t>(feed_.items.size(), static_cast<size_t>(std::atoi(a))); ++i) from.insert(feed_.items[i]->source);
        if (static_cast<int>(from.size()) != std::atoi(a)) fail("nur " + std::to_string(from.size()) + " Konten");
        return true;
    }
    if (const char* a = arg("above:")) { // the current post is among the first N
        if (feed_.sel >= std::atoi(a) || feed_.items.empty()) fail("Platz " + std::to_string(feed_.sel + 1));
        return true;
    }
    if (t == "keep" || t == "kept") { // the posts up to the end of the screen do not move
        static std::vector<std::string> keys;
        std::vector<std::string> now;
        for (int i = 0; i <= lastVisible_ && i < static_cast<int>(feed_.items.size()); ++i) now.push_back(feed_.items[static_cast<size_t>(i)]->key());
        if (t == "keep") keys = now;
        else if (now.size() < keys.size() || !std::equal(keys.begin(), keys.end(), now.begin())) fail("Reihenfolge ge\xC3\xA4ndert");
        return true;
    }
    if (t == "mark" || t == "moved" || t == "still") { // does the list move by itself?
        static std::string at;
        const CardList& l = views_.empty() ? feed_ : views_.back()->list;
        std::string now = std::to_string(l.sel) + ":" + std::to_string(l.y);
        if (t == "mark") at = now;
        else if ((now == at) == (t == "moved")) fail("Liste " + at + " -> " + now);
        return true;
    }
    if (const char* a = arg("scroll:")) {
        scrollBy(static_cast<float>(-S(std::atof(a))));
        dirty_ = true;
        return true;
    }
    if (t == "back") {
        goBack();
        return true;
    }
    if (const char* a = arg("form:")) {
        nlohmann::json ev = {{"ev", "form"}, {"id", platform::lastCall().value("id", "")}, {"ok", true}, {"values", values(a)}};
        platform::push(ev.dump());
        return true;
    }
    if (const char* a = arg("compose:")) {
        nlohmann::json ev = {{"ev", "compose"}, {"key", platform::lastCall().value("key", "")}, {"values", values(a)}, {"media", nlohmann::json::array()}};
        auto v = values(a);
        if (v.count("image")) ev["media"].push_back({{"path", v["image"]}, {"alt", v["alt"]}, {"w", 640}, {"h", 480}});
        platform::push(ev.dump());
        return true;
    }
    if (const char* a = arg("oauth:")) {
        platform::push(nlohmann::json({{"ev", "oauth"}, {"uri", a}}).dump());
        return true;
    }
    return false;
}
