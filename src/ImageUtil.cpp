#include "ImageUtil.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_TGA
#define STBI_NO_LINEAR
#include <stb/stb_image.h>

#ifdef POCKETFEDI_WEBP
#include <webp/decode.h>
#include <webp/demux.h>
#endif
#ifdef POCKETFEDI_AVIF
#include <avif/avif.h>
#endif

void fitInto(int w, int h, int maxW, int maxH, int& outW, int& outH) {
    if (w <= 0 || h <= 0) {
        outW = outH = 0;
        return;
    }
    double s = std::min(1.0, std::min(static_cast<double>(maxW) / w, static_cast<double>(maxH) / h));
    outW = std::max(1, static_cast<int>(std::lround(w * s)));
    outH = std::max(1, static_cast<int>(std::lround(h * s)));
}

namespace {

// Premultiplied area averaging so transparent pixels don't bleed colour.
Rgba downscale(const Rgba& src, int w, int h) {
    Rgba dst;
    dst.w = w;
    dst.h = h;
    dst.px.assign(static_cast<size_t>(w) * h * 4, 0);
    const double sx = static_cast<double>(src.w) / w;
    const double sy = static_cast<double>(src.h) / h;
    std::vector<double> acc(static_cast<size_t>(w) * 4);
    std::vector<double> wsum(w);
    for (int y = 0; y < h; ++y) {
        double y0 = y * sy, y1 = (y + 1) * sy;
        std::fill(acc.begin(), acc.end(), 0.0);
        std::fill(wsum.begin(), wsum.end(), 0.0);
        for (int iy = static_cast<int>(y0); iy < std::min(src.h, static_cast<int>(std::ceil(y1))); ++iy) {
            double wy = std::min(y1, iy + 1.0) - std::max(y0, static_cast<double>(iy));
            if (wy <= 0) continue;
            const uint8_t* row = &src.px[static_cast<size_t>(iy) * src.w * 4];
            for (int x = 0; x < w; ++x) {
                double x0 = x * sx, x1 = (x + 1) * sx;
                double* a = &acc[static_cast<size_t>(x) * 4];
                for (int ix = static_cast<int>(x0); ix < std::min(src.w, static_cast<int>(std::ceil(x1))); ++ix) {
                    double wx = std::min(x1, ix + 1.0) - std::max(x0, static_cast<double>(ix));
                    if (wx <= 0) continue;
                    double wgt = wx * wy;
                    const uint8_t* p = row + ix * 4;
                    double al = p[3] * wgt;
                    a[0] += p[0] * al;
                    a[1] += p[1] * al;
                    a[2] += p[2] * al;
                    a[3] += al;
                    wsum[x] += wgt;
                }
            }
        }
        uint8_t* out = &dst.px[static_cast<size_t>(y) * w * 4];
        for (int x = 0; x < w; ++x) {
            const double* a = &acc[static_cast<size_t>(x) * 4];
            if (a[3] > 0) {
                out[x * 4 + 0] = static_cast<uint8_t>(std::min(255.0, a[0] / a[3] + 0.5));
                out[x * 4 + 1] = static_cast<uint8_t>(std::min(255.0, a[1] / a[3] + 0.5));
                out[x * 4 + 2] = static_cast<uint8_t>(std::min(255.0, a[2] / a[3] + 0.5));
            }
            out[x * 4 + 3] = wsum[x] > 0 ? static_cast<uint8_t>(std::min(255.0, a[3] / wsum[x] + 0.5)) : 0;
        }
    }
    return dst;
}

Rgba bilinear(const Rgba& src, int w, int h) {
    Rgba dst;
    dst.w = w;
    dst.h = h;
    dst.px.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        double fy = (y + 0.5) * src.h / h - 0.5;
        int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, src.h - 1);
        int y1 = std::min(src.h - 1, y0 + 1);
        double ty = std::clamp(fy - y0, 0.0, 1.0);
        for (int x = 0; x < w; ++x) {
            double fx = (x + 0.5) * src.w / w - 0.5;
            int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, src.w - 1);
            int x1 = std::min(src.w - 1, x0 + 1);
            double tx = std::clamp(fx - x0, 0.0, 1.0);
            for (int c = 0; c < 4; ++c) {
                auto at = [&](int xx, int yy) { return src.px[(static_cast<size_t>(yy) * src.w + xx) * 4 + c]; };
                double v = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) +
                           (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                dst.px[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0));
            }
        }
    }
    return dst;
}

