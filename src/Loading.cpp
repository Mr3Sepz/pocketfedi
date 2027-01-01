// What is shown while posts are on their way: one line per account with its
// state and card outlines in the place of the posts. Drawing only - nothing
// here waits, the first posts replace it as soon as they arrive.
#include "App.h"

#include "UiConst.h"

#include <algorithm>
#include <cmath>
#include <set>

using namespace ui;

namespace {
SDL_Color blend(SDL_Color a, SDL_Color b, float t) {
    auto m = [&](Uint8 x, Uint8 y) { return static_cast<Uint8>(x + (y - x) * t); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255};
}
} // namespace

// 0..1, a soft wave that runs down the screen
float App::wave(int y) const { return 0.5f + 0.5f * std::sin(static_cast<float>(nowMs_) / 260.0f - static_cast<float>(y) / static_cast<float>(S(110))); }

// Outlines of posts (or of people) from y down to the end of the screen.
void App::drawSkeleton(int y, bool rows) {
    const SDL_Color lo{38, 38, 48, 255}, hi{58, 58, 74, 255};
    auto bar = [&](int x, int by, int w, int h, int radius) { shapes_->roundRect({x, by, w, h}, radius, blend(lo, hi, wave(by))); };
    const int pad = S(12), lh = S(11);
    const int widths[3][3] = {{96, 88, 52}, {90, 64, 0}, {94, 97, 38}}; // percent
    for (int i = 0; y < H - BOT; ++i) {
        const bool picture = !rows && i % 3 == 1;
        const int lines = rows ? 0 : i % 3 == 1 ? 2 : 3;
        const int av = S(38), pic = picture ? CARD_W * 45 / 100 : 0;
        const int h = pad + av + (lines ? S(12) + lines * S(20) : 0) + (pic ? S(6) + pic : 0) + pad;
        const int x = CARD_X + pad, w = CARD_W - 2 * pad;
        shapes_->roundRect({CARD_X, y, CARD_W, h}, S(touch ? 14 : 6), {24, 24, 31, 255});
        bar(x, y + pad, av, av, av / 2);
        bar(x + av + S(12), y + pad + S(5), w * (i % 2 ? 34 : 42) / 100, lh, lh / 2);
        bar(x + av + S(12), y + pad + S(23), w * (i % 2 ? 46 : 30) / 100, S(9), S(4));
        int cy = y + pad + av + S(12);
        for (int l = 0; l < lines; ++l, cy += S(20)) bar(x, cy + S(4), w * widths[i % 3][l] / 100, lh, lh / 2);
        if (pic) bar(x, cy + S(6), w, pic, S(8));
        y += h + GAP;
    }
}

// The feed is still empty.
void App::drawFeedLoading(int y) {
    const int size = S(touch ? 15 : 17), small = S(touch ? 13 : 14);
    std::vector<size_t> list;
    for (size_t i = 0; i < sources_.size(); ++i)
        if (filterMatchesSource(static_cast<int>(i))) list.push_back(i);
    const size_t shown = std::min<size_t>(list.size(), 5);
    const int row = S(touch ? 40 : 30), head = S(touch ? 44 : 36);
    const int h = head + static_cast<int>(shown) * row + S(8);
    shapes_->roundRect({CARD_X, y, CARD_W, h}, S(touch ? 14 : 6), kCard);
    const int x = CARD_X + S(16), right = CARD_X + CARD_W - S(16);
    std::string title = !ranged()                      ? "Neue Beitr\xC3\xA4ge werden geholt"
                        : period_ == Period::All       ? orderName(order_) + ": alle Zeiten werden durchsucht"
                                                       : orderName(order_) + ": " + periodName(period_) + " werden durchsucht";
    text_->drawClipped(title, x, y + (head - text_->lineHeight(size)) / 2 + S(2), right - x, size, FontStyle::Bold, kText);
    int cy = y + head;
    for (size_t k = 0; k < shown; ++k, cy += row) {
        const SourceState& s = sources_[list[k]];
        const SDL_Color c = platformColor(s.src->platform());
        const int mid = cy + row / 2;
        std::string state;
        SDL_Color sc = kDim;
        if (s.loading) {
            const int waited = s.loadingSince ? static_cast<int>((nowMs_ - s.loadingSince) / 1000) : 0;
            const Deep* d = ranged() && list[k] < deep_.size() ? &deep_[list[k]] : nullptr;
            if (d && d->seen > 0) state = std::to_string(d->seen) + " gepr\xC3\xBC" "ft";
            else state = waited >= 5 ? "antwortet langsam (" + std::to_string(waited) + " s)" : "l\xC3\xA4" "dt \xE2\x80\xA6";
            if (waited >= 5) sc = kWarn;
            const int d0 = S(8), d1 = d0 + static_cast<int>(std::lround(S(7) * wave(cy)));
            shapes_->roundRect({x + S(8) - d1 / 2, mid - d1 / 2, d1, d1}, d1 / 2, blend(kCard, c, 0.35f));
            shapes_->roundRect({x + S(8) - d0 / 2, mid - d0 / 2, d0, d0}, d0 / 2, c);
        } else if (!s.error.empty()) {
            state = "nicht erreichbar";
            sc = kError;
            shapes_->icon(Icon::Info, x, mid - S(8), S(16), kError);
        } else {
            state = "nichts Neues";
            shapes_->icon(Icon::Check, x, mid - S(8), S(16), c);
        }
        const float sw = text_->measure(state, small, FontStyle::Regular);
        text_->draw(state, right - sw, mid - text_->lineHeight(small) / 2, small, FontStyle::Regular, sc);
        const int nx = x + S(26), room = right - static_cast<int>(sw) - S(12) - nx;
        const std::string name = platformName(s.src->platform());
        const float nw = text_->drawClipped(name, nx, mid - text_->lineHeight(size) / 2, room, size, FontStyle::Bold, kText);
        const int rest = room - static_cast<int>(nw) - S(8);
        if (rest > S(40))
            text_->drawClipped(s.src->displayName(), nx + static_cast<int>(nw) + S(8), mid - text_->lineHeight(small) / 2, rest, small, FontStyle::Regular, kDim);
    }
    drawSkeleton(y + h + GAP, false);
}

