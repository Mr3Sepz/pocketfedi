#include "Images.h"

#include "Http.h"
#include "ImageUtil.h"

#include <algorithm>
#include <cstdio>

namespace {
struct ClassSpec {
    int maxW, maxH;
    size_t animBytes;
};
ClassSpec spec(ImageClass c) {
    switch (c) {
    case ImageClass::Avatar: return {48, 48, 1 << 20};
    case ImageClass::Preview: return {608, 4096, 24u << 20};
    case ImageClass::Full: return {1280, 6144, 64u << 20};
    }
    return {608, 4096, 24u << 20};
}
const char* suffix(ImageClass c) { return c == ImageClass::Avatar ? "#a" : c == ImageClass::Preview ? "#p" : "#f"; }

// Frames the entry may go unwanted before its queued download is skipped.
constexpr uint64_t kStaleFrames = 90;
} // namespace

ImageCache::ImageCache(SDL_Renderer* r, Jobs& jobs, size_t budgetBytes)
    : renderer_(r), jobs_(jobs), budget_(budgetBytes), alive_(std::make_shared<std::atomic<bool>>(true)),
      currentFrame_(std::make_shared<std::atomic<uint64_t>>(0)) {}

ImageCache::~ImageCache() {
    *alive_ = false;
    for (auto& kv : entries_)
        for (SDL_Texture* t : kv.second->frames) SDL_DestroyTexture(t);
}

ImageEntry* ImageCache::get(const std::string& url, ImageClass cls) {
    if (url.empty()) return nullptr;
    std::string key = url + suffix(cls);
    auto it = entries_.find(key);
    if (it != entries_.end()) {
        ImageEntry* e = it->second.get();
        e->lastUse = frameNo_;
        if (e->wanted) *e->wanted = frameNo_;
        return e;
    }
    auto entry = std::make_unique<ImageEntry>();
    ImageEntry* e = entry.get();
    e->lastUse = frameNo_;
    e->wanted = std::make_shared<std::atomic<uint64_t>>(frameNo_);
    entries_[key] = std::move(entry);
    ++pending_;

    ClassSpec sp = spec(cls);
    auto alive = alive_;
    auto wanted = e->wanted;
    auto current = currentFrame_;
    jobs_.image([this, key, url, sp, alive, wanted, current]() {
        if (!*alive) return;
        // Scrolled past already? Then forget the request; it is re-queued if
        // it comes into view again.
        if (*current > *wanted + kStaleFrames) {
            jobs_.runOnMain([this, key, alive]() {
                if (!*alive) return;
                auto it = entries_.find(key);
                if (it != entries_.end() && it->second->state == ImageEntry::Queued) {
                    entries_.erase(it);
                    --pending_;
                }
            });
            return;
        }
        HttpRequest req;
        req.url = url;
        req.timeoutSec = 40;
        req.maxBytes = 40u << 20;
        HttpResponse resp = http::perform(req);
        auto img = std::make_shared<DecodedImage>();
        if (!resp.ok()) {
            img->error = resp.status ? "HTTP " + std::to_string(resp.status) : resp.error;
        } else {
            *img = decodeImage(resp.body, sp.maxW, sp.maxH, sp.animBytes);
        }
        jobs_.runOnMain([this, key, url, img, alive]() {
            if (!*alive) return;
            auto it = entries_.find(key);
            if (it == entries_.end()) return;
            ImageEntry* e = it->second.get();
            --pending_;
            if (!img->ok()) {
                e->state = ImageEntry::Failed;
                e->error = img->error;
                std::fprintf(stderr, "image %s: %s\n", url.c_str(), img->error.c_str());
                return;
            }
            for (size_t i = 0; i < img->frames.size(); ++i) {
                const Rgba& f = img->frames[i];
                SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, f.w, f.h);
                if (!t) {
                    std::fprintf(stderr, "texture %dx%d: %s\n", f.w, f.h, SDL_GetError());
                    break;
                }
                SDL_UpdateTexture(t, nullptr, f.px.data(), f.w * 4);
                SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
                e->frames.push_back(t);
                e->bytes += static_cast<size_t>(f.w) * f.h * 4;
            }
            if (e->frames.empty()) {
                e->state = ImageEntry::Failed;
                e->error = "Textur";
                return;
            }
            e->w = img->frames[0].w;
            e->h = img->frames[0].h;
            e->srcW = img->sourceW;
            e->srcH = img->sourceH;
            e->delaysMs = img->delaysMs;
            e->delaysMs.resize(e->frames.size(), 100);
            e->totalMs = 0;
            for (int d : e->delaysMs) e->totalMs += d;
            e->state = ImageEntry::Ready;
            used_ += e->bytes;
            if (!sizes_.count(url)) {
                sizes_[url] = {e->srcW, e->srcH};
                ++sizeVersion_;
            }
            evict();
        });
    });
    return e;
}

SDL_Texture* ImageCache::texture(ImageEntry* e, uint32_t nowMs) const {
    if (!e || e->state != ImageEntry::Ready || e->frames.empty()) return nullptr;
    if (e->frames.size() == 1 || e->totalMs <= 0) return e->frames[0];
    int t = static_cast<int>(nowMs % static_cast<uint32_t>(e->totalMs));
    for (size_t i = 0; i < e->delaysMs.size(); ++i) {
        if (t < e->delaysMs[i]) return e->frames[i];
        t -= e->delaysMs[i];
    }
    return e->frames.back();
}

bool ImageCache::knownSize(const std::string& url, int& w, int& h) const {
    auto it = sizes_.find(url);
    if (it == sizes_.end()) return false;
    w = it->second.first;
    h = it->second.second;
    return w > 0 && h > 0;
}

void ImageCache::frame(uint64_t frameNo) {
    frameNo_ = frameNo;
    *currentFrame_ = frameNo;
    if (frameNo % 30 == 0) evict();
}

void ImageCache::evict() {
    if (used_ <= budget_) return;
    std::vector<std::pair<uint64_t, std::string>> order;
    for (auto& kv : entries_)
        if (kv.second->state != ImageEntry::Queued && kv.second->lastUse + 2 < frameNo_)
            order.push_back({kv.second->lastUse, kv.first});
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
        if (used_ <= budget_ * 8 / 10) break;
        auto it = entries_.find(o.second);
        for (SDL_Texture* t : it->second->frames) SDL_DestroyTexture(t);
        used_ -= it->second->bytes;
        entries_.erase(it);
    }
}
