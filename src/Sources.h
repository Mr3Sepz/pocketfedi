// Feed sources. All network calls run on the API worker thread (one thread),
// so a source's cursor/session state needs no locking.
#pragma once

#include "Config.h"
#include "Model.h"

#include <memory>
#include <string>
#include <vector>

struct FetchResult {
    std::vector<PostPtr> posts;
    std::string error;
    bool end = false; // no more pages
};

struct ThreadResult {
    Thread thread;
    std::string error;
};

class Source {
public:
    virtual ~Source() = default;
    virtual Platform platform() const = 0;
    virtual std::string label() const = 0; // account / instance, for the status line
    // newer=false: first page (reset) / next older page.
    virtual FetchResult fetch(bool reset) = 0;
    virtual ThreadResult thread(const Post& post) = 0;
};

// Creates all sources enabled and configured in config.ini.
std::vector<std::unique_ptr<Source>> createSources(const Config& cfg, std::vector<std::string>& warnings);

// Exposed for tests: JSON -> Post conversion.
PostPtr mastodonStatus(const std::string& json, Platform p);