// A page (profile, search, ...) is still empty.
void App::drawViewLoading(const ListView& v, int y) {
    const int size = S(touch ? 14 : 15);
    text_->drawClipped(viewLoadingText(v), CARD_X + S(12), y + S(4), CARD_W - S(24), size, FontStyle::Regular, kDim);
    const bool rows = v.kind == ViewKind::Follows || (v.box && (v.box->what == Find::Accounts || v.box->what == Find::Communities));
    drawSkeleton(y + S(12) + text_->lineHeight(size), rows);
}

std::string App::viewLoadingText(const ListView& v) const {
    const std::string dots = " \xE2\x80\xA6";
    if (v.inside) {
        const PageCursor& c = *v.pagers[0].cursor; // (numbers only, written by the worker)
        return "Suche bei " + v.inside->author.displayName + (c.oldest ? ", bis " + shortDate(c.oldest) : "") + dots;
    }
    switch (v.kind) {
    case ViewKind::Thread: return "Antworten werden geladen" + dots;
    case ViewKind::Profile: return "Profil wird geladen" + dots;
    case ViewKind::Community: return "Community wird geladen" + dots;
    case ViewKind::Notifications: return "Mitteilungen werden geladen" + dots;
    case ViewKind::Bookmarks: return "Gespeichertes wird geladen" + dots;
    case ViewKind::Search:
    case ViewKind::Tag: {
        // Which networks have not answered yet?
        std::vector<int> open;
        if (v.box) {
            auto it = v.box->tabs.find(v.box->key());
            if (it != v.box->tabs.end())
                for (const Pager& p : it->second.pagers)
                    if (p.loading) open.push_back(p.source);
        } else {
            for (const Pager& p : v.pagers)
                if (p.loading) open.push_back(p.source);
        }
        std::string where = networks(open);
        return (where.empty() ? "Suche l\xC3\xA4uft" : "Suche auf " + where) + dots;
    }
    default: return "Wird geladen" + dots;
    }
}

// "Mastodon, Bluesky"
std::string App::networks(const std::vector<int>& sources) const {
    std::string s;
    std::set<Platform> seen;
    for (int i : sources) {
        if (i < 0 || i >= static_cast<int>(sources_.size())) continue;
        Platform p = sources_[static_cast<size_t>(i)].src->platform();
        if (seen.insert(p).second) s += (s.empty() ? "" : ", ") + std::string(platformName(p));
    }
    return s;
}

// One line for the feed while posts are visible but more are on their way.
std::string App::feedProgress() const {
    std::vector<int> open;
    bool late = false;
    for (size_t i = 0; i < sources_.size(); ++i) {
        const SourceState& s = sources_[i];
        if (!s.loading || !filterMatchesSource(static_cast<int>(i))) continue;
        open.push_back(static_cast<int>(i));
        late |= s.loadingSince && nowMs_ - s.loadingSince > 1200;
        if (ranged() && i < deep_.size() && deep_[i].pages > 0 && !s.src->ranked())
            return std::string(platformName(s.src->platform())) + ": " + std::to_string(deep_[i].seen) + " gepr\xC3\xBC" "ft, bis " + shortDate(deep_[i].oldest);
    }
    if (open.empty()) return "";
    const bool atEnd = lastVisible_ >= static_cast<int>(feed_.items.size()) - 3;
    if (!late && !atEnd) return ""; // short loads need no notice
    return (atEnd && !initialPhase_ ? "\xC3\x84ltere Beitr\xC3\xA4ge von " : "Noch unterwegs: ") + networks(open) + " \xE2\x80\xA6";
}

void App::drawPill(const std::string& s) {
    if (s.empty()) return;
    const int size = S(13), dot = S(8);
    const float tw = std::min<float>(text_->measure(s, size, FontStyle::Regular), W - S(80));
    SDL_Rect r{static_cast<int>((W - tw) / 2) - S(23), H - BOT - S(touch ? 44 : 34), static_cast<int>(tw) + S(46), S(28)};
    shapes_->roundRect(r, S(14), {52, 52, 68, 240});
    shapes_->roundRect({r.x + S(12), r.y + (r.h - dot) / 2, dot, dot}, dot / 2, blend({52, 52, 68, 255}, kAccent, 0.25f + 0.75f * wave(0)));
    text_->drawClipped(s, r.x + S(28), r.y + (r.h - text_->lineHeight(size)) / 2, tw + S(6), size, FontStyle::Regular, kText);
}
