#include "Text.h"

#include "ImageUtil.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace {
bool readFile(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !out.empty();
}
bool fileExists(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return static_cast<bool>(f);
}
} // namespace

uint32_t nextCodepoint(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp;
    int extra;
    if (c < 0x80) { cp = c; extra = 0; }
    else if ((c >> 5) == 6) { cp = c & 0x1F; extra = 1; }
    else if ((c >> 4) == 14) { cp = c & 0x0F; extra = 2; }
    else if ((c >> 3) == 30) { cp = c & 0x07; extra = 3; }
    else { ++i; return 0xFFFD; }
    ++i;
    for (int k = 0; k < extra; ++k) {
        if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        ++i;
    }
    return cp;
}

// ------------------------------------------------------------ OutlineFont

OutlineFont::OutlineFont() : info_(std::make_unique<stbtt_fontinfo>()) {}
OutlineFont::~OutlineFont() = default;

bool OutlineFont::load(const std::string& path) {
    if (!readFile(path, data_)) return false;
    int offset = stbtt_GetFontOffsetForIndex(data_.data(), 0);
    if (offset < 0 || !stbtt_InitFont(info_.get(), data_.data(), offset)) {
        data_.clear();
        return false;
    }
    int a = 0, d = 0, g = 0;
    stbtt_GetFontVMetrics(info_.get(), &a, &d, &g);
    if (a - d > 0) ascent_ = static_cast<float>(a) / static_cast<float>(a - d);
    return true;
}

int OutlineFont::glyphIndex(uint32_t cp) const {
    return data_.empty() ? 0 : stbtt_FindGlyphIndex(info_.get(), static_cast<int>(cp));
}

// -------------------------------------------------------------- EmojiFont

uint32_t EmojiFont::u32(size_t o) const {
    if (o + 4 > data_.size()) return 0;
    return (static_cast<uint32_t>(data_[o]) << 24) | (static_cast<uint32_t>(data_[o + 1]) << 16) |
           (static_cast<uint32_t>(data_[o + 2]) << 8) | data_[o + 3];
}
uint16_t EmojiFont::u16(size_t o) const {
    if (o + 2 > data_.size()) return 0;
    return static_cast<uint16_t>((data_[o] << 8) | data_[o + 1]);
}

bool EmojiFont::load(const std::string& path) {
    if (!readFile(path, data_)) return false;
    uint16_t numTables = u16(4);
    size_t cmap = 0, gsub = 0;
    for (uint16_t t = 0; t < numTables; ++t) {
        size_t rec = 12 + t * 16;
        std::string tag(reinterpret_cast<const char*>(&data_[rec]), 4);
        uint32_t off = u32(rec + 8);
        if (tag == "cmap") cmap = off;
        else if (tag == "CBLC") cblc_ = off;
        else if (tag == "CBDT") cbdt_ = off;
        else if (tag == "GSUB") gsub = off;
    }
    if (!cmap || !cblc_ || !cbdt_) {
        data_.clear();
        return false;
    }
    uint16_t n = u16(cmap + 2);
    for (uint16_t k = 0; k < n; ++k) {
        size_t rec = cmap + 4 + k * 8;
        uint16_t pid = u16(rec), eid = u16(rec + 2);
        size_t sub = cmap + u32(rec + 4);
        uint16_t fmt = u16(sub);
        if (fmt == 12 && (pid == 3 || pid == 0)) cmap12_ = sub;
        if (fmt == 4 && ((pid == 3 && eid == 1) || pid == 0)) cmap4_ = sub;
    }
    // Largest strike.
    uint32_t numSizes = u32(cblc_ + 4);
    int best = -1;
    for (uint32_t s = 0; s < numSizes; ++s) {
        size_t rec = cblc_ + 8 + s * 48;
        int ppem = data_[rec + 45];
        if (ppem > best) {
            best = ppem;
            strike_ = rec;
        }
    }
    if (best < 0 || (!cmap12_ && !cmap4_)) {
        data_.clear();
        return false;
    }
    if (gsub) loadGsub(gsub);
    return true;
}

