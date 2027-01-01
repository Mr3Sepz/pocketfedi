// Image cache: downloads and decodes on worker threads, uploads textures on
// the main thread, evicts least recently used entries over a memory budget.
#pragma once

#include "Jobs.h"

#include <SDL.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

enum class ImageClass { Avatar, Preview, Full };

struct ImageEntry {
    enum State { Queued, Ready, Failed } state = Queued;
    std::vector<SDL_Texture*> frames;
    std::vector<int> delaysMs;
    int totalMs = 0;
    int w = 0, h = 0;       // texture size
    int srcW = 0, srcH = 0; // original size
    size_t bytes = 0;
    std::string error;
    bool again = false;     // failed on the way: worth another try later
    int tries = 0;
    uint32_t failedAt = 0;
    uint64_t lastUse = 0;
    std::shared_ptr<std::atomic<uint64_t>> wanted; // last frame it was asked for
    bool animated() const { return frames.size() > 1; }
};

class ImageCache {
public:
    ImageCache(SDL_Renderer* r, Jobs& jobs, size_t budgetBytes);
    ~ImageCache();

    // Returns the entry (requests it if needed). Never null for non-empty url.
    ImageEntry* get(const std::string& url, ImageClass cls);
    // Current animation frame (or the only one); null if not ready.
    SDL_Texture* texture(ImageEntry* e, uint32_t nowMs) const;
    // Original aspect ratio if known (from a loaded entry of any class).
    bool knownSize(const std::string& url, int& w, int& h) const;

    void frame(uint64_t frameNo); // call once per frame: eviction
    // Keeps downloaded image files in `dir` (up to maxBytes, oldest removed
    // first). Call once before images are requested; maxBytes 0 = off.
    void setDiskCache(const std::string& dir, size_t maxBytes);
    int pending() const { return pending_; }
    size_t usedBytes() const { return used_; }
    // Largest side lengths to decode to (phones need more pixels).
    void setSizes(int avatar, int previewW, int fullW, int maxH);
    // Path of the downloaded file on disk, "" if not cached.
    std::string cachedFile(const std::string& url) const;
    void clearDisk();
    // Forgets everything that is loaded (graphics context lost, failed
    // pictures after a reload).
    void reset();
    void forgetFailed();
    bool failed(const std::string& url, ImageClass cls) const;
    // Bump when a size became known (layouts depending on it are stale).
    int sizeVersion() const { return sizeVersion_; }

private:
    void evict();
    void request(ImageEntry* e, const std::string& key, const std::string& url, ImageClass cls);
    SDL_Renderer* renderer_;
    Jobs& jobs_;
    size_t budget_;
    size_t used_ = 0;
    uint64_t frameNo_ = 0;
    int pending_ = 0;
    int sizeVersion_ = 0;
    std::unordered_map<std::string, std::unique_ptr<ImageEntry>> entries_;
    std::unordered_map<std::string, std::pair<int, int>> sizes_;
    std::shared_ptr<std::atomic<bool>> alive_;
    std::shared_ptr<std::atomic<uint64_t>> currentFrame_;
    std::string diskDir_;
    size_t diskMax_ = 0;
    int avatar_ = 48, previewW_ = 608, fullW_ = 1280, maxH_ = 6144;
    std::shared_ptr<std::atomic<long long>> diskWritten_ = std::make_shared<std::atomic<long long>>(0);
};

namespace diskcache {
std::string pathFor(const std::string& dir, const std::string& url);
bool read(const std::string& path, std::string& bytes);   // also refreshes the file time (LRU)
void write(const std::string& path, const std::string& bytes);
// Deletes the oldest files until the folder is below `keepBytes`.
void trim(const std::string& dir, size_t keepBytes, size_t* total = nullptr, int* files = nullptr);
} // namespace diskcache
