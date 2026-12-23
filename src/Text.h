// Fonts, glyph atlas and rich-text layout.
//
// Font chain per style: DejaVu Sans (Latin, Greek, Cyrillic, symbols) ->
// optional CJK font -> Noto Color Emoji (CBDT bitmaps, decoded here because
// stb_truetype has no colour bitmap support).
#pragma once

#include "Model.h"

#include <SDL.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct stbtt_fontinfo;

uint32_t nextCodepoint(const std::string& s, size_t& i);

enum class FontStyle { Regular, Bold, Italic, Mono, Count };

class OutlineFont {
public:
    OutlineFont();
    ~OutlineFont();
    bool load(const std::string& path);
    int glyphIndex(uint32_t cp) const;
    const stbtt_fontinfo& info() const { return *info_; }
    float ascentRatio() const { return ascent_; } // ascent / (ascent - descent)

private:
    std::vector<unsigned char> data_;
    std::unique_ptr<stbtt_fontinfo> info_;
    float ascent_ = 0.8f;
};

// Colour emoji from a CBDT/CBLC font (Noto Color Emoji).
class EmojiFont {
public:
    bool load(const std::string& path);
    bool valid() const { return !data_.empty(); }
    int glyphIndex(uint32_t cp) const;
    // PNG bytes of the glyph's bitmap (largest strike), empty if missing.
    bool glyphPng(int glyph, const unsigned char*& png, size_t& len) const;
    // Longest ligature (GSUB type 4) at the start of `glyphs`: flags, ZWJ
    // sequences, skin tones, keycaps. Returns the ligature glyph and sets
    // `used` to the number of glyphs it replaces; 0 if none.
    int ligature(const std::vector<uint16_t>& glyphs, size_t& used) const;
    size_t ligatureCount() const { return ligCount_; }

private:
    struct Lig {
        std::vector<uint16_t> rest; // components after the first glyph
        uint16_t glyph;
    };
    void loadGsub(size_t gsub);
    uint32_t u32(size_t o) const;
    uint16_t u16(size_t o) const;
    std::vector<unsigned char> data_;
    std::unordered_map<uint16_t, std::vector<Lig>> ligs_; // by first glyph, longest first
    size_t ligCount_ = 0;
    size_t cmap12_ = 0, cmap4_ = 0, cblc_ = 0, cbdt_ = 0;
    size_t strike_ = 0; // offset of the chosen BitmapSize record
};

struct GlyphKey {
    uint32_t cp;
    uint16_t size;
    uint8_t style;
    bool operator==(const GlyphKey& o) const { return cp == o.cp && size == o.size && style == o.style; }
};
struct GlyphKeyHash {
    size_t operator()(const GlyphKey& k) const { return (static_cast<size_t>(k.cp) * 131 + k.size) * 7 + k.style; }
};

struct Glyph {
    int page = -1;
    SDL_Rect src{0, 0, 0, 0};
    int xoff = 0, yoff = 0; // relative to pen x / baseline
    float advance = 0;
    bool color = false;     // emoji: not tinted
};

class TextRenderer {
public:
    explicit TextRenderer(SDL_Renderer* r) : renderer_(r) {}
    ~TextRenderer();

    // Loads fonts from dir: DejaVuSans*.ttf, optional cjk.ttf/ttc, emoji.ttf.
    bool loadFonts(const std::string& dir, std::string& error);

    // Draws custom emoji pictures inside a text (set by the app).
    std::function<void(const std::string& url, const SDL_Rect&)> inlineImage;
    // Forgets all textures (after the graphics context was lost).
    void reset();

    float draw(const std::string& text, float x, float y, int size, FontStyle style, SDL_Color color);
    float measure(const std::string& text, int size, FontStyle style);
    float advance(uint32_t cp, int size, FontStyle style);
    int lineHeight(int size) const { return size + size * 3 / 10 + 1; }
    int ascent(int size) const;

    // Draws text, cut off with an ellipsis if wider than maxW.
    float drawClipped(const std::string& text, float x, float y, float maxW, int size, FontStyle style,
                      SDL_Color color);
    std::string ellipsize(const std::string& text, float maxW, int size, FontStyle style);

    size_t glyphCount() const { return glyphs_.size(); }

private:
    const Glyph& glyph(uint32_t cp, int size, FontStyle style);
    bool place(int w, int h, int& page, SDL_Rect& rect);

    SDL_Renderer* renderer_;
    std::vector<std::shared_ptr<OutlineFont>> chains_[static_cast<int>(FontStyle::Count)];
    EmojiFont emoji_;
    std::unordered_map<GlyphKey, Glyph, GlyphKeyHash> glyphs_;
    std::vector<SDL_Texture*> pages_;
    int shelfX_ = 0, shelfY_ = 0, shelfH_ = 0;
    static constexpr int kPage = 1024;
};

// --------------------------------------------------------------- layout

// Pixels per layout unit (1 on the handheld, the screen density on phones).
inline float gTextScale = 1;

struct TextTheme {
    int size = 17;
    SDL_Color text{230, 230, 235, 255};
    SDL_Color dim{150, 150, 160, 255};
    SDL_Color accent{120, 170, 255, 255};
    SDL_Color code{220, 200, 160, 255};
};

struct LaidRun {
    float x;
    std::string text;
    int size;
    FontStyle font;
    SDL_Color color;
    bool underline = false;
    bool strike = false;
    std::string href;      // link target / mention / tag / emoji picture
    uint8_t span = 0;      // SpanStyle of the text
    float w = 0;
};

struct LaidLine {
    int y = 0;          // top, relative to layout origin
    int height = 0;
    int indent = 0;
    BlockKind kind = BlockKind::Paragraph;
    int level = 0;
    int size = 17;
    std::vector<LaidRun> runs;
};

struct Layout {
    std::vector<LaidLine> lines;
    int height = 0;
    int width = 0;
};

Layout layoutRich(TextRenderer& tr, const RichText& rt, int width, const TextTheme& theme);
// Plain text, wrapped (single style).
Layout layoutPlain(TextRenderer& tr, const std::string& text, int width, int size, FontStyle style,
                   SDL_Color color);
// Draws lines whose y range intersects [clipTop, clipBottom) (screen coords).
void drawLayout(SDL_Renderer* r, TextRenderer& tr, const Layout& l, int x, int y, int maxLines = -1,
                int clipTop = -100000, int clipBottom = 100000,
                const std::function<void(const LaidRun&, const SDL_Rect&)>& onRun = nullptr);