void EmojiFont::loadGsub(size_t gsub) {
    size_t lookupList = gsub + u16(gsub + 8);
    uint16_t lookups = u16(lookupList);
    auto coverageIndex = [&](size_t cov, std::vector<std::pair<uint16_t, uint16_t>>& out) {
        // (glyph, coverage index) pairs
        uint16_t fmt = u16(cov);
        if (fmt == 1) {
            uint16_t n = u16(cov + 2);
            for (uint16_t k = 0; k < n; ++k) out.push_back({u16(cov + 4 + k * 2), k});
        } else if (fmt == 2) {
            uint16_t n = u16(cov + 2);
            for (uint16_t k = 0; k < n; ++k) {
                size_t r = cov + 4 + k * 6;
                uint16_t start = u16(r), end = u16(r + 2), idx = u16(r + 4);
                for (uint32_t g = start; g <= end; ++g) out.push_back({static_cast<uint16_t>(g), static_cast<uint16_t>(idx + g - start)});
            }
        }
    };
    auto ligSubst = [&](size_t st) {
        if (u16(st) != 1) return;
        std::vector<std::pair<uint16_t, uint16_t>> cov;
        coverageIndex(st + u16(st + 2), cov);
        uint16_t sets = u16(st + 4);
        for (const auto& [first, idx] : cov) {
            if (idx >= sets) continue;
            size_t set = st + u16(st + 6 + idx * 2);
            uint16_t n = u16(set);
            for (uint16_t k = 0; k < n; ++k) {
                size_t lig = set + u16(set + 2 + k * 2);
                Lig l;
                l.glyph = u16(lig);
                uint16_t comps = u16(lig + 2);
                for (uint16_t c = 1; c < comps; ++c) l.rest.push_back(u16(lig + 4 + (c - 1) * 2));
                ligs_[first].push_back(std::move(l));
                ++ligCount_;
            }
        }
    };
    for (uint16_t i = 0; i < lookups; ++i) {
        size_t lk = lookupList + u16(lookupList + 2 + i * 2);
        uint16_t type = u16(lk), subs = u16(lk + 4);
        for (uint16_t k = 0; k < subs; ++k) {
            size_t st = lk + u16(lk + 6 + k * 2);
            if (type == 4) ligSubst(st);
            else if (type == 7 && u16(st) == 1 && u16(st + 2) == 4) ligSubst(st + u32(st + 4));
        }
    }
    for (auto& kv : ligs_)
        std::stable_sort(kv.second.begin(), kv.second.end(),
                         [](const Lig& a, const Lig& b) { return a.rest.size() > b.rest.size(); });
}

int EmojiFont::ligature(const std::vector<uint16_t>& glyphs, size_t& used) const {
    used = 0;
    if (glyphs.size() < 2) return 0;
    auto it = ligs_.find(glyphs[0]);
    if (it == ligs_.end()) return 0;
    for (const Lig& l : it->second) {
        if (l.rest.size() + 1 > glyphs.size()) continue;
        bool match = true;
        for (size_t k = 0; k < l.rest.size() && match; ++k) match = glyphs[k + 1] == l.rest[k];
        if (match) {
            used = l.rest.size() + 1;
            return l.glyph;
        }
    }
    return 0;
}

int EmojiFont::glyphIndex(uint32_t cp) const {
    if (data_.empty()) return 0;
    if (cmap12_) {
        uint32_t groups = u32(cmap12_ + 12);
        size_t lo = 0, hi = groups;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            size_t g = cmap12_ + 16 + mid * 12;
            uint32_t start = u32(g), end = u32(g + 4);
            if (cp < start) hi = mid;
            else if (cp > end) lo = mid + 1;
            else return static_cast<int>(u32(g + 8) + (cp - start));
        }
        return 0;
    }
    if (cp > 0xFFFF) return 0;
    size_t t = cmap4_;
    uint16_t segX2 = u16(t + 6);
    size_t ends = t + 14, starts = ends + segX2 + 2, deltas = starts + segX2, ranges = deltas + segX2;
    for (uint16_t s = 0; s < segX2 / 2; ++s) {
        uint16_t end = u16(ends + s * 2);
        if (cp > end) continue;
        uint16_t start = u16(starts + s * 2);
        if (cp < start) return 0;
        uint16_t delta = u16(deltas + s * 2), range = u16(ranges + s * 2);
        if (range == 0) return static_cast<uint16_t>(cp + delta);
        size_t addr = ranges + s * 2 + range + (cp - start) * 2;
        uint16_t g = u16(addr);
        return g ? static_cast<uint16_t>(g + delta) : 0;
    }
    return 0;
}

