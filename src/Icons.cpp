#include "Icons.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {
// 24x24 grid, stroke width 2, round ends.
struct Seg {
    float x0, y0, x1, y1;
};
struct Arc { // circle outline from a0 to a1 degrees (clockwise, 0 = right)
    float x, y, r, a0, a1;
};
struct Glyph {
    std::vector<Seg> segs;
    std::vector<Arc> arcs;
    std::vector<std::vector<SDL_FPoint>> fills; // filled polygons
    std::vector<Arc> dots;                      // filled circles
    float stroke = 2;
};

std::vector<SDL_FPoint> heart() {
    std::vector<SDL_FPoint> p;
    for (int i = 0; i < 60; ++i) {
        float t = static_cast<float>(i) / 60 * 6.2831853f;
        float x = 16 * std::pow(std::sin(t), 3.0f);
        float y = 13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t);
        p.push_back({12 + x * 0.56f, 11.4f - y * 0.56f});
    }
    return p;
}
void outline(Glyph& g, const std::vector<SDL_FPoint>& p) {
    for (size_t i = 0; i < p.size(); ++i) {
        const SDL_FPoint& a = p[i];
        const SDL_FPoint& b = p[(i + 1) % p.size()];
        g.segs.push_back({a.x, a.y, b.x, b.y});
    }
}

