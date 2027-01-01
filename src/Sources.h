// Feed sources. All network calls of a source run on its own API thread, so a
// source's cursor/session state needs no locking and a slow server does not
// hold up the others.
#pragma once

#include "Config.h"
#include "Model.h"

#include <memory>
#include <mutex>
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
    int scanned = 0;        // searchIn: posts read so far
    std::time_t oldest = 0; // ... and the date of the last one
};

// What a search looks for.
enum class Find { All, Posts, Accounts, Tags, Communities };

// Period of the "best of" lists: up to now, or between two dates.
struct Period {
    enum Kind { Hours6, Day, Week, Month, Year, All, Custom };
    Kind kind = Week;
    std::time_t from = 0, to = 0; // Custom only; to = first second after it, 0 = open
    Period(Kind k = Week) : kind(k) {}
    static Period between(std::time_t from, std::time_t to) {
        Period p(Custom);
        p.from = from;
        p.to = to;
        return p;
    }
    bool operator==(const Period& o) const { return kind == o.kind && from == o.from && to == o.to; }
    bool operator!=(const Period& o) const { return !(*this == o); }
    std::time_t since(std::time_t now = std::time(nullptr)) const { // 0 = no limit
        switch (kind) {
        case Hours6: return now - 6 * 3600L;
        case Day: return now - 24 * 3600L;
        case Week: return now - 7 * 86400L;
        case Month: return now - 30 * 86400L;
        case Year: return now - 365 * 86400L;
        case All: return 0;
        case Custom: return from;
        }
        return 0;
    }
    std::time_t until() const { return kind == Custom ? to : 0; } // 0 = now
    bool contains(std::time_t t, std::time_t now = std::time(nullptr)) const { return t >= since(now) && (until() == 0 || t < until()); }
};

// Wish for popular posts in a search instead of the newest ones.
struct Ranking {
    bool hot = false; // popular and fresh; otherwise the best of the period
    Period period = Period::Week;
    std::time_t since() const { return hot ? std::time(nullptr) - 7 * 86400L : period.since(); } // 0 = no limit
    std::time_t until() const { return hot ? 0 : period.until(); }
};

enum class Action { Like, Boost, Upvote, Downvote, Bookmark };

// A picture to upload with a new post (already scaled down, no metadata).
struct Attachment {
    std::string path;
    std::string mime = "image/jpeg";
    std::string alt;
    int width = 0, height = 0;
};

// Login sessions (Bluesky/Lemmy tokens, own account ids), kept in
// sessions.ini so that the app does not log in again on every start.
// Used by all API threads.
class SessionStore {
public:
    explicit SessionStore(std::string path);
    std::string get(const std::string& section, const std::string& key) const;
    void put(const std::string& section, const std::vector<std::pair<std::string, std::string>>& values);
    void erase(const std::string& section);

private:
    void save() const;
    mutable std::mutex m_;
    std::string path_;
    Config data_;
};

// A new post or a reply.
struct Compose {
    std::string text;
    std::string title;      // Lemmy: post title (new post in a community)
    PostPtr replyTo;        // reply target (post or Lemmy comment)
    PostPtr community;      // Lemmy: new post in this community (numericId)
    std::string visibility = "public"; // Mastodon/Pixelfed: public, unlisted, private, direct
    std::string contentWarning;        // Mastodon/Pixelfed
    bool sensitive = false;            // pictures hidden behind a warning (Mastodon, Lemmy NSFW)
    std::vector<Attachment> media;
    std::string idempotency; // Mastodon: protects against double posting
};

struct ComposeCaps {
    bool post = false;      // new top-level posts
    bool reply = false;
    int maxChars = 500;
    int maxImages = 0;
    bool needsImage = false; // Pixelfed: new posts only with a picture
    bool visibility = false, contentWarning = false;
};

class Source {
public:
    virtual ~Source() = default;
    std::string section; // config section, e.g. "mastodon" or "mastodon 2"
    std::string name;    // optional display name (name = ... in the section)
    std::shared_ptr<SessionStore> sessions; // may be null (tests, demo)
    // Own name after a successful selfRef(), e.g. "@me@server".
    virtual std::string accountName() const { return ""; }
    std::string displayName() const { return name.empty() ? label() : name; }
    virtual Platform platform() const = 0;
    virtual std::string label() const = 0; // account / instance, for the status line
    // newer=false: first page (reset) / next older page.
    virtual FetchResult fetch(bool reset) = 0;
    // One page of the search for the best posts of a period. ranked(): the
    // server sorts by popularity. Otherwise this is the timeline in big pages,
    // newest first, and the caller chooses; at most bestPages() are read.
    // Independent of fetch(), all state is in the cursor.
    virtual FetchResult best(Period p, PageCursor& c) = 0;
    virtual bool ranked() const { return false; }
    virtual int bestPages() const { return 20; }
    // Pages of a ranking by the server. More when it cannot search by date and
    // the caller has to pick out the posts between two days.
    virtual int rankedPages(const Period& p) const { return 2; }
    virtual ThreadResult thread(const Post& post) = 0;