Rgba fromRaw(const uint8_t* p, int w, int h) {
    Rgba r;
    r.w = w;
    r.h = h;
    r.px.assign(p, p + static_cast<size_t>(w) * h * 4);
    return r;
}

Rgba scaledFrame(const uint8_t* p, int w, int h, int tw, int th) {
    Rgba full = fromRaw(p, w, h);
    if (tw == w && th == h) return full;
    return resize(full, tw, th);
}

// Target size for animations: fit into maxDim, and the whole animation
// into maxBytes (estimate with frameCount; scale further if needed).
void animTarget(int w, int h, int maxW, int maxH, size_t maxBytes, int frames, int& tw, int& th) {
    fitInto(w, h, maxW, maxH, tw, th);
    if (frames <= 1) return;
    double bytes = static_cast<double>(tw) * th * 4 * frames;
    if (bytes > static_cast<double>(maxBytes)) {
        double s = std::sqrt(static_cast<double>(maxBytes) / bytes);
        tw = std::max(16, static_cast<int>(tw * s));
        th = std::max(16, static_cast<int>(th * s));
    }
}

void decodeGif(const std::string& bytes, int maxW, int maxH, size_t maxBytes, DecodedImage& out) {
    stbi__context s;
    stbi__start_mem(&s, reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()));
    if (!stbi__gif_test(&s)) {
        out.error = "kein GIF";
        return;
    }
    stbi__gif* g = static_cast<stbi__gif*>(std::calloc(1, sizeof(stbi__gif)));
    std::vector<uint8_t> saved; // reference frame (full size) for disposal
    int comp = 0;
    int tw = 0, th = 0;
    // Frame count is unknown up front: assume 60 frames for the size budget
    // and drop frames if the budget runs out.
    size_t used = 0;
    for (int n = 0; n < 1000; ++n) {
        stbi_uc* pixels = stbi__gif_load_next(&s, g, &comp, 4, saved.empty() ? nullptr : saved.data());
        if (!pixels || pixels == reinterpret_cast<stbi_uc*>(&s)) break;
        if (n == 0) {
            out.sourceW = g->w;
            out.sourceH = g->h;
            animTarget(g->w, g->h, maxW, maxH, maxBytes, 60, tw, th);
        }
        size_t frameBytes = static_cast<size_t>(tw) * th * 4;
        if (used + frameBytes > maxBytes && !out.frames.empty()) break;
        out.frames.push_back(scaledFrame(pixels, g->w, g->h, tw, th));
        out.delaysMs.push_back(g->delay <= 10 ? 100 : g->delay);
        used += frameBytes;
        if ((g->eflags & 0x1c) != 0x0c) saved.assign(pixels, pixels + static_cast<size_t>(g->w) * g->h * 4);
    }
    STBI_FREE(g->out);
    std::free(g);
    if (out.frames.empty()) out.error = "GIF defekt";
    if (out.frames.size() == 1) out.delaysMs.clear();
}