Glyph make(Icon i) {
    Glyph g;
    switch (i) {
    case Icon::Home:
        g.segs = {{3, 11, 12, 3.5f}, {12, 3.5f, 21, 11}, {5.5f, 9.5f, 5.5f, 20}, {18.5f, 9.5f, 18.5f, 20}, {5.5f, 20, 18.5f, 20},
                  {10, 20, 10, 14.5f}, {14, 20, 14, 14.5f}, {10, 14.5f, 14, 14.5f}};
        break;
    case Icon::Search:
        g.arcs = {{10.5f, 10.5f, 6.5f, 0, 360}};
        g.segs = {{15.4f, 15.4f, 20.5f, 20.5f}};
        break;
    case Icon::Edit:
        g.segs = {{4, 20, 5, 15.5f}, {5, 15.5f, 16.5f, 4}, {16.5f, 4, 20, 7.5f}, {20, 7.5f, 8.5f, 19}, {8.5f, 19, 4, 20}, {14, 6.5f, 17.5f, 10}};
        break;
    case Icon::Bell:
        g.arcs = {{12, 9.5f, 6, 180, 360}, {12, 19.3f, 2, 20, 160}};
        g.segs = {{6, 9.5f, 6, 13}, {18, 9.5f, 18, 13}, {6, 13, 4, 17}, {18, 13, 20, 17}, {4, 17, 20, 17}};
        break;
    case Icon::Menu: g.segs = {{4, 7, 20, 7}, {4, 12, 20, 12}, {4, 17, 20, 17}}; break;
    case Icon::Back: g.segs = {{4.5f, 12, 20, 12}, {4.5f, 12, 11, 5.5f}, {4.5f, 12, 11, 18.5f}}; break;
    case Icon::Close: g.segs = {{6, 6, 18, 18}, {18, 6, 6, 18}}; break;
    case Icon::Reply:
        g.segs = {{4, 10.5f, 9.5f, 5}, {4, 10.5f, 9.5f, 16}, {4, 10.5f, 14, 10.5f}};
        g.arcs = {{14, 16.5f, 6, 270, 360}};
        g.segs.push_back({20, 16.5f, 20, 18.5f});
        break;
    case Icon::Boost:
        g.segs = {{6.5f, 18, 6.5f, 6.5f}, {6.5f, 6.5f, 3, 10}, {6.5f, 6.5f, 10, 10}, {6.5f, 18, 14, 18},
                  {17.5f, 6, 17.5f, 17.5f}, {17.5f, 17.5f, 14, 14}, {17.5f, 17.5f, 21, 14}, {17.5f, 6, 10, 6}};
        // two arrows; the short bars stop before the other arrow
        g.segs[3] = {6.5f, 18, 12, 18};
        g.segs[7] = {17.5f, 6, 12, 6};
        break;
    case Icon::Heart: outline(g, heart()); break;
    case Icon::HeartFull: g.fills = {heart()}; outline(g, heart()); break;
    case Icon::Up: g.segs = {{12, 5, 12, 19.5f}, {12, 5, 5.5f, 11.5f}, {12, 5, 18.5f, 11.5f}}; break;
    case Icon::Down: g.segs = {{12, 19, 12, 4.5f}, {12, 19, 5.5f, 12.5f}, {12, 19, 18.5f, 12.5f}}; break;
    case Icon::Bookmark:
    case Icon::BookmarkFull: {
        std::vector<SDL_FPoint> p = {{6, 4}, {18, 4}, {18, 20.5f}, {12, 15.5f}, {6, 20.5f}};
        outline(g, p);
        if (i == Icon::BookmarkFull) g.fills = {{{6, 4}, {18, 4}, {18, 20.5f}, {12, 15.5f}}, {{6, 4}, {12, 15.5f}, {6, 20.5f}}};
        break;
    }
    case Icon::Share:
        g.segs = {{8, 11, 15.5f, 6.8f}, {8, 13, 15.5f, 17.2f}};
        g.dots = {{6, 12, 3, 0, 0}, {17.5f, 5.7f, 3, 0, 0}, {17.5f, 18.3f, 3, 0, 0}};
        break;
    case Icon::More: g.dots = {{5.5f, 12, 1.9f, 0, 0}, {12, 12, 1.9f, 0, 0}, {18.5f, 12, 1.9f, 0, 0}}; break;
    case Icon::Play: g.fills = {{{8, 5}, {19, 12}, {8, 19}}}; outline(g, g.fills[0]); break;
    case Icon::Refresh:
        g.arcs = {{12, 12, 7.6f, 302, 590}};
        g.segs = {{15.9f, 5.4f, 16.2f, 1.6f}, {15.9f, 5.4f, 19.4f, 6.6f}};
        break;
    case Icon::User:
        g.arcs = {{12, 8, 4, 0, 360}, {12, 21, 8, 190, 350}};
        break;
    case Icon::Users:
        g.arcs = {{9, 8.5f, 3.5f, 0, 360}, {9, 20.5f, 7, 190, 350}, {16, 8.5f, 3.3f, 270, 450}, {16.5f, 20.5f, 6.5f, 285, 350}};
        break;
    case Icon::Settings:
        g.segs = {{4, 7, 13, 7}, {18, 7, 20, 7}, {4, 17, 6, 17}, {11, 17, 20, 17}};
        g.arcs = {{15.5f, 7, 2.5f, 0, 360}, {8.5f, 17, 2.5f, 0, 360}};
        break;
    case Icon::Plus: g.segs = {{12, 5, 12, 19}, {5, 12, 19, 12}}; break;
    case Icon::Check: g.segs = {{4.5f, 12.5f, 10, 18}, {10, 18, 20, 6.5f}}; break;
    case Icon::Trash:
        g.segs = {{4, 6.5f, 20, 6.5f}, {9, 6.5f, 9.5f, 3.5f}, {15, 6.5f, 14.5f, 3.5f}, {9.5f, 3.5f, 14.5f, 3.5f}, {6, 6.5f, 7, 20.5f},
                  {18, 6.5f, 17, 20.5f}, {7, 20.5f, 17, 20.5f}, {10, 10.5f, 10.3f, 16.5f}, {14, 10.5f, 13.7f, 16.5f}};
        break;
    case Icon::Lock:
        g.segs = {{5.5f, 11, 18.5f, 11}, {5.5f, 20, 18.5f, 20}, {5.5f, 11, 5.5f, 20}, {18.5f, 11, 18.5f, 20}, {8, 11, 8, 8}, {16, 11, 16, 8}};
        g.arcs = {{12, 8, 4, 180, 360}};
        break;
    case Icon::Globe:
        g.arcs = {{12, 12, 8.5f, 0, 360}, {20, 12, 11.6f, 133, 227}, {4, 12, 11.6f, 313, 407}};
        g.segs = {{3.5f, 12, 20.5f, 12}};
        break;
    case Icon::Info:
        g.arcs = {{12, 12, 8.5f, 0, 360}};
        g.segs = {{12, 11.5f, 12, 16}};
        g.dots = {{12, 8, 1.3f, 0, 0}};
        break;
    case Icon::Link:
        g.segs = {{9, 15, 15, 9}, {11, 7.5f, 13.5f, 5}, {13, 16.5f, 10.5f, 19}, {7.5f, 11, 5, 13.5f}, {16.5f, 13, 19, 10.5f}};
        g.arcs = {{16.2f, 7.8f, 3.9f, 225, 405}, {7.8f, 16.2f, 3.9f, 45, 225}};
        break;
    case Icon::Save: g.segs = {{12, 4, 12, 15}, {12, 15, 7, 10}, {12, 15, 17, 10}, {4.5f, 16, 4.5f, 20}, {19.5f, 16, 19.5f, 20}, {4.5f, 20, 19.5f, 20}}; break;
    case Icon::Exit: g.segs = {{13, 4, 5, 4}, {5, 4, 5, 20}, {5, 20, 13, 20}, {10, 12, 20, 12}, {20, 12, 16, 8}, {20, 12, 16, 16}}; break;
    case Icon::Star: {
        std::vector<SDL_FPoint> p;
        for (int k = 0; k < 10; ++k) {
            float a = -1.5708f + k * 0.628318f, r = k % 2 ? 4.2f : 9.2f;
            p.push_back({12 + std::cos(a) * r, 12.6f + std::sin(a) * r});
        }
        outline(g, p);
        break;
    }
    case Icon::Sort:
        g.segs = {{4, 7, 20, 7}, {7, 12, 17, 12}, {10, 17, 14, 17}};
        break;
    case Icon::Chat:
        g.segs = {{7, 5, 17, 5}, {4, 8, 4, 13}, {20, 8, 20, 13}, {17, 16, 12, 16}, {12, 16, 7.5f, 20}, {7.5f, 20, 7.5f, 16}};
        g.arcs = {{7, 8, 3, 180, 270}, {17, 8, 3, 270, 360}, {17, 13, 3, 0, 90}, {7, 13, 3, 95, 180}};
        break;
    }
    return g;
}