bool EmojiFont::glyphPng(int glyph, const unsigned char*& png, size_t& len) const {
    if (data_.empty() || glyph <= 0) return false;
    size_t arr = cblc_ + u32(strike_);
    uint32_t count = u32(strike_ + 8);
    for (uint32_t k = 0; k < count; ++k) {
        size_t e = arr + k * 8;
        uint16_t first = u16(e), last = u16(e + 2);
        if (glyph < first || glyph > last) continue;
        size_t sub = arr + u32(e + 4);
        uint16_t indexFormat = u16(sub), imageFormat = u16(sub + 2);
        uint32_t imageData = u32(sub + 4);
        uint32_t off = 0, next = 0;
        bool found = false;
        if (indexFormat == 1) {
            off = u32(sub + 8 + (glyph - first) * 4);
            next = u32(sub + 8 + (glyph - first + 1) * 4);
            found = true;
        } else if (indexFormat == 3) {
            off = u16(sub + 8 + (glyph - first) * 2);
            next = u16(sub + 8 + (glyph - first + 1) * 2);
            found = true;
        } else if (indexFormat == 2) {
            uint32_t size = u32(sub + 8);
            off = (glyph - first) * size;
            next = off + size;
            found = true;
        } else if (indexFormat == 4) {
            uint32_t n = u32(sub + 8);
            for (uint32_t g = 0; g < n; ++g) {
                size_t p = sub + 12 + g * 4;
                if (u16(p) == glyph) {
                    off = u16(p + 2);
                    next = u16(p + 6);
                    found = true;
                    break;
                }
            }
        } else if (indexFormat == 5) {
            uint32_t size = u32(sub + 8);
            uint32_t n = u32(sub + 20);
            for (uint32_t g = 0; g < n; ++g) {
                if (u16(sub + 24 + g * 2) == glyph) {
                    off = g * size;
                    next = off + size;
                    found = true;
                    break;
                }
            }
        }
        if (!found || next <= off) return false;
        size_t p = cbdt_ + imageData + off;
        size_t header = imageFormat == 17 ? 5 : imageFormat == 18 ? 8 : imageFormat == 19 ? 0 : SIZE_MAX;
        if (header == SIZE_MAX) return false;
        uint32_t dataLen = u32(p + header);
        size_t start = p + header + 4;
        if (start + dataLen > data_.size()) return false;
        png = &data_[start];
        len = dataLen;
        return true;
    }
    return false;
}

// ----------------------------------------------------------- TextRenderer

TextRenderer::~TextRenderer() {
    for (SDL_Texture* t : pages_) SDL_DestroyTexture(t);
}

bool TextRenderer::loadFonts(const std::string& dir, std::string& error) {
    auto load = [&](const std::string& name) -> std::shared_ptr<OutlineFont> {
        auto f = std::make_shared<OutlineFont>();
        if (f->load(dir + "/" + name)) return f;
        return nullptr;
    };
    auto regular = load("DejaVuSans.ttf");
    if (!regular) {
        error = "Schrift fehlt: " + dir + "/DejaVuSans.ttf";
        return false;
    }
    auto bold = load("DejaVuSans-Bold.ttf");
    auto italic = load("DejaVuSans-Oblique.ttf");
    auto mono = load("DejaVuSansMono.ttf");
    std::shared_ptr<OutlineFont> cjk;
    for (const char* n : {"cjk.ttc", "cjk.ttf", "cjk.otf", "wqy-zenhei.ttc"}) {
        if (fileExists(dir + "/" + n)) {
            cjk = load(n);
            if (cjk) break;
        }
    }
    // Optional interface font (Android): used first, DejaVu fills the gaps.
    auto optional = [&](const char* n) -> std::shared_ptr<OutlineFont> {
        return fileExists(dir + "/" + n) ? load(n) : nullptr;
    };
    std::shared_ptr<OutlineFont> uiFonts[] = {optional("ui-regular.otf"), optional("ui-bold.otf"), optional("ui-italic.otf"), nullptr};
    auto chain = [&](FontStyle s, std::shared_ptr<OutlineFont> first) {
        auto& c = chains_[static_cast<int>(s)];
        if (uiFonts[static_cast<int>(s)]) c.push_back(uiFonts[static_cast<int>(s)]);
        if (first) c.push_back(first);
        if (first != regular) c.push_back(regular);
        if (cjk) c.push_back(cjk);
    };
    chain(FontStyle::Regular, regular);
    chain(FontStyle::Bold, bold ? bold : regular);
    chain(FontStyle::Italic, italic ? italic : regular);
    chain(FontStyle::Mono, mono ? mono : regular);
    for (const char* n : {"emoji.ttf", "NotoColorEmoji.ttf"})
        if (emoji_.load(dir + "/" + n)) break;
    return true;
}