    // Profile: first page starts with an ItemKind::Account header item.
    // ref = Author::id or a mention href / handle.
    virtual FetchResult profile(const std::string& ref, PageCursor& c) = 0;
    // Hashtag timeline (without '#'). Default: not supported.
    // best: popular posts, as far as the server can sort (see ranksSearch).
    virtual FetchResult tag(const std::string& tag, PageCursor& c, const Ranking* best = nullptr) {
        FetchResult r;
        r.end = true;
        return r;
    }
    virtual bool supportsTags() const { return false; }
    // Followed hashtags. follow() takes the row made by tagInfo().
    virtual bool canFollowTags() const { return false; }
    virtual PostPtr tagInfo(const std::string& tag) { return nullptr; }
    virtual FetchResult followedTags(PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
    // Mastodon puts posts with followed hashtags into the timeline. Bluesky
    // has no such thing: there the app keeps the list (any thread) and adds
    // the posts of a time span itself (until = 0: up to now).
    virtual std::vector<std::string> localTags() const { return {}; }
    virtual FetchResult tagPosts(std::time_t since, std::time_t until, bool top) { return {}; }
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

    // --- Stage 5: writing and social graph (all on the API thread)
    virtual ComposeCaps composeCaps() const { return {}; }
    // Sends the post; `created` is the new post (built locally if the
    // server's answer can't be parsed). Returns an error text or "".
    virtual std::string publish(const Compose& c, PostPtr& created) {
        return "nicht unterst\xC3\xBCtzt";
    }
    // Deletes an own post/comment.
    virtual std::string remove(const Post& p) { return "nicht unterst\xC3\xBCtzt"; }
    virtual std::string votePoll(Post& p, const std::vector<int>& choices) { return "nicht unterst\xC3\xBCtzt"; }
    // Search for one kind of thing, with paging. All = search().
    virtual FetchResult find(const std::string& query, Find what, PageCursor& c, const Ranking* best = nullptr) {
        if (what == Find::All) return search(query);
        FetchResult r;
        r.end = true;
        return r;
    }
    // Posts of one account (or Lemmy community) that contain the words.
    // Without a search on the server the posts are read one page after the
    // other: then the cursor says how far it got.
    virtual FetchResult searchIn(const Post& who, const std::string& q, const Period& when, PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
    // Does the server sort found posts by popularity? Otherwise the caller
    // reads several pages and chooses.
    virtual bool ranksSearch() const { return false; }
    virtual bool canFind(Find what) const { return what != Find::Communities; }
    // Host name of the server.
    virtual std::string server() const { return label(); }
    // Popular hashtags or communities to choose one at random from.
    virtual FetchResult popular(unsigned roll) { return {}; }
    // Mastodon: hashtags that are popular today.
    virtual FetchResult trendingTags(PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
    // Lemmy: communities; listing = Subscribed, Local or All (by size).
    virtual FetchResult communities(PageCursor& c, const std::string& listing = "Subscribed") {
        FetchResult r;
        r.end = true;
        return r;
    }
    // Saved posts.
    virtual FetchResult bookmarks(PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
    // Own profile reference (for profile()); "" + error if not logged in.
    virtual std::string selfRef(std::string& error) {
        error = "nicht angemeldet";
        return "";
    }
    // Accounts the profile follows (followers=false) or its followers.
    virtual FetchResult follows(const std::string& ref, bool followers, PageCursor& c) {
        FetchResult r;
        r.error = "nicht unterst\xC3\xBCtzt";
        r.end = true;
        return r;
    }
    // Follow/unfollow an account, subscribe to a Lemmy community.
    virtual std::string follow(Post& account, bool on) { return "nicht unterst\xC3\xBCtzt"; }
    virtual bool supportsFollowLists() const { return false; }
    virtual FetchResult notifications(PageCursor& c) {
        FetchResult r;
        r.end = true;
        return r;
    }
};

// Creates all sources enabled and configured in config.ini.
std::vector<std::unique_ptr<Source>> createSources(const Config& cfg, std::vector<std::string>& warnings,
                                                   std::shared_ptr<SessionStore> sessions = nullptr);

// Mastodon/Pixelfed browser login (OAuth). Blocking calls (API thread).
struct OAuthApp {
    std::string base, clientId, clientSecret, redirect;
    bool pixelfed = false;
};
std::string cleanInstance(const std::string& input); // "@me@host", "host/", "https://host" -> "https://host"
std::string oauthRegister(const std::string& base, const std::string& redirect, OAuthApp& app); // error or ""
std::string oauthAuthorizeUrl(const OAuthApp& app, const std::string& state);
std::string oauthToken(const OAuthApp& app, const std::string& code, std::string& token);

// Exposed for tests: JSON -> Post conversion.
PostPtr mastodonStatus(const std::string& json, Platform p);