float distSeg(float px, float py, const Seg& s) {
    float dx = s.x1 - s.x0, dy = s.y1 - s.y0;
    float l = dx * dx + dy * dy;
    float t = l > 0 ? std::clamp(((px - s.x0) * dx + (py - s.y0) * dy) / l, 0.0f, 1.0f) : 0;
    return std::hypot(px - (s.x0 + t * dx), py - (s.y0 + t * dy));
}
float distArc(float px, float py, const Arc& a) {
    float ang = std::atan2(py - a.y, px - a.x) * 57.29578f;
    float span = a.a1 - a.a0;
    float rel = std::fmod(ang - a.a0 + 1440.0f, 360.0f);
    if (span >= 360 || rel <= span) return std::fabs(std::hypot(px - a.x, py - a.y) - a.r);
    auto end = [&](float d) {
        float t = d / 57.29578f;
        return std::hypot(px - (a.x + std::cos(t) * a.r), py - (a.y + std::sin(t) * a.r));
    };
    return std::min(end(a.a0), end(a.a1));
}
bool inside(float x, float y, const std::vector<SDL_FPoint>& p) {
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

SDL_Texture* upload(SDL_Renderer* r, const std::vector<uint8_t>& px, int w, int h) {
    SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, px.data(), w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}
} // namespace

void Shapes::reset() {
    for (auto& t : tex_)
        if (t.second) SDL_DestroyTexture(t.second);
    tex_.clear();
}