void TextRenderer::reset() {
    for (SDL_Texture* t : pages_) SDL_DestroyTexture(t);
    pages_.clear();
    glyphs_.clear();
    shelfX_ = shelfY_ = shelfH_ = 0;
}

int TextRenderer::ascent(int size) const {
    const auto& c = chains_[0];
    float r = c.empty() ? 0.8f : c.front()->ascentRatio();
    return static_cast<int>(std::lround(size * r));
}

bool TextRenderer::place(int w, int h, int& page, SDL_Rect& rect) {
    if (w > kPage || h > kPage) return false;
    if (pages_.empty() || shelfX_ + w > kPage) {
        shelfX_ = 0;
        shelfY_ += shelfH_ + 1;
        shelfH_ = 0;
    }
    if (pages_.empty() || shelfY_ + h > kPage) {
        SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, kPage, kPage);
        if (!t) return false;
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        std::vector<uint8_t> clear(static_cast<size_t>(kPage) * kPage * 4, 0);
        SDL_UpdateTexture(t, nullptr, clear.data(), kPage * 4);
        pages_.push_back(t);
        shelfX_ = shelfY_ = shelfH_ = 0;
    }
    page = static_cast<int>(pages_.size()) - 1;
    rect = {shelfX_, shelfY_, w, h};
    shelfX_ += w + 1;
    shelfH_ = std::max(shelfH_, h);
    return true;
}

namespace {
constexpr uint8_t kEmojiStyle = 7; // style id for "emoji presentation"
bool isEmojiRange(uint32_t cp) {
    return (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) || cp == 0x2B50 ||
           cp == 0x2B55 || (cp >= 0x2190 && cp <= 0x21FF) || cp == 0x203C || cp == 0x2049 ||
           (cp >= 0x2300 && cp <= 0x23FF) || (cp >= 0x2B05 && cp <= 0x2B07) || cp == 0x2122;
}

constexpr uint32_t kLigBase = 0x110000; // pseudo code points: emoji glyph ids

bool isModifier(uint32_t cp) { return cp >= 0x1F3FB && cp <= 0x1F3FF; }
bool isTag(uint32_t cp) { return cp >= 0xE0020 && cp <= 0xE007F; }
bool isRegional(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }

// Walks the text and calls fn(cp, preferEmoji) per visible item. Emoji
// sequences (ZWJ, skin tones, flags, keycaps, tag flags) become one ligature
// glyph of the emoji font, passed as kLigBase + glyph id. Without a matching
// ligature the first emoji is shown and the rest of the sequence dropped;
// flags without a ligature become two letters.
template <typename F>
void clusters(const std::string& s, const EmojiFont& emoji, F fn) {
    // Fast path: no code point >= U+2000 (lead byte < 0xE2) -> no emoji sequences.
    bool plain = true;
    for (unsigned char c : s)
        if (c >= 0xE2) {
            plain = false;
            break;
        }
    size_t i = 0;
    if (plain) {
        while (i < s.size()) fn(nextCodepoint(s, i), false);
        return;
    }
    std::vector<uint32_t> cps;
    while (i < s.size()) cps.push_back(nextCodepoint(s, i));
    size_t k = 0;
    while (k < cps.size()) {
        uint32_t cp = cps[k];
        if (cp == 0xFE0F || cp == 0xFE0E || cp == 0x200D || isModifier(cp) || cp == 0x20E3 || isTag(cp)) {
            ++k; // stray joiners / selectors
            continue;
        }
        // Collect the sequence starting here (without FE0F, not in the font's cmap).
        std::vector<uint32_t> seq{cp};
        bool emojiPres = false;
        size_t j = k + 1;
        while (j < cps.size()) {
            uint32_t n = cps[j];
            if (n == 0xFE0F) {
                emojiPres = true;
                ++j;
            } else if (n == 0xFE0E) {
                ++j;
            } else if (isModifier(n) || n == 0x20E3 || isTag(n)) {
                seq.push_back(n);
                ++j;
            } else if (n == 0x200D && j + 1 < cps.size()) {
                seq.push_back(n);
                seq.push_back(cps[j + 1]);
                j += 2;
            } else if (isRegional(cp) && seq.size() == 1 && isRegional(n)) {
                seq.push_back(n);
                ++j;
            } else {
                break;
            }
        }
        if (seq.size() > 1 && emoji.valid()) {
            std::vector<uint16_t> glyphs;
            bool all = true;
            for (uint32_t c : seq) {
                int g = emoji.glyphIndex(c);
                if (!g) all = false;
                glyphs.push_back(static_cast<uint16_t>(g));
            }
            size_t used = 0;
            int lig = all ? emoji.ligature(glyphs, used) : 0;
            if (lig && used == seq.size()) {
                fn(kLigBase + static_cast<uint32_t>(lig), true);
                k = j;
                continue;
            }
        }
        if (isRegional(cp)) {
            for (uint32_t c : seq)
                if (isRegional(c)) fn(static_cast<uint32_t>('A' + (c - 0x1F1E6)), false);
        } else {
            fn(cp, emojiPres);
        }
        k = j;
    }
}
} // namespace