#ifdef POCKETFEDI_WEBP
void decodeWebp(const std::string& bytes, int maxW, int maxH, size_t maxBytes, DecodedImage& out) {
    WebPData data{reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()};
    WebPAnimDecoderOptions opt;
    WebPAnimDecoderOptionsInit(&opt);
    opt.color_mode = MODE_RGBA;
    opt.use_threads = 0;
    WebPAnimDecoder* dec = WebPAnimDecoderNew(&data, &opt);
    if (!dec) {
        out.error = "WebP defekt";
        return;
    }
    WebPAnimInfo info;
    WebPAnimDecoderGetInfo(dec, &info);
    int w = static_cast<int>(info.canvas_width), h = static_cast<int>(info.canvas_height);
    out.sourceW = w;
    out.sourceH = h;
    int tw = 0, th = 0;
    animTarget(w, h, maxW, maxH, maxBytes, static_cast<int>(info.frame_count), tw, th);
    int prevTs = 0;
    size_t used = 0;
    while (WebPAnimDecoderHasMoreFrames(dec)) {
        uint8_t* buf = nullptr;
        int ts = 0;
        if (!WebPAnimDecoderGetNext(dec, &buf, &ts)) break;
        size_t frameBytes = static_cast<size_t>(tw) * th * 4;
        if (used + frameBytes > maxBytes && !out.frames.empty()) break;
        out.frames.push_back(scaledFrame(buf, w, h, tw, th));
        out.delaysMs.push_back(std::max(20, ts - prevTs));
        prevTs = ts;
        used += frameBytes;
    }
    WebPAnimDecoderDelete(dec);
    if (out.frames.empty()) out.error = "WebP defekt";
    if (out.frames.size() == 1) out.delaysMs.clear();
}
#endif

#ifdef POCKETFEDI_AVIF
// Rotation / mirroring stored beside the picture (phone photos).
Rgba transformed(const Rgba& s, int quarterTurnsLeft, bool flipX, bool flipY) {
    if (quarterTurnsLeft == 0 && !flipX && !flipY) return s;
    Rgba d;
    bool swap = quarterTurnsLeft % 2 != 0;
    d.w = swap ? s.h : s.w;
    d.h = swap ? s.w : s.h;
    d.px.resize(static_cast<size_t>(d.w) * d.h * 4);
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
            int dx = x, dy = y;
            if (quarterTurnsLeft == 1) dx = y, dy = s.w - 1 - x;
            else if (quarterTurnsLeft == 2) dx = s.w - 1 - x, dy = s.h - 1 - y;
            else if (quarterTurnsLeft == 3) dx = s.h - 1 - y, dy = x;
            if (flipX) dx = d.w - 1 - dx;
            if (flipY) dy = d.h - 1 - dy;
            std::memcpy(&d.px[(static_cast<size_t>(dy) * d.w + dx) * 4], &s.px[(static_cast<size_t>(y) * s.w + x) * 4], 4);
        }
    return d;
}

