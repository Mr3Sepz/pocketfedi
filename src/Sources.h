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

// Paging state for profile / hashtag / community lists (owned by the view,
// only touched on the API thread while a request runs).
struct PageCursor {
    std::string value;
    std::string resolved; // e.g. Mastodon account id found by a lookup
    int page = 1;
    bool started = false;
};

enum class Action { Like, Boost, Upvote, Downvote };

class Source {
public:
    virtual ~Source() = default;
    std::string section; // config section, e.g. "mastodon" or "mastodon 2"
    std::string name;    // optional display name (name = ... in the section)
    std::string displayName() const { return name.empty() ? label() : name; }
    virtual Platform platform() const = 0;
    virtual std::string label() const = 0; // account / instance, for the status line
    // newer=false: first page (reset) / next older page.
    virtual FetchResult fetch(bool reset) = 0;
    virtual ThreadResult thread(const Post& post) = 0;

    // Profile: first page starts with an ItemKind::Account header item.
    // ref = Author::id or a mention href / handle.
    virtual FetchResult profile(const std::string& ref, PageCursor& c) = 0;
    // Hashtag timeline (without '#'). Default: not supported.
    virtual FetchResult tag(const std::string& tag, PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
    virtual bool supportsTags() const { return false; }
    // Lemmy community timeline (name@host).
    virtual FetchResult community(const std::string& name, PageCursor& c) {
        FetchResult r;
        r.error = "nicht unterst\xC3\xBCtzt";
        r.end = true;
        return r;
    }
    // Search: accounts, tags/communities and posts in one result.
    virtual FetchResult search(const std::string& query) = 0;
    // Like/boost/vote; on=false undoes. Updates the post's counters/state
    // in `p` (a copy, applied by the caller). Returns an error text or "".
    virtual std::string act(Post& p, Action a, bool on) = 0;
    virtual bool canAct() const = 0; // logged in with write access
};

// Creates all sources enabled and configured in config.ini.
std::vector<std::unique_ptr<Source>> createSources(const Config& cfg, std::vector<std::string>& warnings);

// Exposed for tests: JSON -> Post conversion.
PostPtr mastodonStatus(const std::string& json, Platform p);