const Glyph& TextRenderer::glyph(uint32_t cp, int size, FontStyle style) {
    uint8_t sid = static_cast<uint8_t>(style);
    GlyphKey key{cp, static_cast<uint16_t>(size), sid};
    auto it = glyphs_.find(key);
    if (it != glyphs_.end()) return it->second;
    Glyph g;

    bool tryEmojiFirst = sid == kEmojiStyle;
    if (sid == kEmojiStyle) style = FontStyle::Regular;
    auto& chain = chains_[static_cast<int>(style)];

    auto tryEmoji = [&]() -> bool {
        int gi = cp >= kLigBase ? static_cast<int>(cp - kLigBase) : emoji_.glyphIndex(cp);
        const unsigned char* png = nullptr;
        size_t len = 0;
        if (!gi || !emoji_.glyphPng(gi, png, len)) return false;
        std::string bytes(reinterpret_cast<const char*>(png), len);
        int target = std::max(8, size * 115 / 100);
        DecodedImage img = decodeImage(bytes, target * 2, target, 1 << 20);
        if (!img.ok()) return false;
        const Rgba& r = img.frames[0];
        int page;
        SDL_Rect rect;
        if (!place(r.w, r.h, page, rect)) return false;
        SDL_UpdateTexture(pages_[page], &rect, r.px.data(), r.w * 4);
        g.page = page;
        g.src = rect;
        g.xoff = 1;
        g.yoff = -ascent(size) - (r.h - size) / 2 + size / 10;
        g.advance = static_cast<float>(r.w + 2);
        g.color = true;
        return true;
    };

    bool done = false;
    if (tryEmojiFirst && emoji_.valid()) done = tryEmoji();
    if (!done) {
        const OutlineFont* font = nullptr;
        int gi = 0;
        for (const auto& f : chain) {
            gi = f->glyphIndex(cp);
            if (gi) {
                font = f.get();
                break;
            }
        }
        if (!font && emoji_.valid() && emoji_.glyphIndex(cp)) {
            done = tryEmoji();
        }
        if (!done) {
            if (!font) {
                font = chain.front().get();
                gi = font->glyphIndex(0xFFFD);
            }
            const stbtt_fontinfo* info = &font->info();
            float scale = stbtt_ScaleForPixelHeight(info, static_cast<float>(size));
            int adv = 0, lsb = 0;
            stbtt_GetGlyphHMetrics(info, gi, &adv, &lsb);
            g.advance = adv * scale;
            int x0, y0, x1, y1;
            stbtt_GetGlyphBitmapBox(info, gi, scale, scale, &x0, &y0, &x1, &y1);
            int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0) {
                std::vector<unsigned char> alpha(static_cast<size_t>(w) * h);
                stbtt_MakeGlyphBitmap(info, alpha.data(), w, h, w, scale, scale, gi);
                std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
                for (size_t p = 0; p < alpha.size(); ++p) {
                    rgba[p * 4 + 0] = rgba[p * 4 + 1] = rgba[p * 4 + 2] = 255;
                    rgba[p * 4 + 3] = alpha[p];
                }
                int page;
                SDL_Rect rect;
                if (place(w, h, page, rect)) {
                    SDL_UpdateTexture(pages_[page], &rect, rgba.data(), w * 4);
                    g.page = page;
                    g.src = rect;
                    g.xoff = x0;
                    // Fallback fonts: align on the primary font's baseline.
                    g.yoff = y0;
                }
            }
        }
    }
    return glyphs_.emplace(key, g).first->second;
}