void decodeAvif(const std::string& bytes, int maxW, int maxH, size_t maxBytes, DecodedImage& out) {
    avifDecoder* dec = avifDecoderCreate();
    if (!dec) {
        out.error = "kein Speicher";
        return;
    }
    dec->maxThreads = 2;
    dec->imageSizeLimit = 64u << 20; // pixels
    dec->imageCountLimit = 2000;
    dec->ignoreExif = dec->ignoreXMP = AVIF_TRUE;
    dec->strictFlags = AVIF_STRICT_DISABLED; // many files in the wild are slightly off
    avifResult res = avifDecoderSetIOMemory(dec, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (res == AVIF_RESULT_OK) res = avifDecoderParse(dec);
    if (res == AVIF_RESULT_OK) {
        const avifImage* im = dec->image;
        int w = static_cast<int>(im->width), h = static_cast<int>(im->height);
        int turns = (im->transformFlags & AVIF_TRANSFORM_IROT) ? im->irot.angle % 4 : 0;
        bool mirror = (im->transformFlags & AVIF_TRANSFORM_IMIR) != 0;
        bool flipY = mirror && im->imir.axis == 0, flipX = mirror && im->imir.axis == 1;
        bool swap = turns % 2 != 0;
        out.sourceW = swap ? h : w;
        out.sourceH = swap ? w : h;
        int tw = 0, th = 0; // target before turning
        animTarget(w, h, swap ? maxH : maxW, swap ? maxW : maxH, maxBytes, dec->imageCount, tw, th);
        size_t used = 0;
        std::vector<uint8_t> px;
        while ((res = avifDecoderNextImage(dec)) == AVIF_RESULT_OK) {
            avifRGBImage rgb;
            avifRGBImageSetDefaults(&rgb, dec->image);
            rgb.format = AVIF_RGB_FORMAT_RGBA;
            rgb.depth = 8;
            rgb.rowBytes = rgb.width * 4;
            if (static_cast<int>(rgb.width) != w || static_cast<int>(rgb.height) != h) break;
            px.resize(static_cast<size_t>(w) * h * 4);
            rgb.pixels = px.data();
            if ((res = avifImageYUVToRGB(dec->image, &rgb)) != AVIF_RESULT_OK) break;
            size_t frameBytes = static_cast<size_t>(tw) * th * 4;
            if (used + frameBytes > maxBytes && !out.frames.empty()) break;
            out.frames.push_back(transformed(scaledFrame(px.data(), w, h, tw, th), turns, flipX, flipY));
            out.delaysMs.push_back(std::max(20, static_cast<int>(dec->imageTiming.duration * 1000 + 0.5)));
            used += frameBytes;
            if (dec->imageCount <= 1) break;
        }
    }
    if (out.frames.empty()) out.error = std::string("AVIF: ") + avifResultToString(res);
    if (out.frames.size() == 1) out.delaysMs.clear();
    avifDecoderDestroy(dec);
}
#endif

} // namespace

Rgba resize(const Rgba& src, int w, int h) {
    if (src.empty() || w <= 0 || h <= 0) return Rgba{};
    if (w == src.w && h == src.h) return src;
    if (w <= src.w && h <= src.h) return downscale(src, w, h);
    return bilinear(src, w, h);
}

DecodedImage decodeImage(const std::string& bytes, int maxW, int maxH, size_t maxBytes) {
    DecodedImage out;
    if (bytes.size() < 12) {
        out.error = "leere Datei";
        return out;
    }
    const char* b = bytes.data();
    if (std::memcmp(b, "GIF8", 4) == 0) {
        decodeGif(bytes, maxW, maxH, maxBytes, out);
        return out;
    }
    if (std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0) {
#ifdef POCKETFEDI_WEBP
        decodeWebp(bytes, maxW, maxH, maxBytes, out);
#else
        out.error = "WebP nicht unterstützt";
#endif
        return out;
    }
    if (std::memcmp(b + 4, "ftyp", 4) == 0) {
        // Brands: avif (picture), avis (animation), mif1/msf1 (either AVIF or HEIC).
        std::string head = bytes.substr(8, std::min<size_t>(bytes.size() - 8, 64));
#ifdef POCKETFEDI_AVIF
        if (head.find("avi") != std::string::npos || head.find("hei") == std::string::npos) {
            decodeAvif(bytes, maxW, maxH, maxBytes, out);
            return out;
        }
        out.error = "HEIC nicht unterstützt";
#else
        out.error = "AVIF/HEIC nicht unterstützt";
#endif
        return out;
    }
    int w = 0, h = 0, comp = 0;
    stbi_uc* p = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(b), static_cast<int>(bytes.size()),
                                       &w, &h, &comp, 4);
    if (!p) {
        const char* why = stbi_failure_reason();
        out.error = std::string("Bildformat: ") + (why ? why : "?");
        return out;
    }
    out.sourceW = w;
    out.sourceH = h;
    int tw = 0, th = 0;
    fitInto(w, h, maxW, maxH, tw, th);
    out.frames.push_back(scaledFrame(p, w, h, tw, th));
    stbi_image_free(p);
    return out;
}
