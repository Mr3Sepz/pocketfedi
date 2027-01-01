#include "Images.h"

#include "Http.h"
#include "ImageUtil.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utime.h>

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

namespace diskcache {

std::string pathFor(const std::string& dir, const std::string& url) {
    uint64_t h = 1469598103934665603ULL; // FNV-1a
    for (unsigned char c : url) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return dir + "/" + b;
}

bool read(const std::string& path, std::string& bytes) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    bytes = ss.str();
    if (bytes.empty()) return false;
    utime(path.c_str(), nullptr); // now = recently used
    return true;
}

void write(const std::string& path, const std::string& bytes) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return;
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) {
            std::remove(tmp.c_str());
            return;
        }
    }
    std::rename(tmp.c_str(), path.c_str());
}

void trim(const std::string& dir, size_t keepBytes, size_t* totalOut, int* filesOut) {
    struct Entry {
        std::string path;
        time_t mtime;
        size_t size;
    };
    std::vector<Entry> files;
    size_t total = 0;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::string p = dir + "/" + e->d_name;
            struct stat st;
            if (stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
            files.push_back({p, st.st_mtime, static_cast<size_t>(st.st_size)});
            total += static_cast<size_t>(st.st_size);
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.mtime < b.mtime; });
    for (const Entry& e : files) {
        if (total <= keepBytes) break;
        if (std::remove(e.path.c_str()) == 0) total -= e.size;
    }
    if (totalOut) *totalOut = total;
    if (filesOut) *filesOut = static_cast<int>(files.size());
}

} // namespace diskcache

void ImageCache::setDiskCache(const std::string& dir, size_t maxBytes) {
    diskMax_ = maxBytes;
    if (maxBytes == 0) return;
    mkdir(dir.c_str(), 0755);
    diskDir_ = dir;
    // Clean up in the background (the folder can hold thousands of files).
    jobs_.image([dir, maxBytes]() {
        size_t total = 0;
        int files = 0;
        diskcache::trim(dir, maxBytes, &total, &files);
        std::fprintf(stderr, "Bild-Cache: %d Dateien, %.1f MB (Limit %.0f MB)\n", files, total / 1048576.0,
                     maxBytes / 1048576.0);
    });
}

ImageCache::ImageCache(SDL_Renderer* r, Jobs& jobs, size_t budgetBytes)
    : renderer_(r), jobs_(jobs), budget_(budgetBytes), alive_(std::make_shared<std::atomic<bool>>(true)),
      currentFrame_(std::make_shared<std::atomic<uint64_t>>(0)) {}

ImageCache::~ImageCache() {
    *alive_ = false;
    for (auto& kv : entries_)
        for (SDL_Texture* t : kv.second->frames) SDL_DestroyTexture(t);
}

void ImageCache::setSizes(int avatar, int previewW, int fullW, int maxH) {
    avatar_ = avatar;
    previewW_ = previewW;
    fullW_ = fullW;
    maxH_ = maxH;
}

std::string ImageCache::cachedFile(const std::string& url) const {
    if (diskDir_.empty()) return "";
    std::string p = diskcache::pathFor(diskDir_, url);
    return access(p.c_str(), R_OK) == 0 ? p : "";
}

void ImageCache::clearDisk() {
    if (diskDir_.empty()) return;
    std::string dir = diskDir_;
    jobs_.image([dir] { diskcache::trim(dir, 0); });
}

void ImageCache::reset() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second->state == ImageEntry::Queued) {
            ++it;
            continue;
        }
        for (SDL_Texture* t : it->second->frames) SDL_DestroyTexture(t);
        used_ -= it->second->bytes;
        it = entries_.erase(it);
    }
}

bool ImageCache::failed(const std::string& url, ImageClass cls) const {
    auto it = entries_.find(url + suffix(cls));
    return it != entries_.end() && it->second->state == ImageEntry::Failed;
}

void ImageCache::forgetFailed() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second->state == ImageEntry::Failed) it = entries_.erase(it);
        else ++it;
    }
}

ImageEntry* ImageCache::get(const std::string& url, ImageClass cls) {
    if (url.empty()) return nullptr;
    std::string key = url + suffix(cls);
    auto it = entries_.find(key);
    if (it != entries_.end()) {
        ImageEntry* e = it->second.get();
        e->lastUse = frameNo_;
        if (e->wanted) *e->wanted = frameNo_;
        // Still in sight after 10, 30, 90 seconds: once more.
        static const uint32_t waits[] = {10000, 30000, 90000};
        if (e->state == ImageEntry::Failed && e->again && e->tries <= 3 && SDL_GetTicks() - e->failedAt > waits[e->tries - 1]) request(e, key, url, cls);
        return e;
    }
    auto entry = std::make_unique<ImageEntry>();
    ImageEntry* e = entry.get();
    e->lastUse = frameNo_;
    entries_[key] = std::move(entry);
    request(e, key, url, cls);
    return e;
}

void ImageCache::request(ImageEntry* e, const std::string& key, const std::string& url, ImageClass cls) {
    e->state = ImageEntry::Queued;
    e->wanted = std::make_shared<std::atomic<uint64_t>>(frameNo_);
    ++pending_;

    ClassSpec sp = spec(cls);
    if (cls == ImageClass::Avatar) sp.maxW = sp.maxH = avatar_;
    if (cls == ImageClass::Preview) sp.maxW = previewW_, sp.maxH = std::min(maxH_, 4096);
    if (cls == ImageClass::Full) sp.maxW = fullW_, sp.maxH = maxH_;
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
        auto img = std::make_shared<DecodedImage>();
        auto again = std::make_shared<bool>(false);
        // Disk cache first (not for demo:// files, they are local anyway).
        bool cacheable = !diskDir_.empty() && url.compare(0, 7, "demo://") != 0;
        std::string cachePath = cacheable ? diskcache::pathFor(diskDir_, url) : "";
        std::string bytes;
        if (cacheable && diskcache::read(cachePath, bytes)) {
            *img = decodeImage(bytes, sp.maxW, sp.maxH, sp.animBytes);
            if (!img->ok()) std::remove(cachePath.c_str()); // broken file: load again next time
        }
        if (!img->ok()) {
            HttpRequest req;
            req.url = url;
            req.timeoutSec = 40;
            req.maxBytes = 40u << 20;
            HttpResponse resp = http::perform(req);
            if (!resp.ok()) {
                *again = resp.status == 0 || resp.status == 429 || resp.status >= 500;
                img->error = resp.status ? "HTTP " + std::to_string(resp.status) : resp.error;
            } else {
                *img = decodeImage(resp.body, sp.maxW, sp.maxH, sp.animBytes);
                if (img->ok() && cacheable) {
                    diskcache::write(cachePath, resp.body);
                    // Over the limit by a fifth? Trim again (cheap enough every ~40 MB).
                    long long w = (*diskWritten_ += static_cast<long long>(resp.body.size()));
                    if (static_cast<size_t>(w) > diskMax_ / 5) {
                        *diskWritten_ = 0;
                        diskcache::trim(diskDir_, diskMax_);
                    }
                }
            }
        }
        jobs_.runOnMain([this, key, url, img, again, alive]() {
            if (!*alive) return;
            auto it = entries_.find(key);
            if (it == entries_.end()) return;
            ImageEntry* e = it->second.get();
            --pending_;
            if (!img->ok()) {
                e->state = ImageEntry::Failed;
                e->error = img->error;
                e->again = *again;
                ++e->tries;
                e->failedAt = SDL_GetTicks();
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