float TextRenderer::advance(uint32_t cp, int size, FontStyle style) { return glyph(cp, size, style).advance; }

float TextRenderer::measure(const std::string& text, int size, FontStyle style) {
    float w = 0;
    clusters(text, emoji_, [&](uint32_t cp, bool emoji) {
        w += glyph(cp, size, emoji ? static_cast<FontStyle>(kEmojiStyle) : style).advance;
    });
    return w;
}

float TextRenderer::draw(const std::string& text, float x, float y, int size, FontStyle style, SDL_Color color) {
    float pen = x;
    int base = static_cast<int>(std::lround(y)) + ascent(size) + (lineHeight(size) - size) / 2;
    clusters(text, emoji_, [&](uint32_t cp, bool emoji) {
        const Glyph& g = glyph(cp, size, emoji ? static_cast<FontStyle>(kEmojiStyle) : style);
        if (g.page >= 0) {
            SDL_Texture* t = pages_[g.page];
            if (g.color) SDL_SetTextureColorMod(t, 255, 255, 255);
            else SDL_SetTextureColorMod(t, color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(t, color.a);
            SDL_Rect dst{static_cast<int>(std::lround(pen)) + g.xoff, base + g.yoff, g.src.w, g.src.h};
            SDL_RenderCopy(renderer_, t, &g.src, &dst);
        }
        pen += g.advance;
    });
    return pen - x;
}

std::string TextRenderer::ellipsize(const std::string& text, float maxW, int size, FontStyle style) {
    if (measure(text, size, style) <= maxW) return text;
    const std::string dots = "\xE2\x80\xA6";
    float dw = measure(dots, size, style);
    std::string out;
    float w = 0;
    size_t i = 0;
    while (i < text.size()) {
        size_t start = i;
        uint32_t cp = nextCodepoint(text, i);
        float a = advance(cp, size, style);
        if (w + a + dw > maxW) break;
        w += a;
        out.append(text, start, i - start);
    }
    return out + dots;
}

float TextRenderer::drawClipped(const std::string& text, float x, float y, float maxW, int size, FontStyle style,
                                SDL_Color color) {
    return draw(ellipsize(text, maxW, size, style), x, y, size, style, color);
}

// ----------------------------------------------------------------- layout

namespace {

bool isCjk(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FFFF);
}

struct Piece {
    std::string text;
    uint8_t style;
    std::string href;
};
struct Word {
    std::vector<Piece> pieces;
    bool spaceBefore = false;
    bool newline = false; // forced break before this word
};

FontStyle fontFor(uint8_t style, BlockKind kind) {
    if (kind == BlockKind::Code || (style & StyleCode)) return FontStyle::Mono;
    if ((style & StyleBold) || kind == BlockKind::Heading) return FontStyle::Bold;
    if (style & StyleItalic) return FontStyle::Italic;
    return FontStyle::Regular;
}

SDL_Color colorFor(uint8_t style, BlockKind kind, const TextTheme& th) {
    if (style & (StyleLink | StyleMention | StyleTag)) return th.accent;
    if (kind == BlockKind::Code || (style & StyleCode)) return th.code;
    if (kind == BlockKind::Quote || kind == BlockKind::Spoiler) return th.dim;
    return th.text;
}

std::vector<Word> tokenize(const Block& b) {
    std::vector<Word> words;
    Word cur;
    bool pendingSpace = false, pendingNewline = false;
    auto emit = [&]() {
        if (cur.pieces.empty()) return;
        cur.spaceBefore = pendingSpace;
        cur.newline = pendingNewline;
        words.push_back(std::move(cur));
        cur = Word{};
        pendingSpace = pendingNewline = false;
    };
    const Span* span = nullptr;
    auto add = [&](const std::string& t, uint8_t style) {
        if (!cur.pieces.empty() && cur.pieces.back().style == style && cur.pieces.back().href == span->href)
            cur.pieces.back().text += t;
        else cur.pieces.push_back({t, style, span->href});
    };
    bool code = b.kind == BlockKind::Code;
    for (const Span& sp : b.spans) {
        span = &sp;
        if (sp.style & StyleEmoji) {
            cur.pieces.push_back({sp.text, StyleEmoji, sp.href});
            continue;
        }
        size_t i = 0;
        while (i < sp.text.size()) {
            size_t start = i;
            uint32_t cp = nextCodepoint(sp.text, i);
            if (cp == '\n') {
                emit();
                pendingNewline = true;
                pendingSpace = false;
                continue;
            }
            if (!code && (cp == ' ' || cp == '\t')) {
                emit();
                if (!pendingNewline || !words.empty()) pendingSpace = true;
                continue;
            }
            if (isCjk(cp)) {
                emit();
                add(sp.text.substr(start, i - start), sp.style);
                bool sp0 = pendingSpace;
                emit();
                (void)sp0;
                continue;
            }
            add(sp.text.substr(start, i - start), sp.style);
        }
    }
    emit();
    return words;
}

} // namespace

