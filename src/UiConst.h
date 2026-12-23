// Layout constants, colours and small helpers shared by the UI files.
#pragma once

#include "Model.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace ui {

// The same program runs on 640x480 handhelds (buttons) and on phones (touch,
// any size). All sizes in the UI code are layout units; S() turns them into
// pixels. On the handheld one unit is one pixel.
inline bool touch = false;
inline float scale = 1;
inline int S(double v) { return static_cast<int>(std::lround(v * scale)); }

inline int W = 640, H = 480;
inline int TOP = 26, BOT = 22;
inline int LIST_TOP = TOP + 6, LIST_BOTTOM = H - BOT - 6;
inline int GAP = 6;
inline int CARD_X = 6, CARD_W = W - 12;
inline int DEPTH_INDENT = 14;
inline constexpr int MAX_DEPTH = 6;
inline int SAFE_TOP = 0, SAFE_BOTTOM = 0; // status bar / gesture bar (phones)

inline void setTouchLayout(int w, int h, float density, bool navBar) {
    W = w;
    H = h;
    scale = density;
    TOP = SAFE_TOP + S(52);
    BOT = navBar ? SAFE_BOTTOM + S(56) : SAFE_BOTTOM;
    GAP = S(8);
    CARD_W = std::min(W - S(12), S(680)); // tablets / landscape: a centred column
    CARD_X = (W - CARD_W) / 2;
    LIST_TOP = TOP + S(8);
    LIST_BOTTOM = H - BOT - S(8);
    DEPTH_INDENT = S(12);
}

inline const SDL_Color kBg{14, 14, 18, 255};
inline const SDL_Color kCard{28, 28, 36, 255};
inline const SDL_Color kCardSel{40, 40, 54, 255};
inline const SDL_Color kQuoteBg{22, 22, 30, 255};
inline const SDL_Color kText{232, 232, 238, 255};
inline const SDL_Color kDim{148, 148, 162, 255};
inline const SDL_Color kFaint{90, 90, 104, 255};
inline const SDL_Color kAccent{125, 175, 255, 255};
inline const SDL_Color kWarn{240, 190, 90, 255};
inline const SDL_Color kError{240, 100, 100, 255};

inline SDL_Color platformColor(Platform p) {
    switch (p) {
    case Platform::Mastodon: return {124, 120, 255, 255};
    case Platform::Bluesky: return {32, 139, 254, 255};
    case Platform::Lemmy: return {0, 188, 140, 255};
    case Platform::Pixelfed: return {236, 72, 153, 255};
    }
    return kAccent;
}

inline const char* kFilterNames[] = {"Alle", "Mastodon", "Bluesky", "Lemmy", "Pixelfed"};

inline std::string fmtCount(int n) {
    if (n >= 10000) return std::to_string(n / 1000) + "k";
    if (n >= 1000) {
        char b[16];
        std::snprintf(b, sizeof b, "%.1fk", n / 1000.0);
        std::string s = b;
        size_t dot = s.find('.');
        if (dot != std::string::npos) s[dot] = ',';
        return s;
    }
    return std::to_string(n);
}

inline std::string domainOf(const std::string& url) {
    size_t p = url.find("://");
    size_t s = p == std::string::npos ? 0 : p + 3;
    size_t e = url.find('/', s);
    std::string d = url.substr(s, e == std::string::npos ? std::string::npos : e - s);
    if (d.compare(0, 4, "www.") == 0) d.erase(0, 4);
    return d;
}

inline bool hasImages(const Post& p) { return !p.media.empty() || (p.quote && !p.quote->media.empty()); }

} // namespace ui