void Shapes::icon(Icon i, int x, int y, int size, SDL_Color c) {
    if (size <= 0) return;
    auto key = std::make_pair(1000 + static_cast<int>(i), size);
    auto it = tex_.find(key);
    if (it == tex_.end()) {
        Glyph g = make(i);
        std::vector<uint8_t> px(static_cast<size_t>(size) * size * 4, 255);
        float s = 24.0f / size;
        for (int py = 0; py < size; ++py)
            for (int pxl = 0; pxl < size; ++pxl) {
                float ux = (pxl + 0.5f) * s, uy = (py + 0.5f) * s;
                float d = 99;
                for (const Seg& sg : g.segs) d = std::min(d, distSeg(ux, uy, sg) - g.stroke / 2);
                for (const Arc& a : g.arcs) d = std::min(d, distArc(ux, uy, a) - g.stroke / 2);
                for (const Arc& a : g.dots) d = std::min(d, std::hypot(ux - a.x, uy - a.y) - a.r);
                for (const auto& f : g.fills)
                    if (inside(ux, uy, f)) d = -1;
                float a = std::clamp(0.5f - d / s, 0.0f, 1.0f);
                px[(static_cast<size_t>(py) * size + pxl) * 4 + 3] = static_cast<uint8_t>(a * 255 + 0.5f);
            }
        it = tex_.emplace(key, upload(r_, px, size, size)).first;
    }
    if (!it->second) return;
    SDL_SetTextureColorMod(it->second, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(it->second, c.a);
    SDL_Rect dst{x, y, size, size};
    SDL_RenderCopy(r_, it->second, nullptr, &dst);
}

SDL_Texture* Shapes::disc(int radius, bool inverse) {
    auto key = std::make_pair(inverse ? 1 : 0, radius);
    auto it = tex_.find(key);
    if (it != tex_.end()) return it->second;
    int n = radius * 2;
    std::vector<uint8_t> px(static_cast<size_t>(n) * n * 4, 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            float d = std::hypot(x + 0.5f - radius, y + 0.5f - radius) - radius;
            float a = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (inverse) a = 1 - a;
            px[(static_cast<size_t>(y) * n + x) * 4 + 3] = static_cast<uint8_t>(a * 255 + 0.5f);
        }
    return tex_[key] = upload(r_, px, n, n);
}

bool Shapes::circleImage(SDL_Texture* t, const SDL_Rect& src, int texW, int texH, const SDL_Rect& dst) {
    // Only on phones/PCs: older handheld firmwares may lack SDL_RenderGeometry.
#if SDL_VERSION_ATLEAST(2, 0, 18) && (defined(__ANDROID__) || defined(__x86_64__))
    constexpr int kN = 96;
    std::vector<SDL_Vertex> v(kN + 1);
    std::vector<int> idx;
    auto set = [&](SDL_Vertex& p, float ux, float uy) { // 0..1 inside the square
        p.position = {dst.x + ux * dst.w, dst.y + uy * dst.h};
        p.color = {255, 255, 255, 255};
        p.tex_coord = {(src.x + ux * src.w) / texW, (src.y + uy * src.h) / texH};
    };
    set(v[0], 0.5f, 0.5f);
    for (int i = 0; i < kN; ++i) {
        float a = static_cast<float>(i) / kN * 6.2831853f;
        set(v[static_cast<size_t>(i) + 1], 0.5f + std::cos(a) * 0.5f, 0.5f + std::sin(a) * 0.5f);
        idx.insert(idx.end(), {0, i + 1, (i + 1) % kN + 1});
    }
    return SDL_RenderGeometry(r_, t, v.data(), kN + 1, idx.data(), static_cast<int>(idx.size())) == 0;
#else
    (void)t, (void)src, (void)texW, (void)texH, (void)dst;
    return false;
#endif
}

void Shapes::maskCorners(const SDL_Rect& r, int radius, SDL_Color c) {
    radius = std::min(radius, std::min(r.w, r.h) / 2);
    if (radius <= 0) return;
    SDL_Texture* t = disc(radius, true);
    if (!t) return;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    int R = radius;
    const SDL_Rect src[4] = {{0, 0, R, R}, {R, 0, R, R}, {0, R, R, R}, {R, R, R, R}};
    const SDL_Rect dst[4] = {{r.x, r.y, R, R}, {r.x + r.w - R, r.y, R, R}, {r.x, r.y + r.h - R, R, R}, {r.x + r.w - R, r.y + r.h - R, R, R}};
    for (int i = 0; i < 4; ++i) SDL_RenderCopy(r_, t, &src[i], &dst[i]);
}

void Shapes::roundRect(const SDL_Rect& r, int radius, SDL_Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    int R = std::min(radius, std::min(r.w, r.h) / 2);
    SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
    if (R <= 0) {
        SDL_RenderFillRect(r_, &r);
        return;
    }
    const SDL_Rect parts[3] = {{r.x, r.y + R, r.w, r.h - 2 * R}, {r.x + R, r.y, r.w - 2 * R, R}, {r.x + R, r.y + r.h - R, r.w - 2 * R, R}};
    for (const SDL_Rect& p : parts)
        if (p.w > 0 && p.h > 0) SDL_RenderFillRect(r_, &p);
    SDL_Texture* t = disc(R, false);
    if (!t) return;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    const SDL_Rect src[4] = {{0, 0, R, R}, {R, 0, R, R}, {0, R, R, R}, {R, R, R, R}};
    const SDL_Rect dst[4] = {{r.x, r.y, R, R}, {r.x + r.w - R, r.y, R, R}, {r.x, r.y + r.h - R, R, R}, {r.x + r.w - R, r.y + r.h - R, R, R}};
    for (int i = 0; i < 4; ++i) SDL_RenderCopy(r_, t, &src[i], &dst[i]);
}

void Shapes::roundOutline(const SDL_Rect& r, int radius, SDL_Color c, SDL_Color in) {
    roundRect(r, radius, c);
    int b = std::max(1, radius / 10);
    roundRect({r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b}, radius - b, in);
}