Layout layoutRich(TextRenderer& tr, const RichText& rt, int width, const TextTheme& th) {
    auto S = [](int v) { return static_cast<int>(std::lround(v * gTextScale)); };
    Layout L;
    L.width = width;
    int y = 0;
    bool firstBlock = true;
    for (const Block& b : rt.blocks) {
        int size = th.size;
        int indent = 0;
        if (b.kind == BlockKind::Heading) {
            if (b.level == 9) size = th.size - S(1);
            else size = th.size + S(b.level <= 1 ? 4 : b.level == 2 ? 3 : 1);
        }
        if (b.kind == BlockKind::Code) size = th.size - S(2);
        if (b.kind == BlockKind::Quote) indent = S(12) * std::max(1, b.level);
        if (b.kind == BlockKind::Spoiler) indent = S(10);
        if (b.kind == BlockKind::ListItem) indent = S(14) * b.level;
        if (b.kind == BlockKind::Code) indent = S(6);
        if (!firstBlock) y += th.size / 2;
        firstBlock = false;

        std::vector<Word> words = tokenize(b);
        int lh = tr.lineHeight(size);
        int hang = 0;
        LaidLine line;
        auto newLine = [&](int ind) {
            line = LaidLine{};
            line.y = y;
            line.height = lh;
            line.indent = ind;
            line.kind = b.kind;
            line.level = b.level;
            line.size = size;
        };
        newLine(indent);
        float x = static_cast<float>(indent);
        float spaceW = tr.advance(' ', size, FontStyle::Regular);
        bool lineEmpty = true;
        auto flush = [&]() {
            L.lines.push_back(line);
            y += lh;
            newLine(indent + hang);
            x = static_cast<float>(indent + hang);
            lineEmpty = true;
        };
        auto addPiece = [&](const std::string& text, uint8_t style, const std::string& href, float w) {
            FontStyle f = fontFor(style, b.kind);
            SDL_Color c = colorFor(style, b.kind, th);
            if (b.kind == BlockKind::Heading && b.level == 9) c = th.dim;
            LaidRun r{x, text, size, f, c, false, (style & StyleStrike) != 0, href, style, w};
            line.runs.push_back(std::move(r));
            x += w;
            lineEmpty = false;
        };
        for (size_t wi = 0; wi < words.size(); ++wi) {
            Word& w = words[wi];
            if (w.newline && !lineEmpty) flush();
            else if (w.newline && lineEmpty && wi > 0) flush(); // empty line
            float ww = 0;
            std::vector<float> pw;
            for (const Piece& p : w.pieces) {
                pw.push_back((p.style & StyleEmoji) ? size * 1.3f : tr.measure(p.text, size, fontFor(p.style, b.kind)));
                ww += pw.back();
            }
            float sp = (w.spaceBefore && !lineEmpty) ? spaceW : 0;
            if (!lineEmpty && x + sp + ww > width) {
                flush();
                sp = 0;
            }
            x += sp;
            if (ww <= width - x) {
                for (size_t k = 0; k < w.pieces.size(); ++k) addPiece(w.pieces[k].text, w.pieces[k].style, w.pieces[k].href, pw[k]);
            } else {
                // Break inside the word (long URLs, code).
                for (const Piece& p : w.pieces) {
                    if (p.style & StyleEmoji) {
                        if (x + size * 1.3f > width && !lineEmpty) flush();
                        addPiece(p.text, p.style, p.href, size * 1.3f);
                        continue;
                    }
                    FontStyle f = fontFor(p.style, b.kind);
                    std::string chunk;
                    float cw = 0;
                    size_t i = 0;
                    while (i < p.text.size()) {
                        size_t s0 = i;
                        uint32_t cp = nextCodepoint(p.text, i);
                        float a = tr.advance(cp, size, f);
                        if (x + cw + a > width && (!chunk.empty() || !lineEmpty)) {
                            if (!chunk.empty()) addPiece(chunk, p.style, p.href, cw);
                            flush();
                            chunk.clear();
                            cw = 0;
                        }
                        chunk.append(p.text, s0, i - s0);
                        cw += a;
                    }
                    if (!chunk.empty()) addPiece(chunk, p.style, p.href, cw);
                }
            }
            // Hanging indent after a list bullet.
            if (b.kind == BlockKind::ListItem && wi == 0) hang = static_cast<int>(x + spaceW) - indent;
        }
        if (!lineEmpty) flush();
    }
    L.height = y;
    return L;
}

