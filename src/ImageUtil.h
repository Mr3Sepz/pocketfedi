// Decoded RGBA images and resampling.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct Rgba {
    int w = 0, h = 0;
    std::vector<uint8_t> px; // w*h*4, RGBA, straight alpha
    bool empty() const { return w <= 0 || h <= 0; }
};

// Area-average downscale (sharp text in memes) / bilinear upscale.
Rgba resize(const Rgba& src, int w, int h);

// Fits (w,h) into (maxW,maxH) keeping the aspect ratio; never enlarges.
void fitInto(int w, int h, int maxW, int maxH, int& outW, int& outH);

struct DecodedImage {
    std::vector<Rgba> frames;
    std::vector<int> delaysMs; // per frame, animations only
    int sourceW = 0, sourceH = 0;
    std::string error;
    bool ok() const { return !frames.empty(); }
};

// Decodes JPEG, PNG, BMP, GIF (animated), WebP (animated). Every frame is
// scaled so that it fits into maxW x maxH; animations are limited to
// maxBytes in total (frames are scaled down further or dropped).
DecodedImage decodeImage(const std::string& bytes, int maxW, int maxH, size_t maxBytes);