Layout layoutPlain(TextRenderer& tr, const std::string& text, int width, int size, FontStyle style,
                   SDL_Color color) {
    RichText rt;
    Block b;
    uint8_t st = style == FontStyle::Bold ? StyleBold : style == FontStyle::Italic ? StyleItalic : StyleNone;
    b.spans.push_back({text, st, ""});
    rt.blocks.push_back(b);
    TextTheme th;
    th.size = size;
    th.text = color;
    return layoutRich(tr, rt, width, th);
}

void drawLayout(SDL_Renderer* r, TextRenderer& tr, const Layout& l, int x, int y, int maxLines, int clipTop,
                int clipBottom, const std::function<void(const LaidRun&, const SDL_Rect&)>& onRun) {
    auto S = [](int v) { return static_cast<int>(std::lround(v * gTextScale)); };
    int n = 0;
    for (const LaidLine& line : l.lines) {
        if (maxLines >= 0 && n >= maxLines) break;
        ++n;
        int ly = y + line.y;
        if (ly + line.height < clipTop || ly > clipBottom) continue;
        if (line.kind == BlockKind::Quote) {
            SDL_SetRenderDrawColor(r, 90, 90, 110, 255);
            for (int q = 0; q < std::max(1, line.level); ++q) {
                SDL_Rect bar{x + q * S(12) + S(2), ly, S(3), line.height};
                SDL_RenderFillRect(r, &bar);
            }
        } else if (line.kind == BlockKind::Spoiler) {
            SDL_SetRenderDrawColor(r, 140, 110, 60, 255);
            SDL_Rect bar{x + S(2), ly, S(3), line.height};
            SDL_RenderFillRect(r, &bar);
        } else if (line.kind == BlockKind::Code) {
            SDL_SetRenderDrawColor(r, 20, 20, 26, 255);
            SDL_Rect bg{x, ly, l.width, line.height};
            SDL_RenderFillRect(r, &bg);
        }
        for (const LaidRun& run : line.runs) {
            if (onRun && !run.href.empty() && !(run.span & StyleEmoji))
                onRun(run, {x + static_cast<int>(run.x), ly, static_cast<int>(run.w), line.height});
            if (run.span & StyleEmoji) {
                int side = run.size * 5 / 4;
                if (tr.inlineImage)
                    tr.inlineImage(run.href, {x + static_cast<int>(run.x), ly + (line.height - side) / 2, side, side});
                continue;
            }
            float w = tr.draw(run.text, static_cast<float>(x) + run.x, static_cast<float>(ly), run.size, run.font,
                              run.color);
            if (run.strike) {
                SDL_SetRenderDrawColor(r, run.color.r, run.color.g, run.color.b, 255);
                int sy = ly + line.height / 2;
                SDL_RenderDrawLine(r, x + static_cast<int>(run.x), sy, x + static_cast<int>(run.x + w), sy);
            }
        }
    }
}
