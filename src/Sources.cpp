#include "Sources.h"

#include "Http.h"
#include "RichTextParse.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <chrono>
#include <thread>
#include <functional>
#include <map>
#include <set>
#include <cstring>

using nlohmann::json;

// ------------------------------------------------------------ sessions.ini

SessionStore::SessionStore(std::string path) : path_(std::move(path)) {
    std::string ignored;
    data_.load(path_, ignored);
}
std::string SessionStore::get(const std::string& section, const std::string& key) const {
    std::lock_guard<std::mutex> lock(m_);
    return data_.get(section, key);
}
void SessionStore::put(const std::string& section, const std::vector<std::pair<std::string, std::string>>& values) {
    std::lock_guard<std::mutex> lock(m_);
    for (const auto& v : values) data_.set(section, v.first, v.second);
    save();
}
void SessionStore::erase(const std::string& section) {
    std::lock_guard<std::mutex> lock(m_);
    data_.erase(section);
    save();
}
void SessionStore::save() const {
    std::string err;
    if (!data_.save(path_, "; Anmeldesitzungen, von pocketfedi geschrieben - nicht weitergeben", err))
        std::fprintf(stderr, "sessions: %s\n", err.c_str());
}

namespace {

// ------------------------------------------------------------ JSON helpers

std::string str(const json& j, const char* key) {
    if (!j.is_object()) return "";
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}
long long num(const json& j, const char* key) {
    if (!j.is_object()) return 0;
    auto it = j.find(key);
    if (it == j.end()) return 0;
    if (it->is_number()) return it->get<long long>();
    if (it->is_string()) return std::atoll(it->get<std::string>().c_str());
    return 0;
}
bool flag(const json& j, const char* key) {
    if (!j.is_object()) return false;
    auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}
const json& obj(const json& j, const char* key) {
    static const json null;
    if (!j.is_object()) return null;
    auto it = j.find(key);
    return it == j.end() ? null : *it;
}

std::string hostOf(const std::string& url) {
    size_t p = url.find("://");
    size_t s = p == std::string::npos ? 0 : p + 3;
    size_t e = url.find('/', s);
    return url.substr(s, e == std::string::npos ? std::string::npos : e - s);
}

std::string stripSlash(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    if (!s.empty() && s.find("://") == std::string::npos) s = "https://" + s;
    return s;
}

std::string nowIso() {
    std::time_t t = std::time(nullptr) + http::clockOffset();
    std::tm tm{};
    gmtime_r(&t, &tm);
    char b[40];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
    return b;
}

// Mastodon paging: next "max_id" from the Link header (rel="next").
std::string linkNextMaxId(const std::string& link) {
    size_t rel = link.find("rel=\"next\"");
    if (rel == std::string::npos) return "";
    size_t lt = link.rfind('<', rel);
    size_t gt = link.find('>', lt);
    if (lt == std::string::npos || gt == std::string::npos) return "";
    std::string url = link.substr(lt + 1, gt - lt - 1);
    size_t m = url.find("max_id=");
    if (m == std::string::npos) return "";
    std::string v = url.substr(m + 7);
    return v.substr(0, v.find('&'));
}

// Builds a post locally when the server's answer to a new post cannot be
// parsed (e.g. demo mode): shown right away, correct after the next reload.
PostPtr localPost(Platform p, const Author& a, const std::string& text) {
    auto post = std::make_shared<Post>();
    post->platform = p;
    post->id = "local-" + std::to_string(std::time(nullptr));
    post->author = a;
    post->body = parseFacets(text, json());
    post->createdAt = post->sortTime = std::time(nullptr);
    post->hasScore = p == Platform::Lemmy;
    return post;
}

bool readAll(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return !out.empty();
}

// Custom emoji (":blobcat:") in names are removed, in texts they become
// spans that the UI draws as small pictures.
using EmojiMap = std::map<std::string, std::string>;
EmojiMap emojiMap(const json& list) {
    EmojiMap m;
    if (list.is_array())
        for (const auto& e : list) {
            std::string code = str(e, "shortcode"), url = str(e, "static_url");
            if (url.empty()) url = str(e, "url");
            if (!code.empty() && !url.empty()) m[":" + code + ":"] = url;
        }
    return m;
}
std::string stripEmojis(std::string name, const json& list) {
    if (list.is_array())
        for (const auto& e : list) {
            std::string code = ":" + str(e, "shortcode") + ":";
            size_t p;
            while (code.size() > 2 && (p = name.find(code)) != std::string::npos) name.erase(p, code.size());
        }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(0, 1);
    return name;
}
void applyEmojis(RichText& rt, const json& list) {
    EmojiMap m = emojiMap(list);
    if (m.empty()) return;
    for (Block& b : rt.blocks) {
        std::vector<Span> out;
        for (const Span& sp : b.spans) {
            std::string rest = sp.text;
            for (;;) {
                size_t best = std::string::npos;
                const std::pair<const std::string, std::string>* hit = nullptr;
                for (const auto& e : m) {
                    size_t p = rest.find(e.first);
                    if (p < best) {
                        best = p;
                        hit = &e;
                    }
                }
                if (!hit) break;
                if (best > 0) out.push_back({rest.substr(0, best), sp.style, sp.href});
                out.push_back({hit->first, StyleEmoji, hit->second});
                rest.erase(0, best + hit->first.size());
            }
            if (!rest.empty()) out.push_back({rest, sp.style, sp.href});
        }
        b.spans = std::move(out);
    }
}

PostPtr header(ItemKind kind, Platform p) {
    auto h = std::make_shared<Post>();
    h->kind = kind;
    h->platform = p;
    // Header items stay above all posts when lists are sorted by time.
    h->sortTime = static_cast<std::time_t>(4102444800LL); // 2100-01-01
    return h;
}

bool parseJson(const HttpResponse& r, json& out, std::string& error) {
    if (!r.ok()) {
        if (r.status == 0) error = r.error.empty() ? "keine Verbindung" : r.error;
        else if (r.status == 429) error = "Zu viele Anfragen (HTTP 429). Dieses Konto pausiert, bitte sp\xC3\xA4ter neu laden";
        else if (r.status == 401 && r.body.find("incorrect_login") != std::string::npos) error = "Benutzername oder Passwort falsch";
        else if (r.status == 401 || r.status == 403) {
            error = "Zugang abgelehnt - bitte neu anmelden (HTTP " + std::to_string(r.status) + ")";
            if (r.body.find("scope") != std::string::npos || r.body.find("not allowed") != std::string::npos)
                error = "HTTP " + std::to_string(r.status) + ": Token ohne Schreibrecht (Berechtigungen pr\xC3\xBC" "fen)";
        }
        else {
            error = "HTTP " + std::to_string(r.status);
            json e = json::parse(r.body, nullptr, false);
            if (e.is_object()) {
                std::string m = str(e, "error_description");
                if (m.empty()) m = str(e, "message");
                if (m.empty()) m = str(e, "error");
                static const std::map<std::string, std::string> known = {
                    {"incorrect_login", "Benutzername oder Passwort falsch"},
                    {"missing_totp_token", "Zwei-Faktor-Code fehlt"},
                    {"incorrect_totp_token", "Zwei-Faktor-Code falsch"},
                    {"rate_limit_error", "zu viele Anfragen, bitte sp\xC3\xA4ter erneut"},
                    {"couldnt_find_community", "Community nicht gefunden"},
                    {"couldnt_find_person", "Person nicht gefunden"},
                    {"not_logged_in", "nicht angemeldet"},
                    {"This method requires an authenticated user", "Dieser Server zeigt das nur angemeldeten Konten"},
                };
                auto k = known.find(m);
                if (k != known.end()) error = k->second;
                else if (!m.empty()) error += ": " + m;
            }
        }
        return false;
    }
    out = json::parse(r.body, nullptr, false);
    if (out.is_discarded()) {
        error = "ungültige Antwort (kein JSON)";
        return false;
    }
    return true;
}

bool looksLikeImage(const std::string& url) {
    std::string u = url;
    size_t q = u.find('?');
    if (q != std::string::npos) u = u.substr(0, q);
    for (char& c : u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* ext : {".jpg", ".jpeg", ".png", ".gif", ".webp", ".avif", ".bmp"})
        if (u.size() > std::strlen(ext) && u.compare(u.size() - std::strlen(ext), std::strlen(ext), ext) == 0)
            return true;
    return false;
}
bool looksLikeVideo(const std::string& url) {
    std::string u = url.substr(0, url.find('?'));
    for (const char* ext : {".mp4", ".webm", ".mov", ".m3u8"})
        if (u.size() > std::strlen(ext) && u.compare(u.size() - std::strlen(ext), std::strlen(ext), ext) == 0)
            return true;
    return false;
}

// pict-rs (Lemmy's image server) can scale on the fly.
std::string pictrsThumb(const std::string& url, int size) {
    if (url.find("/pictrs/image/") == std::string::npos || url.find('?') != std::string::npos) return url;
    return url + "?thumbnail=" + std::to_string(size);
}

// ========================================================= Mastodon/Pixelfed

PostPtr parseMastodon(const json& j, Platform platform, const std::string& host) {
    if (!j.is_object()) return nullptr;
    auto p = std::make_shared<Post>();
    p->platform = platform;
    const json* s = &j;
    const json& reblog = obj(j, "reblog");
    p->cursorId = str(j, "id");
    p->sortTime = parseIsoTime(str(j, "created_at"));
    if (reblog.is_object()) {
        const json& by = obj(j, "account");
        p->boostedBy = stripEmojis(str(by, "display_name"), obj(by, "emojis"));
        if (p->boostedBy.empty()) p->boostedBy = str(by, "username");
        p->boostedById = "id:" + str(by, "id");
        s = &reblog;
    }
    const json& st = *s;
    p->id = str(st, "id");
    p->url = str(st, "url");
    if (p->url.empty()) p->url = str(st, "uri");
    p->createdAt = parseIsoTime(str(st, "created_at"));
    if (!p->sortTime) p->sortTime = p->createdAt;
    const json& acc = obj(st, "account");
    p->author.displayName = stripEmojis(str(acc, "display_name"), obj(acc, "emojis"));
    if (p->author.displayName.empty()) p->author.displayName = str(acc, "username");
    std::string acct = str(acc, "acct");
    if (acct.find('@') == std::string::npos && !host.empty()) acct += "@" + host;
    p->author.handle = "@" + acct;
    p->author.avatarUrl = str(acc, "avatar_static");
    if (p->author.avatarUrl.empty()) p->author.avatarUrl = str(acc, "avatar");
    p->author.id = "id:" + str(acc, "id");
    p->liked = flag(st, "favourited");
    p->boosted = flag(st, "reblogged");

    std::vector<std::string> inlineImages;
    p->body = parseHtml(str(st, "content"), &inlineImages);
    applyEmojis(p->body, obj(st, "emojis"));
    p->contentWarning = stripEmojis(decodeEntities(str(st, "spoiler_text")), obj(st, "emojis"));
    p->visibility = str(st, "visibility");
    p->bookmarked = flag(st, "bookmarked");
    for (const auto& m : obj(st, "mentions")) {
        std::string h = str(m, "acct");
        if (h.find('@') == std::string::npos && !host.empty()) h += "@" + host;
        p->mentions.push_back({str(m, "id"), "@" + h});
        // Mentions in the text open the profile directly, without a search.
        std::string mu = str(m, "url");
        for (Block& b : p->body.blocks)
            for (Span& sp : b.spans)
                if ((sp.style & StyleMention) && !mu.empty() && sp.href == mu) sp.href = "id:" + str(m, "id");
    }
    const json& poll = obj(st, "poll");
    if (poll.is_object()) {
        p->poll = std::make_shared<Poll>();
        Poll& q = *p->poll;
        q.id = str(poll, "id");
        q.multiple = flag(poll, "multiple");
        q.expired = flag(poll, "expired");
        q.voted = flag(poll, "voted");
        q.expiresAt = parseIsoTime(str(poll, "expires_at"));
        q.votes = static_cast<int>(num(poll, "votes_count"));
        for (const auto& o : obj(poll, "options"))
            q.options.push_back({stripEmojis(str(o, "title"), obj(poll, "emojis")), static_cast<int>(num(o, "votes_count")), false});
        for (const auto& v : obj(poll, "own_votes"))
            if (v.is_number_integer() && v.get<int>() >= 0 && v.get<size_t>() < q.options.size())
                q.options[v.get<size_t>()].mine = true;
    }
    p->sensitive = flag(st, "sensitive");
    p->parentId = str(st, "in_reply_to_id");
    std::string replyAcc = str(st, "in_reply_to_account_id");
    if (!replyAcc.empty()) {
        for (const auto& m : obj(st, "mentions")) {
            if (str(m, "id") == replyAcc) p->replyTo = "@" + str(m, "acct");
        }
        if (p->replyTo.empty() && replyAcc == str(acc, "id")) p->replyTo = "Thread";
        if (p->replyTo.empty()) p->replyTo = "Antwort";
    }

    for (const auto& m : obj(st, "media_attachments")) {
        Media media;
        std::string type = str(m, "type");
        media.kind = type == "image" ? MediaKind::Image : type == "video" ? MediaKind::Video
                   : type == "gifv" ? MediaKind::Gifv : type == "audio" ? MediaKind::Audio : MediaKind::Unknown;
        media.previewUrl = str(m, "preview_url");
        media.fullUrl = str(m, "url");
        if (media.fullUrl.empty()) media.fullUrl = str(m, "remote_url");
        if (media.previewUrl.empty()) media.previewUrl = media.fullUrl;
        // Videos: "url" is the mp4 (played by libmpv), images show the preview.
        if (media.kind == MediaKind::Video || media.kind == MediaKind::Gifv || media.kind == MediaKind::Audio)
            media.videoUrl = media.fullUrl;
        if (media.kind != MediaKind::Image) media.fullUrl = media.previewUrl;
        media.alt = str(m, "description");
        const json& meta = obj(m, "meta");
        const json& dims = obj(meta, "original").is_object() ? obj(meta, "original") : obj(meta, "small");
        media.width = static_cast<int>(num(dims, "width"));
        media.height = static_cast<int>(num(dims, "height"));
        if (media.kind == MediaKind::Unknown && looksLikeImage(media.fullUrl)) media.kind = MediaKind::Image;
        if (!media.previewUrl.empty()) p->media.push_back(media);
    }
    for (const std::string& u : inlineImages) {
        Media m;
        m.previewUrl = m.fullUrl = u;
        p->media.push_back(m);
    }
    const json& card = obj(st, "card");
    if (card.is_object() && p->media.empty()) {
        p->card.url = str(card, "url");
        p->card.title = decodeEntities(str(card, "title"));
        p->card.description = decodeEntities(str(card, "description"));
        p->card.imageUrl = str(card, "image");
    }
    // Mastodon 4.4+ quotes
    const json& quote = obj(st, "quote");
    if (quote.is_object()) {
        const json& qs = obj(quote, "quoted_status");
        if (qs.is_object()) p->quote = parseMastodon(qs, platform, host);
    }
    p->replies = static_cast<int>(num(st, "replies_count"));
    p->boosts = static_cast<int>(num(st, "reblogs_count"));
    p->likes = static_cast<int>(num(st, "favourites_count"));
    return p;
}

PostPtr parseMastodonAccount(const json& acc, Platform platform, const std::string& host) {
    if (!acc.is_object()) return nullptr;
    PostPtr a = header(ItemKind::Account, platform);
    a->id = str(acc, "id");
    a->author.id = "id:" + a->id;
    a->author.displayName = stripEmojis(str(acc, "display_name"), obj(acc, "emojis"));
    if (a->author.displayName.empty()) a->author.displayName = str(acc, "username");
    std::string acct = str(acc, "acct");
    if (acct.find('@') == std::string::npos && !host.empty()) acct += "@" + host;
    a->author.handle = "@" + acct;
    a->author.avatarUrl = str(acc, "avatar_static");
    a->bannerUrl = str(acc, "header_static");
    if (a->bannerUrl.find("missing.png") != std::string::npos) a->bannerUrl.clear();
    a->body = parseHtml(str(acc, "note"));
    applyEmojis(a->body, obj(acc, "emojis"));
    a->followers = static_cast<int>(num(acc, "followers_count"));
    a->following = static_cast<int>(num(acc, "following_count"));
    a->postsCount = static_cast<int>(num(acc, "statuses_count"));
    a->url = str(acc, "url");
    a->lastActive = parseIsoTime(str(acc, "last_status_at").empty() ? "" : str(acc, "last_status_at").substr(0, 10) + "T12:00:00Z");
    for (const auto& f : obj(acc, "fields")) { // web sites that link back to the profile
        if (str(f, "verified_at").empty()) continue;
        const std::string v = str(f, "value");
        size_t h = v.find("href=\"");
        if (h == std::string::npos) continue;
        std::string site = hostOf(v.substr(h + 6, v.find('"', h + 6) - h - 6));
        if (site.compare(0, 4, "www.") == 0) site.erase(0, 4);
        if (!site.empty() && (" " + a->verified + " ").find(" " + site + " ") == std::string::npos) a->verified += (a->verified.empty() ? "" : " ") + site;
    }
    return a;
}

// Does the text of a post contain all words? Upper and lower case are the same.
std::string foldCase(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) s[i] = static_cast<char>(std::tolower(c));
        else if (c == 0xC3 && i + 1 < s.size()) { // Ä -> ä etc.
            unsigned char d = static_cast<unsigned char>(s[i + 1]);
            if (d >= 0x80 && d <= 0x9E && d != 0x97) s[i + 1] = static_cast<char>(d + 0x20);
            ++i;
        }
    }
    return s;
}
bool containsWords(const Post& p, const std::string& q) {
    std::string text = p.title + " " + p.contentWarning + " " + p.body.plain() + " " + p.card.title + " " + p.card.description;
    for (const Media& m : p.media) text += " " + m.alt;
    text = foldCase(text);
    std::istringstream words(foldCase(q));
    for (std::string w; words >> w;)
        if (text.find(w) == std::string::npos) return false;
    return true;
}

class MastodonSource : public Source {
public:
    MastodonSource(Platform p, std::string instance, std::string token, std::string timeline)
        : platform_(p), base_(stripSlash(instance)), token_(std::move(token)), timeline_(std::move(timeline)) {
        host_ = hostOf(base_);
    }
    Platform platform() const override { return platform_; }
    std::string label() const override { return host_; }
    std::string accountName() const override { return self_.handle; }

    // Marks own posts and drops the own handle from the list of mentions.
    PostPtr parseMastodon(const json& j, Platform pl, const std::string& host) {
        PostPtr p = ::parseMastodon(j, pl, host);
        if (p && !selfId_.empty()) {
            p->isSelf = p->author.id == "id:" + selfId_;
            for (size_t i = p->mentions.size(); i-- > 0;)
                if (p->mentions[i].first == selfId_) p->mentions.erase(p->mentions.begin() + static_cast<long>(i));
        }
        return p;
    }
    void restore() {
        if (sessions && selfId_.empty() && !token_.empty()) selfId_ = sessions->get(section, "self_id");
    }

    FetchResult fetch(bool reset) override {
        if (reset) maxId_.clear();
        return timeline(maxId_, 30);
    }
    // Mastodon keeps the newest 800 posts of a home timeline: 20 pages.
    FetchResult best(Period p, PageCursor& c) override {
        jumpTo(p.until(), c);
        return timeline(c.value, 40);
    }
    // Mastodon's ids contain the time (ms << 16). Starts reading at a date
    // instead of today.
    static std::string idAt(std::time_t t) { return std::to_string((static_cast<unsigned long long>(t) * 1000ULL) << 16); }
    void jumpTo(std::time_t until, PageCursor& c) const {
        if (until > 0 && platform_ == Platform::Mastodon && c.value.empty()) c.value = idAt(until);
    }

    FetchResult timeline(std::string& maxId, int limit) {
        FetchResult r;
        restore();
        if (!token_.empty() && selfId_.empty()) {
            std::string ignored;
            selfRef(ignored);
        }
        std::string path = "/api/v1/timelines/home";
        if (timeline_ == "local") path = "/api/v1/timelines/public?local=true";
        else if (timeline_ == "public") path = "/api/v1/timelines/public";
        else if (token_.empty()) path = "/api/v1/timelines/public?local=true";
        std::string url = base_ + path + (path.find('?') == std::string::npos ? "?" : "&") + "limit=" + std::to_string(limit);
        if (!maxId.empty()) url += "&max_id=" + maxId;
        json j;
        if (!parseJson(http::get(url, auth()), j, r.error)) return r;
        if (!j.is_array()) {
            r.error = "unerwartete Antwort";
            return r;
        }
        for (const auto& s : j) {
            PostPtr p = parseMastodon(s, platform_, host_);
            if (!p) continue;
            maxId = p->cursorId;
            r.posts.push_back(p);
        }
        r.end = j.empty();
        return r;
    }

    ThreadResult thread(const Post& post) override {
        ThreadResult r;
        json root, ctx;
        if (!parseJson(http::get(base_ + "/api/v1/statuses/" + post.id, auth()), root, r.error)) return r;
        r.thread.root = parseMastodon(root, platform_, host_);
        if (!parseJson(http::get(base_ + "/api/v1/statuses/" + post.id + "/context", auth()), ctx, r.error))
            return r;
        for (const auto& s : obj(ctx, "ancestors"))
            if (PostPtr p = parseMastodon(s, platform_, host_)) r.thread.ancestors.push_back(p);
        std::map<std::string, int> depth;
        depth[post.id] = 0;
        for (const auto& s : obj(ctx, "descendants")) {
            PostPtr p = parseMastodon(s, platform_, host_);
            if (!p) continue;
            auto it = depth.find(p->parentId);
            p->depth = it == depth.end() ? 1 : it->second + 1;
            depth[p->id] = p->depth;
            r.thread.replies.push_back(p);
        }
        return r;
    }

    // Mention URL, @user@host or "id:123" -> local account id.
    std::string resolveAccount(const std::string& ref, std::string& error) {
        if (ref.compare(0, 3, "id:") == 0) return ref.substr(3);
        json j;
        std::string q = ref[0] == '@' ? ref.substr(1) : ref;
        if (!parseJson(http::get(base_ + "/api/v2/search?type=accounts&limit=1&resolve=" +
                                     std::string(token_.empty() ? "false" : "true") + "&q=" + http::urlEncode(q),
                                 auth()),
                       j, error))
            return "";
        const json& accs = obj(j, "accounts");
        if (!accs.is_array() || accs.empty()) {
            error = "Profil nicht gefunden";
            return "";
        }
        return str(accs[0], "id");
    }

    FetchResult profile(const std::string& ref, PageCursor& c) override {
        FetchResult r;
        if (c.resolved.empty()) {
            c.resolved = resolveAccount(ref, r.error);
            if (c.resolved.empty()) {
                r.end = true;
                return r;
            }
        }
        if (!c.started) {
            json acc;
            if (!parseJson(http::get(base_ + "/api/v1/accounts/" + c.resolved, auth()), acc, r.error)) return r;
            if (PostPtr h = parseMastodonAccount(acc, platform_, host_)) {
                if (!token_.empty()) {
                    std::string ignored;
                    selfRef(ignored);
                    h->isSelf = h->id == selfId_;
                    json rel;
                    if (!h->isSelf &&
                        parseJson(http::get(base_ + "/api/v1/accounts/relationships?id[]=" + h->id, auth()), rel, ignored) &&
                        rel.is_array() && !rel.empty()) {
                        h->iFollow = flag(rel[0], "following") || flag(rel[0], "requested");
                        h->followRef = flag(rel[0], "requested") ? "requested" : "";
                        h->followedBy = flag(rel[0], "followed_by");
                    }
                }
                r.posts.push_back(h);
            }
            c.started = true;
        }
        std::string url = base_ + "/api/v1/accounts/" + c.resolved + "/statuses?limit=30";
        return statusPage(url, c, r);
    }

    bool supportsTags() const override { return true; }
    FetchResult tag(const std::string& tag, PageCursor& c, const Ranking* best) override {
        FetchResult r;
        c.started = true;
        if (best) jumpTo(best->until(), c);
        return statusPage(base_ + "/api/v1/timelines/tag/" + http::urlEncode(tag) + (best ? "?limit=40" : "?limit=30"), c, r);
    }

    FetchResult searchIn(const Post& who, const std::string& q, const Period& when, PageCursor& c) override {
        FetchResult r;
        // What the server finds itself goes back furthest, but only few
        // servers know all posts and not every account allows it.
        if (!c.started && !token_.empty() && platform_ == Platform::Mastodon && !q.empty()) {
            json j;
            std::string ignored, url = base_ + "/api/v2/search?type=statuses&limit=40&account_id=" + who.id + "&q=" + http::urlEncode(q);
            if (when.since() > 0) url += "&min_id=" + idAt(when.since());
            if (when.until() > 0) url += "&max_id=" + idAt(when.until());
            if (parseJson(http::get(url, auth()), j, ignored))
                for (const auto& st : obj(j, "statuses"))
                    if (PostPtr p = parseMastodon(st, platform_, host_); p && when.contains(p->createdAt)) r.posts.push_back(p);
        }
        c.started = true;
        jumpTo(when.until(), c);
        // The rest: read the posts of the account backwards, 200 per step.
        for (int i = 0; i < 5; ++i) {
            std::string url = base_ + "/api/v1/accounts/" + who.id + "/statuses?limit=40&exclude_reblogs=true";
            if (!c.value.empty()) url += "&max_id=" + c.value;
            json j;
            std::string error;
            if (!parseJson(http::get(url, auth()), j, error)) {
                if (i == 0) r.error = error;
                return r;
            }
            if (!j.is_array() || j.empty()) {
                r.end = true;
                return r;
            }
            for (const auto& st : j) {
                PostPtr p = parseMastodon(st, platform_, host_);
                if (!p) continue;
                c.value = str(st, "id");
                ++c.scanned;
                c.oldest = c.oldest ? std::min(c.oldest, p->createdAt) : p->createdAt;
                if (when.contains(p->createdAt) && containsWords(*p, q)) r.posts.push_back(p);
            }
            if (c.oldest && c.oldest < when.since()) { // everything from here on is too old
                r.end = true;
                return r;
            }
        }
        return r;
    }

    FetchResult search(const std::string& q) override {
        FetchResult r;
        json j;
        std::string url = base_ + "/api/v2/search?limit=10&resolve=" + std::string(token_.empty() ? "false" : "true") +
                          "&q=" + http::urlEncode(q);
        if (!parseJson(http::get(url, auth()), j, r.error)) return r;
        for (const auto& a : obj(j, "accounts"))
            if (PostPtr p = parseMastodonAccount(a, platform_, host_)) r.posts.push_back(p);
        for (const auto& t : obj(j, "hashtags")) r.posts.push_back(tagRow(t));
        for (const auto& st : obj(j, "statuses"))
            if (PostPtr p = parseMastodon(st, platform_, host_)) r.posts.push_back(p);
        r.end = true;
        return r;
    }

    PostPtr tagRow(const json& t) {
        PostPtr h = header(ItemKind::Tag, platform_);
        h->tagName = str(t, "name");
        h->id = "#" + h->tagName;
        int uses = 0;
        for (const auto& day : obj(t, "history")) uses += static_cast<int>(num(day, "uses"));
        h->postsCount = uses;
        // Only sent to those who are logged in, Mastodon 4 and later.
        if (t.is_object() && t.contains("following")) h->iFollow = flag(t, "following");
        else h->followRef = "-";
        return h;
    }

    bool canFollowTags() const override { return !token_.empty(); }

    PostPtr tagInfo(const std::string& tag) override {
        json j;
        std::string error;
        if (!parseJson(http::get(base_ + "/api/v1/tags/" + http::urlEncode(tag), auth()), j, error)) j = json::object();
        PostPtr h = tagRow(j);
        h->tagName = tag;
        h->id = "#" + tag;
        h->followRef.clear(); // can be tried in any case
        return h;
    }

    FetchResult followedTags(PageCursor& c) override {
        FetchResult r;
        std::string url = base_ + "/api/v1/followed_tags?limit=100";
        if (!c.value.empty()) url += "&max_id=" + c.value;
        c.started = true;
        HttpResponse resp = http::get(url, auth());
        json j;
        if (!parseJson(resp, j, r.error)) return r;
        if (j.is_array())
            for (const auto& t : j) {
                PostPtr h = tagRow(t);
                h->iFollow = true;
                h->followRef.clear();
                h->sortTime -= c.page++;
                r.posts.push_back(h);
            }
        c.value = linkNextMaxId(resp.link);
        r.end = c.value.empty() || r.posts.empty();
        return r;
    }

    std::string followTag(Post& t, bool on) {
        json j;
        std::string error;
        HttpResponse resp = http::postJson(base_ + "/api/v1/tags/" + http::urlEncode(t.tagName) + (on ? "/follow" : "/unfollow"), "{}", auth());
        // Before Mastodon 4.1: "Duplicate record" when it is followed already.
        if (!(on && resp.status == 422 && resp.body.find("uplicate") != std::string::npos)) {
            if (resp.status == 404) return "Dieser Server kann Hashtags nicht folgen";
            if (!parseJson(resp, j, error)) return error;
        }
        t.iFollow = j.is_object() && j.contains("following") ? flag(j, "following") : on;
        return "";
    }

    FetchResult find(const std::string& q, Find what, PageCursor& c, const Ranking* best) override {
        if (what == Find::All) return search(q);
        FetchResult r;
        c.started = true;
        const int limit = best || what == Find::Accounts ? 40 : 20;
        std::string url = base_ + "/api/v2/search?type=" + (what == Find::Accounts ? "accounts" : what == Find::Tags ? "hashtags" : "statuses") +
                          "&limit=" + std::to_string(limit) + "&q=" + http::urlEncode(q);
        if (best && platform_ == Platform::Mastodon) { // only posts of the period
            if (best->since() > 0) url += "&min_id=" + idAt(best->since());
            if (best->until() > 0) url += "&max_id=" + idAt(best->until());
        }
        // Paging and looking on other servers need a login.
        if (!token_.empty()) url += c.page > 1 ? "&offset=" + std::to_string((c.page - 1) * limit) : "&resolve=true";
        json j;
        if (!parseJson(http::get(url, auth()), j, r.error)) return r;
        for (const auto& a : obj(j, "accounts"))
            if (PostPtr p = parseMastodonAccount(a, platform_, host_)) r.posts.push_back(p);
        for (const auto& t : obj(j, "hashtags")) r.posts.push_back(tagRow(t));
        for (const auto& st : obj(j, "statuses"))
            if (PostPtr p = parseMastodon(st, platform_, host_)) r.posts.push_back(p);
        ++c.page;
        r.end = token_.empty() || static_cast<int>(r.posts.size()) < limit;
        return r;
    }

    // Hashtags of today; Pixelfed has its own list.
    FetchResult popular(unsigned) override {
        if (platform_ != Platform::Pixelfed) {
            FetchResult all;
            for (int page = 0; page < 2; ++page) { // 20 at a time
                json j;
                std::string error;
                if (!parseJson(http::get(base_ + "/api/v1/trends/tags?limit=20&offset=" + std::to_string(page * 20), auth()), j, error)) {
                    if (page == 0) all.error = error;
                    break;
                }
                if (!j.is_array() || j.empty()) break;
                for (const auto& t : j) all.posts.push_back(tagRow(t));
            }
            return all;
        }
        FetchResult r;
        json j;
        if (parseJson(http::get(base_ + "/api/v1.1/discover/posts/hashtags", auth()), j, r.error) && j.is_array())
            for (const auto& t : j) addTag(r, str(t, "hashtag").empty() ? str(t, "name") : str(t, "hashtag"));
        // Some servers leave it empty: then the hashtags of popular pictures.
        if (r.posts.empty() && parseJson(http::get(base_ + "/api/v1.1/discover/posts/trending?range=monthly", auth()), j, r.error) && j.is_array())
            for (const auto& st : j)
                for (const auto& t : obj(st, "tags")) addTag(r, str(t, "name"));
        if (!r.posts.empty()) r.error.clear();
        return r;
    }

    void addTag(FetchResult& r, std::string name) {
        if (!name.empty() && name[0] == '#') name.erase(0, 1);
        if (name.empty()) return;
        PostPtr h = header(ItemKind::Tag, platform_);
        h->tagName = name;
        h->id = "#" + name;
        r.posts.push_back(h);
    }

    FetchResult trendingTags(PageCursor& c) override {
        FetchResult r;
        r.end = true;
        json j;
        if (!parseJson(http::get(base_ + "/api/v1/trends/tags?limit=20", auth()), j, r.error)) return r;
        int n = 0;
        if (j.is_array())
            for (const auto& t : j) {
                PostPtr h = tagRow(t);
                h->sortTime -= n++;
                r.posts.push_back(h);
            }
        return r;
    }

    ComposeCaps composeCaps() const override {
        ComposeCaps c;
        c.reply = !token_.empty();
        c.post = !token_.empty();
        c.maxChars = 500;
        c.maxImages = 4;
        c.visibility = c.contentWarning = true;
        if (platform_ == Platform::Pixelfed && !token_.empty()) {
            c.post = c.needsImage = true;
        }
        return c;
    }

    std::string remove(const Post& p) override {
        json j;
        std::string error;
        parseJson(http::sendJson("DELETE", base_ + "/api/v1/statuses/" + p.id, "", auth()), j, error);
        return error;
    }

    std::string votePoll(Post& p, const std::vector<int>& choices) override {
        if (!p.poll) return "keine Umfrage";
        json j;
        std::string error;
        json body = {{"choices", choices}};
        if (!parseJson(http::postJson(base_ + "/api/v1/polls/" + p.poll->id + "/votes", body.dump(), auth()), j, error))
            return error;
        auto q = std::make_shared<Poll>(*p.poll); // the list may still draw the old one
        q->voted = true;
        q->votes = std::max(q->votes + 1, static_cast<int>(num(j, "votes_count")));
        const json& opts = obj(j, "options");
        for (size_t i = 0; i < q->options.size(); ++i) {
            bool mine = std::find(choices.begin(), choices.end(), static_cast<int>(i)) != choices.end();
            q->options[i].mine = mine;
            if (opts.is_array() && i < opts.size()) q->options[i].votes = static_cast<int>(num(opts[i], "votes_count"));
            else if (mine) ++q->options[i].votes;
        }
        p.poll = q;
        return "";
    }

    FetchResult bookmarks(PageCursor& c) override {
        FetchResult r;
        if (token_.empty() || (c.started && c.value.empty())) {
            r.end = true;
            return r;
        }
        c.started = true;
        HttpResponse resp = http::get(base_ + "/api/v1/bookmarks?limit=30" + (c.value.empty() ? "" : "&max_id=" + c.value), auth());
        json j;
        if (!parseJson(resp, j, r.error)) return r;
        if (j.is_array())
            for (const auto& s : j)
                if (PostPtr p = parseMastodon(s, platform_, host_)) r.posts.push_back(p);
        c.value = linkNextMaxId(resp.link);
        r.end = c.value.empty();
        return r;
    }

    std::string selfRef(std::string& error) override {
        restore();
        if (!selfId_.empty()) return "id:" + selfId_;
        if (token_.empty()) {
            error = "kein Token in config.ini";
            return "";
        }
        json j;
        if (!parseJson(http::get(base_ + "/api/v1/accounts/verify_credentials", auth()), j, error)) return "";
        selfId_ = str(j, "id");
        if (PostPtr a = parseMastodonAccount(j, platform_, host_)) self_ = a->author;
        if (sessions && !selfId_.empty()) sessions->put(section, {{"self_id", selfId_}});
        return selfId_.empty() ? "" : "id:" + selfId_;
    }

    bool supportsFollowLists() const override { return true; }
    FetchResult follows(const std::string& ref, bool followers, PageCursor& c) override {
        FetchResult r;
        if (c.started && c.value.empty()) {
            r.end = true;
            return r;
        }
        if (c.resolved.empty()) {
            c.resolved = resolveAccount(ref, r.error);
            if (c.resolved.empty()) {
                r.end = true;
                return r;
            }
        }
        std::string url = base_ + "/api/v1/accounts/" + c.resolved + (followers ? "/followers" : "/following") + "?limit=40";
        if (!c.value.empty()) url += "&max_id=" + c.value;
        c.started = true;
        HttpResponse resp = http::get(url, auth());
        json j;
        if (!parseJson(resp, j, r.error)) return r;
        for (const auto& a : j) {
            if (PostPtr h = parseMastodonAccount(a, platform_, host_)) {
                h->sortTime -= c.page++; // keep the server's order
                r.posts.push_back(h);
            }
        }
        c.value = linkNextMaxId(resp.link);
        r.end = c.value.empty() || !j.is_array() || j.empty();
        return r;
    }

    std::string follow(Post& a, bool on) override {
        if (a.kind == ItemKind::Tag) return followTag(a, on);
        if (a.kind != ItemKind::Account) return "nicht unterst\xC3\xBCtzt";
        json j;
        std::string error;
        // From the media list: only the handle is known.
        const std::string id = a.id[0] == '@' ? resolveAccount(a.id, error) : a.id;
        if (id.empty()) return error;
        if (!parseJson(http::postJson(base_ + "/api/v1/accounts/" + id + (on ? "/follow" : "/unfollow"), "{}", auth()), j,
                       error))
            return error;
        a.iFollow = flag(j, "following") || flag(j, "requested") || (on && !j.contains("following"));
        a.followRef = flag(j, "requested") ? "requested" : "";
        if (!on) a.iFollow = false;
        return "";
    }

    FetchResult notifications(PageCursor& c) override {
        FetchResult r;
        if (token_.empty()) {
            r.end = true;
            return r;
        }
        std::string url = base_ + "/api/v1/notifications?limit=30";
        if (!c.value.empty()) url += "&max_id=" + c.value;
        c.started = true;
        json j;
        if (!parseJson(http::get(url, auth()), j, r.error)) return r;
        for (const auto& n : j) {
            std::string type = str(n, "type");
            const json& acc = obj(n, "account");
            std::string who = stripEmojis(str(acc, "display_name"), obj(acc, "emojis"));
            if (who.empty()) who = str(acc, "username");
            std::string line;
            if (type == "mention") line = "\xF0\x9F\x92\xAC " + who + " hat dich erw\xC3\xA4hnt";
            else if (type == "favourite") line = "\xE2\x99\xA5 " + who + " hat favorisiert";
            else if (type == "reblog") line = "\xE2\x87\x84 " + who + " hat geteilt";
            else if (type == "follow") line = "\xF0\x9F\x91\xA4 " + who + " folgt dir";
            else if (type == "follow_request") line = "\xF0\x9F\x91\xA4 " + who + " m\xC3\xB6" "chte dir folgen";
            else if (type == "status") line = "\xF0\x9F\x94\x94 " + who + " hat gepostet";
            else if (type == "update") line = "\xE2\x9C\x8F " + who + " hat bearbeitet";
            else if (type == "poll") line = "\xF0\x9F\x93\x8A Umfrage beendet";
            else line = "\xF0\x9F\x94\x94 " + type;
            PostPtr p = obj(n, "status").is_object() ? parseMastodon(obj(n, "status"), platform_, host_)
                                                      : parseMastodonAccount(acc, platform_, host_);
            if (!p) continue;
            p->notifLine = line;
            p->notifId = str(n, "id");
            p->sortTime = parseIsoTime(str(n, "created_at"));
            c.value = p->notifId;
            r.posts.push_back(p);
        }
        r.end = !j.is_array() || j.empty();
        return r;
    }

    std::string publish(const Compose& c, PostPtr& created) override {
        json body = {{"status", c.text}, {"visibility", c.visibility.empty() ? "public" : c.visibility}};
        if (c.replyTo) body["in_reply_to_id"] = c.replyTo->id;
        if (!c.contentWarning.empty()) body["spoiler_text"] = c.contentWarning;
        if (c.sensitive || !c.contentWarning.empty()) body["sensitive"] = true;
        if (!c.media.empty()) {
            json ids = json::array();
            for (const Attachment& a : c.media) {
                std::string id, err;
                if (!uploadMedia(a, id, err)) return "Bild hochladen: " + err;
                ids.push_back(id);
            }
            body["media_ids"] = ids;
        }
        std::vector<std::string> h = auth();
        if (!c.idempotency.empty()) h.push_back("Idempotency-Key: " + c.idempotency);
        json j;
        std::string error;
        if (!parseJson(http::postJson(base_ + "/api/v1/statuses", body.dump(), h), j, error)) return error;
        created = parseMastodon(j, platform_, host_);
        if (!created || created->id.empty()) {
            std::string ignored;
            selfRef(ignored);
            created = localPost(platform_, self_, c.text);
        }
        if (c.replyTo) {
            created->parentId = c.replyTo->id;
            created->depth = c.replyTo->depth + 1;
        }
        return "";
    }

    bool canAct() const override { return !token_.empty(); }
    std::string act(Post& p, Action a, bool on) override {
        std::string verb;
        if (a == Action::Like || a == Action::Upvote) verb = on ? "favourite" : "unfavourite";
        else if (a == Action::Boost) verb = on ? "reblog" : "unreblog";
        else if (a == Action::Bookmark) verb = on ? "bookmark" : "unbookmark";
        else return "nicht unterst\xC3\xBCtzt";
        json j;
        std::string error;
        if (!parseJson(http::postJson(base_ + "/api/v1/statuses/" + p.id + "/" + verb, "{}", auth()), j, error))
            return error;
        if (a == Action::Bookmark) p.bookmarked = on;
        else if (verb.find("favourite") != std::string::npos) {
            if (p.liked != on) p.likes += on ? 1 : -1;
            p.liked = on;
        } else {
            if (p.boosted != on) p.boosts += on ? 1 : -1;
            p.boosted = on;
        }
        return "";
    }

private:
    bool uploadMedia(const Attachment& a, std::string& id, std::string& error) {
        std::string bytes;
        if (!readAll(a.path, bytes)) {
            error = "Datei nicht lesbar";
            return false;
        }
        std::vector<std::pair<std::string, std::string>> fields;
        if (!a.alt.empty()) fields.push_back({"description", a.alt});
        std::string file = a.mime == "image/png" ? "bild.png" : "bild.jpg";
        json j;
        // Pixelfed only has the older v1 endpoint on many servers.
        bool v2 = platform_ == Platform::Mastodon;
        HttpResponse resp = http::postFile(base_ + (v2 ? "/api/v2/media" : "/api/v1/media"), fields, "file", file, a.mime, bytes, auth());
        if (v2 && resp.status == 404) resp = http::postFile(base_ + "/api/v1/media", fields, "file", file, a.mime, bytes, auth());
        if (!parseJson(resp, j, error)) return false;
        id = str(j, "id");
        if (id.empty() && num(j, "id") > 0) id = std::to_string(num(j, "id"));
        if (id.empty()) {
            error = "unerwartete Antwort";
            return false;
        }
        // 202: still processing (large pictures); wait a little.
        for (int i = 0; i < 10 && resp.status == 202; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1 + i / 3));
            resp = http::get(base_ + "/api/v1/media/" + id, auth());
            if (resp.status == 206) resp.status = 202;
        }
        return true;
    }
    FetchResult& statusPage(std::string url, PageCursor& c, FetchResult& r) {
        if (!c.value.empty()) url += "&max_id=" + c.value;
        json j;
        if (!parseJson(http::get(url, auth()), j, r.error)) return r;
        if (!j.is_array()) {
            r.error = "unerwartete Antwort";
            return r;
        }
        for (const auto& st : j) {
            PostPtr p = parseMastodon(st, platform_, host_);
            if (!p) continue;
            c.value = p->cursorId;
            r.posts.push_back(p);
        }
        r.end = j.empty();
        return r;
    }
    std::vector<std::string> auth() const {
        if (token_.empty()) return {};
        return {"Authorization: Bearer " + token_};
    }
    Platform platform_;
    std::string base_, host_, token_, timeline_, maxId_;
    std::string selfId_;
    Author self_;
};

// ================================================================ Bluesky

std::string bskyWebUrl(const std::string& uri, const std::string& handle) {
    size_t slash = uri.rfind('/');
    if (slash == std::string::npos) return "";
    return "https://bsky.app/profile/" + handle + "/post/" + uri.substr(slash + 1);
}

std::string smallAvatar(std::string url) {
    size_t p = url.find("/img/avatar/");
    if (p != std::string::npos) url.replace(p, 12, "/img/avatar_thumbnail/");
    return url;
}

void parseBskyEmbed(const json& e, Post& p, int nesting);

PostPtr bskyRecordPost(const json& rec, int nesting) {
    // app.bsky.embed.record#viewRecord
    auto q = std::make_shared<Post>();
    q->platform = Platform::Bluesky;
    q->id = str(rec, "uri");
    const json& a = obj(rec, "author");
    q->author.displayName = str(a, "displayName");
    q->author.handle = "@" + str(a, "handle");
    if (q->author.displayName.empty()) q->author.displayName = str(a, "handle");
    q->author.avatarUrl = smallAvatar(str(a, "avatar"));
    q->author.id = str(a, "did");
    const json& v = obj(rec, "value");
    q->body = parseFacets(str(v, "text"), obj(v, "facets"));
    q->createdAt = parseIsoTime(str(v, "createdAt"));
    q->url = bskyWebUrl(q->id, str(a, "handle"));
    if (nesting < 1) {
        for (const auto& e : obj(rec, "embeds")) parseBskyEmbed(e, *q, nesting + 1);
    }
    return q;
}

void parseBskyEmbed(const json& e, Post& p, int nesting) {
    std::string type = str(e, "$type");
    if (type == "app.bsky.embed.images#view") {
        for (const auto& im : obj(e, "images")) {
            Media m;
            m.previewUrl = str(im, "thumb");
            m.fullUrl = str(im, "fullsize");
            m.alt = str(im, "alt");
            const json& ar = obj(im, "aspectRatio");
            m.width = static_cast<int>(num(ar, "width"));
            m.height = static_cast<int>(num(ar, "height"));
            if (!m.previewUrl.empty()) p.media.push_back(m);
        }
    } else if (type == "app.bsky.embed.video#view") {
        Media m;
        m.kind = MediaKind::Video;
        m.previewUrl = m.fullUrl = str(e, "thumbnail");
        m.videoUrl = str(e, "playlist"); // HLS
        m.alt = str(e, "alt");
        const json& ar = obj(e, "aspectRatio");
        m.width = static_cast<int>(num(ar, "width"));
        m.height = static_cast<int>(num(ar, "height"));
        if (!m.previewUrl.empty()) p.media.push_back(m);
    } else if (type == "app.bsky.embed.external#view") {
        const json& x = obj(e, "external");
        std::string uri = str(x, "uri");
        // GIFs from Tenor arrive as external embeds pointing at the .gif
        if (looksLikeImage(uri) && uri.find(".gif") != std::string::npos) {
            Media m;
            m.kind = MediaKind::Image;
            m.previewUrl = str(x, "thumb").empty() ? uri : str(x, "thumb");
            m.fullUrl = uri;
            m.alt = str(x, "description");
            p.media.push_back(m);
        } else {
            p.card.url = uri;
            p.card.title = str(x, "title");
            p.card.description = str(x, "description");
            p.card.imageUrl = str(x, "thumb");
        }
    } else if (type == "app.bsky.embed.record#view") {
        const json& rec = obj(e, "record");
        std::string rt = str(rec, "$type");
        if (rt == "app.bsky.embed.record#viewRecord") {
            p.quote = bskyRecordPost(rec, nesting);
        } else if (rt == "app.bsky.embed.record#viewNotFound" || rt == "app.bsky.embed.record#viewBlocked" ||
                   rt == "app.bsky.embed.record#viewDetached") {
            auto q = std::make_shared<Post>();
            q->platform = Platform::Bluesky;
            Block b;
            b.spans.push_back({"[Zitierter Beitrag nicht verfügbar]", StyleItalic, ""});
            q->body.blocks.push_back(b);
            p.quote = q;
        }
        // feed generators, lists etc. are ignored
    } else if (type == "app.bsky.embed.recordWithMedia#view") {
        parseBskyEmbed(obj(e, "media"), p, nesting);
        const json& rec = obj(obj(e, "record"), "record");
        if (str(rec, "$type") == "app.bsky.embed.record#viewRecord") p.quote = bskyRecordPost(rec, nesting);
    }
}

bool bskySensitive(const json& labels) {
    for (const auto& l : labels) {
        std::string v = str(l, "val");
        if (v == "porn" || v == "sexual" || v == "nudity" || v == "graphic-media" || v == "gore") return true;
    }
    return false;
}

PostPtr parseBskyPost(const json& pv) {
    if (!pv.is_object() || !pv.contains("record")) return nullptr;
    auto p = std::make_shared<Post>();
    p->platform = Platform::Bluesky;
    p->id = str(pv, "uri");
    p->cid = str(pv, "cid");
    const json& a = obj(pv, "author");
    std::string handle = str(a, "handle");
    p->author.displayName = str(a, "displayName");
    if (p->author.displayName.empty()) p->author.displayName = handle;
    p->author.handle = "@" + handle;
    p->author.avatarUrl = smallAvatar(str(a, "avatar"));
    p->author.id = str(a, "did");
    const json& viewer = obj(pv, "viewer");
    p->bookmarked = flag(viewer, "bookmarked");
    p->likeRef = str(viewer, "like");
    p->boostRef = str(viewer, "repost");
    p->liked = !p->likeRef.empty();
    p->boosted = !p->boostRef.empty();
    const json& rec = obj(pv, "record");
    p->body = parseFacets(str(rec, "text"), obj(rec, "facets"));
    p->createdAt = parseIsoTime(str(rec, "createdAt"));
    p->sortTime = parseIsoTime(str(pv, "indexedAt"));
    if (!p->sortTime) p->sortTime = p->createdAt;
    p->url = bskyWebUrl(p->id, handle);
    p->parentId = str(obj(obj(rec, "reply"), "parent"), "uri");
    p->rootUri = str(obj(obj(rec, "reply"), "root"), "uri");
    p->rootCid = str(obj(obj(rec, "reply"), "root"), "cid");
    parseBskyEmbed(obj(pv, "embed"), *p, 0);
    p->sensitive = bskySensitive(obj(pv, "labels"));
    p->replies = static_cast<int>(num(pv, "replyCount"));
    p->boosts = static_cast<int>(num(pv, "repostCount") + num(pv, "quoteCount"));
    p->likes = static_cast<int>(num(pv, "likeCount"));
    return p;
}

PostPtr parseBskyActor(const json& a) {
    if (!a.is_object()) return nullptr;
    PostPtr h = header(ItemKind::Account, Platform::Bluesky);
    h->id = str(a, "did");
    h->author.id = h->id;
    h->author.handle = "@" + str(a, "handle");
    h->author.displayName = str(a, "displayName");
    if (h->author.displayName.empty()) h->author.displayName = str(a, "handle");
    h->author.avatarUrl = smallAvatar(str(a, "avatar"));
    h->bannerUrl = str(a, "banner");
    h->body = parseFacets(str(a, "description"), json());
    h->followers = static_cast<int>(num(a, "followersCount"));
    h->following = static_cast<int>(num(a, "followsCount"));
    h->postsCount = static_cast<int>(num(a, "postsCount"));
    const json& ver = obj(a, "verification");
    if (str(ver, "verifiedStatus") == "valid" || str(ver, "trustedVerifierStatus") == "valid") h->verified = "Bluesky";
    h->url = "https://bsky.app/profile/" + str(a, "handle");
    const json& viewer = obj(a, "viewer");
    h->followRef = str(viewer, "following");
    h->iFollow = !h->followRef.empty();
    h->followedBy = !str(viewer, "followedBy").empty();
    return h;
}

// One item of getTimeline / getAuthorFeed / getFeed (post + repost reason).
PostPtr parseBskyFeedItem(const json& item) {
    PostPtr p = parseBskyPost(obj(item, "post"));
    if (!p) return nullptr;
    const json& reason = obj(item, "reason");
    if (str(reason, "$type") == "app.bsky.feed.defs#reasonRepost") {
        const json& by = obj(reason, "by");
        p->boostedBy = str(by, "displayName");
        if (p->boostedBy.empty()) p->boostedBy = str(by, "handle");
        p->boostedById = str(by, "did");
        std::time_t t = parseIsoTime(str(reason, "indexedAt"));
        if (t) p->sortTime = t;
    }
    const json& parent = obj(obj(item, "reply"), "parent");
    if (parent.is_object()) {
        std::string h = str(obj(parent, "author"), "handle");
        p->replyTo = h.empty() ? "Antwort" : "@" + h;
    }
    return p;
}

class BlueskySource : public Source {
public:
    BlueskySource(std::string service, std::string handle, std::string password, std::string feed)
        : service_(stripSlash(service)), handle_(std::move(handle)), password_(std::move(password)),
          feed_(std::move(feed)) {}
    Platform platform() const override { return Platform::Bluesky; }
    std::string label() const override { return handle_.empty() ? "bsky (öffentlich)" : handle_; }

    std::string accountName() const override { return handle_; }
    PostPtr own(PostPtr p) {
        if (p && !did_.empty()) p->isSelf = p->author.id == did_;
        return p;
    }
    PostPtr parseBskyPost(const json& j) { return own(::parseBskyPost(j)); }
    PostPtr parseBskyFeedItem(const json& j) { return own(::parseBskyFeedItem(j)); }

    FetchResult fetch(bool reset) override {
        FetchResult r;
        if (reset) cursor_.clear();
        if (!reset && cursor_.empty() && started_) {
            r.end = true;
            return r;
        }
        started_ = true;
        return timeline(cursor_, 30);
    }

    FetchResult best(Period, PageCursor& c) override { return timeline(c.value, 100); }
    int bestPages() const override { return handle_.empty() || password_.empty() || feed_ == "discover" ? 5 : 20; }

    FetchResult timeline(std::string& cursor, int limit) {
        FetchResult r;
        std::string url;
        bool authed = !handle_.empty() && !password_.empty();
        if (authed && feed_ != "discover") {
            if (!ensureSession(r.error)) return r;
            url = pds_ + "/xrpc/app.bsky.feed.getTimeline?limit=" + std::to_string(limit);
        } else {
            if (authed && !ensureSession(r.error)) return r;
            std::string gen = "at://did:plc:z72i7hdynmk6r22z27h6tvur/app.bsky.feed.generator/whats-hot";
            url = (authed ? pds_ : publicApi()) + "/xrpc/app.bsky.feed.getFeed?limit=" + std::to_string(limit) + "&feed=" + http::urlEncode(gen);
        }
        if (!cursor.empty()) url += "&cursor=" + http::urlEncode(cursor);
        json j;
        if (!call(url, j, r.error)) return r;
        cursor = str(j, "cursor");
        for (const auto& item : obj(j, "feed"))
            if (PostPtr p = parseBskyFeedItem(item)) r.posts.push_back(p);
        r.end = cursor.empty();
        return r;
    }

    ThreadResult thread(const Post& post) override {
        ThreadResult r;
        bool authed = !handle_.empty() && !password_.empty();
        if (authed && !ensureSession(r.error)) return r;
        std::string url = (authed ? pds_ : publicApi()) + "/xrpc/app.bsky.feed.getPostThread?depth=6&parentHeight=4&uri=" +
                          http::urlEncode(post.id);
        json j;
        if (!call(url, j, r.error)) return r;
        const json& t = obj(j, "thread");
        r.thread.root = parseBskyPost(obj(t, "post"));
        if (!r.thread.root) {
            r.error = "Beitrag nicht verfügbar";
            return r;
        }
        // Ancestors: walk parents up, then reverse.
        const json* par = &obj(t, "parent");
        while (par->is_object() && par->contains("post")) {
            if (PostPtr p = parseBskyPost(obj(*par, "post"))) r.thread.ancestors.push_back(p);
            par = &obj(*par, "parent");
        }
        std::reverse(r.thread.ancestors.begin(), r.thread.ancestors.end());
        std::function<void(const json&, int)> walk = [&](const json& replies, int depth) {
            for (const auto& rep : replies) {
                PostPtr p = parseBskyPost(obj(rep, "post"));
                if (!p) continue;
                p->depth = depth;
                r.thread.replies.push_back(p);
                if (depth < 8) walk(obj(rep, "replies"), depth + 1);
            }
        };
        walk(obj(t, "replies"), 1);
        return r;
    }

    FetchResult profile(const std::string& ref, PageCursor& c) override {
        FetchResult r;
        std::string actor = ref[0] == '@' ? ref.substr(1) : ref;
        std::string base;
        if (!api(base, r.error)) return r;
        if (!c.started) {
            json j;
            if (!call(base + "/xrpc/app.bsky.actor.getProfile?actor=" + http::urlEncode(actor), j, r.error)) return r;
            if (PostPtr h = parseBskyActor(j)) {
                h->isSelf = !did_.empty() && h->id == did_;
                r.posts.push_back(h);
            }
            c.started = true;
        } else if (c.value.empty()) {
            r.end = true;
            return r;
        }
        std::string url = base + "/xrpc/app.bsky.feed.getAuthorFeed?limit=30&actor=" + http::urlEncode(actor);
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        for (const auto& item : obj(j, "feed"))
            if (PostPtr p = parseBskyFeedItem(item)) r.posts.push_back(p);
        r.end = c.value.empty();
        return r;
    }

    bool supportsTags() const override { return true; }
    // Bluesky has no list of hashtags: those used in its popular feed.
    FetchResult popular(unsigned) override {
        FetchResult r;
        std::string base;
        if (!api(base, r.error)) return r;
        const std::string url = base + "/xrpc/app.bsky.feed.getFeed?limit=100&feed=" +
                                http::urlEncode("at://did:plc:z72i7hdynmk6r22z27h6tvur/app.bsky.feed.generator/whats-hot");
        std::set<std::string> have;
        std::string cursor;
        for (int page = 0; page < 3 && have.size() < 25; ++page) {
            json j;
            std::string error;
            if (!call(url + (cursor.empty() ? "" : "&cursor=" + http::urlEncode(cursor)), j, error)) {
                if (page == 0) r.error = error;
                break;
            }
            auto add = [&](const std::string& t) {
                if (t.empty() || !have.insert(lowTag(t)).second) return;
                PostPtr h = header(ItemKind::Tag, Platform::Bluesky);
                h->tagName = t;
                h->id = "#" + t;
                r.posts.push_back(h);
            };
            for (const auto& item : obj(j, "feed")) {
                const json& post = obj(item, "post");
                if (!obj(post, "labels").empty()) continue; // marked as sensitive
                const json& rec = obj(post, "record");
                for (const auto& t : obj(rec, "tags"))
                    if (t.is_string()) add(t.get<std::string>());
                for (const auto& f : obj(rec, "facets"))
                    for (const auto& feat : obj(f, "features"))
                        if (str(feat, "$type") == "app.bsky.richtext.facet#tag") add(str(feat, "tag"));
            }
            cursor = str(j, "cursor");
            if (cursor.empty()) break;
        }
        return r;
    }

    // The search leaves out followers and posts, which tell the real account
    // from its empty copies: one more request for up to 25 profiles.
    void actors(const std::string& base, const json& list, FetchResult& r) {
        std::string url;
        int n = 0;
        for (const auto& a : list)
            if (n < 25 && !str(a, "did").empty()) url += (n++ ? "&actors=" : "?actors=") + http::urlEncode(str(a, "did"));
        if (n == 0) return;
        json j;
        std::string ignored;
        std::map<std::string, PostPtr> full;
        if (call(base + "/xrpc/app.bsky.actor.getProfiles" + url, j, ignored))
            for (const auto& a : obj(j, "profiles"))
                if (PostPtr h = parseBskyActor(a)) full[h->id] = h;
        for (const auto& a : list) {
            auto it = full.find(str(a, "did"));
            if (PostPtr h = it != full.end() ? it->second : parseBskyActor(a)) r.posts.push_back(h);
        }
    }

    FetchResult searchIn(const Post& who, const std::string& q, const Period& when, PageCursor& c) override {
        FetchResult r;
        if (c.started && c.value.empty()) {
            r.end = true;
            return r;
        }
        c.started = true;
        std::string base;
        if (!api(base, r.error)) return r;
        std::string url = base + "/xrpc/app.bsky.feed.searchPosts?sort=latest&limit=50&author=" + http::urlEncode(who.id) + span(when.since(), when.until()) + "&q=" +
                          // Without a word: everything of this account.
                          http::urlEncode(q.empty() ? "from:" + (who.author.handle[0] == '@' ? who.author.handle.substr(1) : who.author.handle) : q);
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseBskyPost(pv)) r.posts.push_back(p);
        r.end = c.value.empty();
        return r;
    }

    bool ranksSearch() const override { return true; }
    static std::string isoTime(std::time_t t) {
        std::tm tm{};
        gmtime_r(&t, &tm);
        char buf[32];
        std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
        return buf;
    }
    static std::string sorting(const Ranking* best, int limit) {
        if (!best) return "sort=latest&limit=" + std::to_string(limit);
        // Rounded to minutes, so that all pages ask for the same span.
        return "sort=top&limit=50" + span(best->since() / 60 * 60, best->until());
    }
    static std::string span(std::time_t since, std::time_t until) {
        return (since > 0 ? "&since=" + http::urlEncode(isoTime(since)) : std::string()) + (until > 0 ? "&until=" + http::urlEncode(isoTime(until)) : std::string());
    }

    FetchResult tag(const std::string& tag, PageCursor& c, const Ranking* best) override {
        FetchResult r;
        if (c.started && c.value.empty()) {
            r.end = true;
            return r;
        }
        c.started = true;
        std::string base;
        if (!api(base, r.error)) return r;
        std::string url = base + "/xrpc/app.bsky.feed.searchPosts?" + sorting(best, 30) + "&q=" + http::urlEncode("#" + tag);
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseBskyPost(pv)) r.posts.push_back(p);
        r.end = c.value.empty();
        return r;
    }

    FetchResult search(const std::string& q) override {
        FetchResult r;
        r.end = true;
        std::string base;
        if (!api(base, r.error)) return r;
        json a, p;
        if (call(base + "/xrpc/app.bsky.actor.searchActors?limit=8&q=" + http::urlEncode(q), a, r.error))
            actors(base, obj(a, "actors"), r);
        std::string err2;
        if (call(base + "/xrpc/app.bsky.feed.searchPosts?limit=20&q=" + http::urlEncode(q), p, err2)) {
            for (const auto& pv : obj(p, "posts"))
                if (PostPtr post = parseBskyPost(pv)) r.posts.push_back(post);
            if (!r.posts.empty()) r.error.clear();
        } else if (r.error.empty()) {
            r.error = err2;
        }
        return r;
    }

    std::string server() const override { return "bsky.app"; }

    FetchResult find(const std::string& q, Find what, PageCursor& c, const Ranking* best) override {
        if (what == Find::All) return search(q);
        FetchResult r;
        if (what == Find::Tags || (c.started && c.value.empty())) { // Bluesky has no list of hashtags, only their posts
            r.end = true;
            return r;
        }
        c.started = true;
        std::string base;
        if (!api(base, r.error)) return r;
        const bool people = what == Find::Accounts;
        std::string url = base + (people ? "/xrpc/app.bsky.actor.searchActors?limit=25&q=" : "/xrpc/app.bsky.feed.searchPosts?" + sorting(best, 25) + "&q=") +
                          http::urlEncode(people && !q.empty() && q[0] == '@' ? q.substr(1) : q);
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        actors(base, obj(j, "actors"), r);
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseBskyPost(pv)) r.posts.push_back(p);
        r.end = c.value.empty();
        return r;
    }

    ComposeCaps composeCaps() const override {
        ComposeCaps c;
        c.post = c.reply = canAct();
        c.maxChars = 300;
        c.maxImages = 4;
        return c;
    }

    std::string remove(const Post& p) override {
        std::string error;
        if (!ensureSession(error)) return error;
        json j;
        json body = {{"repo", did_}, {"collection", "app.bsky.feed.post"}, {"rkey", p.id.substr(p.id.rfind('/') + 1)}};
        return post(pds_ + "/xrpc/com.atproto.repo.deleteRecord", body, j, error) ? "" : error;
    }

    FetchResult bookmarks(PageCursor& c) override {
        FetchResult r;
        if (!canAct() || (c.started && c.value.empty())) {
            r.end = true;
            return r;
        }
        if (!ensureSession(r.error)) return r;
        c.started = true;
        std::string url = pds_ + "/xrpc/app.bsky.bookmark.getBookmarks?limit=30";
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        for (const auto& b : obj(j, "bookmarks"))
            if (PostPtr p = parseBskyPost(obj(b, "item"))) r.posts.push_back(p);
        r.end = c.value.empty();
        return r;
    }

    std::string selfRef(std::string& error) override {
        if (!canAct()) {
            error = "kein Login in config.ini";
            return "";
        }
        if (!ensureSession(error)) return "";
        return did_;
    }

    bool supportsFollowLists() const override { return true; }
    FetchResult follows(const std::string& ref, bool followers, PageCursor& c) override {
        FetchResult r;
        if (c.started && c.value.empty()) {
            r.end = true;
            return r;
        }
        std::string base;
        if (!api(base, r.error)) return r;
        std::string actor = ref[0] == '@' ? ref.substr(1) : ref;
        std::string url = base + (followers ? "/xrpc/app.bsky.graph.getFollowers" : "/xrpc/app.bsky.graph.getFollows") +
                          "?limit=50&actor=" + http::urlEncode(actor);
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        c.started = true;
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        for (const auto& a : obj(j, followers ? "followers" : "follows")) {
            if (PostPtr h = parseBskyActor(a)) {
                h->sortTime -= c.page++;
                r.posts.push_back(h);
            }
        }
        r.end = c.value.empty();
        return r;
    }

    // --- Followed hashtags: unknown to Bluesky, kept in sessions.ini
    std::string tagSection() const { return "hashtags " + handle_; }
    bool canFollowTags() const override { return canAct() && sessions; }
    std::vector<std::string> localTags() const override {
        std::vector<std::string> out;
        if (!canFollowTags()) return out;
        std::istringstream in(sessions->get(tagSection(), "list"));
        for (std::string t; in >> t;) out.push_back(t);
        return out;
    }
    static std::string lowTag(std::string t) {
        for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return t;
    }
    PostPtr tagInfo(const std::string& tag) override {
        PostPtr h = header(ItemKind::Tag, Platform::Bluesky);
        h->tagName = tag;
        h->id = "#" + tag;
        for (const std::string& t : localTags()) h->iFollow |= lowTag(t) == lowTag(tag);
        return h;
    }
    FetchResult followedTags(PageCursor& c) override {
        FetchResult r;
        c.started = r.end = true;
        int n = 0;
        for (const std::string& t : localTags()) {
            PostPtr h = tagInfo(t);
            h->sortTime -= n++;
            r.posts.push_back(h);
        }
        return r;
    }
    static constexpr size_t kMaxTags = 20; // one request each per reload
    std::string followTag(Post& t, bool on) {
        std::vector<std::string> tags = localTags();
        tags.erase(std::remove_if(tags.begin(), tags.end(), [&](const std::string& x) { return lowTag(x) == lowTag(t.tagName); }), tags.end());
        if (on && tags.size() >= kMaxTags) return "Auf Bluesky sind h\xC3\xB6" "chstens 20 Hashtags m\xC3\xB6glich";
        if (on) tags.push_back(t.tagName);
        std::string list;
        for (const std::string& x : tags) list += (list.empty() ? "" : " ") + x;
        sessions->put(tagSection(), {{"list", list}});
        t.iFollow = on;
        return "";
    }
    FetchResult tagPosts(std::time_t since, std::time_t until, bool top) override {
        FetchResult r;
        r.end = true;
        if (!ensureSession(r.error)) return r;
        std::set<std::string> have;
        for (const std::string& t : localTags()) {
            std::string url = pds_ + "/xrpc/app.bsky.feed.searchPosts?limit=" + (top ? "50" : "20") + "&sort=" + (top ? "top" : "latest") + "&q=" + http::urlEncode("#" + t);
            if (since > 0) url += "&since=" + http::urlEncode(isoTime(since));
            if (until > 0) url += "&until=" + http::urlEncode(isoTime(until));
            json j;
            std::string error;
            if (!call(url, j, error)) { // the feed itself is complete, only this part is missing
                r.error = error;
                continue;
            }
            for (const auto& pv : obj(j, "posts"))
                if (PostPtr p = parseBskyPost(pv)) {
                    if (!have.insert(p->id).second || p->isSelf) continue;
                    p->viaTag = t;
                    r.posts.push_back(p);
                }
        }
        return r;
    }

    std::string follow(Post& a, bool on) override {
        if (a.kind == ItemKind::Tag) return followTag(a, on);
        if (a.kind != ItemKind::Account) return "nicht unterst\xC3\xBCtzt";
        std::string error;
        if (!ensureSession(error)) return error;
        json j;
        if (on) {
            if (!a.followRef.empty()) return "";
            json body = {{"repo", did_},
                         {"collection", "app.bsky.graph.follow"},
                         {"record", {{"$type", "app.bsky.graph.follow"}, {"subject", a.id}, {"createdAt", nowIso()}}}};
            if (!post(pds_ + "/xrpc/com.atproto.repo.createRecord", body, j, error)) return error;
            a.followRef = str(j, "uri");
            a.iFollow = true;
        } else {
            if (a.followRef.empty()) return "";
            json body = {{"repo", did_},
                         {"collection", "app.bsky.graph.follow"},
                         {"rkey", a.followRef.substr(a.followRef.rfind('/') + 1)}};
            if (!post(pds_ + "/xrpc/com.atproto.repo.deleteRecord", body, j, error)) return error;
            a.followRef.clear();
            a.iFollow = false;
        }
        return "";
    }

    FetchResult notifications(PageCursor& c) override {
        FetchResult r;
        if (!canAct() || (c.started && c.value.empty())) {
            r.end = true;
            return r;
        }
        std::string error;
        if (!ensureSession(r.error)) return r;
        std::string url = pds_ + "/xrpc/app.bsky.notification.listNotifications?limit=30";
        if (!c.value.empty()) url += "&cursor=" + http::urlEncode(c.value);
        c.started = true;
        json j;
        if (!call(url, j, r.error)) return r;
        c.value = str(j, "cursor");
        // The posts behind likes/reposts/replies come in one getPosts call (max 25 per call).
        std::vector<std::string> uris;
        for (const auto& n : obj(j, "notifications")) {
            std::string reason = str(n, "reason");
            std::string u = (reason == "like" || reason == "repost") ? str(n, "reasonSubject") : str(n, "uri");
            if (reason != "follow" && !u.empty() && std::find(uris.begin(), uris.end(), u) == uris.end()) uris.push_back(u);
        }
        std::map<std::string, PostPtr> posts;
        for (size_t i = 0; i < uris.size(); i += 25) {
            std::string q = pds_ + "/xrpc/app.bsky.feed.getPosts?";
            for (size_t k = i; k < std::min(uris.size(), i + 25); ++k) q += (k > i ? "&" : "") + std::string("uris=") + http::urlEncode(uris[k]);
            json pj;
            if (call(q, pj, error))
                for (const auto& pv : obj(pj, "posts"))
                    if (PostPtr p = parseBskyPost(pv)) posts[p->id] = p;
        }
        for (const auto& n : obj(j, "notifications")) {
            std::string reason = str(n, "reason");
            const json& a = obj(n, "author");
            std::string who = str(a, "displayName");
            if (who.empty()) who = str(a, "handle");
            std::string line;
            PostPtr p;
            if (reason == "follow") {
                p = parseBskyActor(a);
                line = "\xF0\x9F\x91\xA4 " + who + " folgt dir";
            } else {
                std::string u = (reason == "like" || reason == "repost") ? str(n, "reasonSubject") : str(n, "uri");
                auto it = posts.find(u);
                if (it == posts.end()) continue;
                p = std::make_shared<Post>(*it->second);
                if (reason == "like") line = "\xE2\x99\xA5 " + who + " gef\xC3\xA4llt das";
                else if (reason == "repost") line = "\xE2\x87\x84 " + who + " hat repostet";
                else if (reason == "reply") line = "\xE2\x86\xA9 " + who + " hat geantwortet";
                else if (reason == "mention") line = "\xF0\x9F\x92\xAC " + who + " hat dich erw\xC3\xA4hnt";
                else if (reason == "quote") line = "\xE2\x9D\x9D " + who + " hat dich zitiert";
                else line = "\xF0\x9F\x94\x94 " + reason;
            }
            if (!p) continue;
            p->notifLine = line;
            p->notifId = str(n, "cid").empty() ? str(n, "uri") : str(n, "cid");
            p->sortTime = parseIsoTime(str(n, "indexedAt"));
            r.posts.push_back(p);
        }
        r.end = c.value.empty();
        return r;
    }

    std::string publish(const Compose& c, PostPtr& created) override {
        std::string error;
        if (!ensureSession(error)) return error;
        json record = {{"$type", "app.bsky.feed.post"}, {"text", c.text}, {"createdAt", nowIso()}, {"langs", {"de"}}};
        json facets = buildFacets(c.text);
        if (!facets.empty()) record["facets"] = facets;
        if (c.replyTo) {
            const Post& t = *c.replyTo;
            std::string rootUri = t.rootUri.empty() ? t.id : t.rootUri;
            std::string rootCid = t.rootUri.empty() ? t.cid : t.rootCid;
            record["reply"] = {{"root", {{"uri", rootUri}, {"cid", rootCid}}}, {"parent", {{"uri", t.id}, {"cid", t.cid}}}};
        }
        if (!c.media.empty()) {
            json images = json::array();
            for (const Attachment& a : c.media) {
                json blob;
                if (!uploadBlob(a, blob, error)) return "Bild hochladen: " + error;
                json im = {{"image", blob}, {"alt", a.alt}};
                if (a.width > 0 && a.height > 0) im["aspectRatio"] = {{"width", a.width}, {"height", a.height}};
                images.push_back(im);
            }
            record["embed"] = {{"$type", "app.bsky.embed.images"}, {"images", images}};
        }
        json body = {{"repo", did_}, {"collection", "app.bsky.feed.post"}, {"record", record}};
        // The record key belongs to the draft: after a timeout the retry finds
        // the post that did arrive instead of creating a second one.
        bool keyed = c.idempotency.size() == 13;
        if (keyed) body["rkey"] = c.idempotency;
        json j;
        if (!post(pds_ + "/xrpc/com.atproto.repo.createRecord", body, j, error)) {
            std::string ignored;
            if (!keyed || !call(pds_ + "/xrpc/com.atproto.repo.getRecord?repo=" + http::urlEncode(did_) +
                                    "&collection=app.bsky.feed.post&rkey=" + c.idempotency, j, ignored))
                return error;
        }
        std::string uri = str(j, "uri");
        json pj;
        std::string ignored;
        if (!uri.empty() && call(pds_ + "/xrpc/app.bsky.feed.getPosts?uris=" + http::urlEncode(uri), pj, ignored)) {
            const json& arr = obj(pj, "posts");
            if (arr.is_array() && !arr.empty()) created = parseBskyPost(arr[0]);
            if (created && created->id != uri) created.reset(); // not (yet) the new post
        }
        if (!created) {
            Author me;
            me.handle = "@" + handle_;
            me.displayName = handle_;
            me.id = did_;
            created = localPost(Platform::Bluesky, me, c.text);
            created->body = parseFacets(c.text, facets);
            if (!uri.empty()) created->id = uri;
            created->cid = str(j, "cid");
        }
        if (c.replyTo) created->depth = c.replyTo->depth + 1;
        return "";
    }

    bool canAct() const override { return !handle_.empty() && !password_.empty(); }
    std::string act(Post& p, Action a, bool on) override {
        if (a == Action::Upvote) a = Action::Like;
        if (a != Action::Like && a != Action::Boost && a != Action::Bookmark) return "nicht unterst\xC3\xBCtzt";
        std::string error;
        if (!ensureSession(error)) return error;
        if (a == Action::Bookmark) {
            json out, body = {{"uri", p.id}};
            if (on) body["cid"] = p.cid;
            if (!post(pds_ + (on ? "/xrpc/app.bsky.bookmark.createBookmark" : "/xrpc/app.bsky.bookmark.deleteBookmark"), body, out,
                      error))
                return error;
            p.bookmarked = on;
            return "";
        }
        bool like = a == Action::Like;
        std::string collection = like ? "app.bsky.feed.like" : "app.bsky.feed.repost";
        std::string& ref = like ? p.likeRef : p.boostRef;
        json j;
        if (on) {
            if (!ref.empty()) return "";
            json body = {{"repo", did_},
                         {"collection", collection},
                         {"record",
                          {{"$type", collection}, {"subject", {{"uri", p.id}, {"cid", p.cid}}}, {"createdAt", nowIso()}}}};
            if (!post(pds_ + "/xrpc/com.atproto.repo.createRecord", body, j, error)) return error;
            ref = str(j, "uri");
        } else {
            if (ref.empty()) return "";
            json body = {{"repo", did_}, {"collection", collection}, {"rkey", ref.substr(ref.rfind('/') + 1)}};
            if (!post(pds_ + "/xrpc/com.atproto.repo.deleteRecord", body, j, error)) return error;
            ref.clear();
        }
        if (like) {
            if (p.liked != on) p.likes += on ? 1 : -1;
            p.liked = on;
        } else {
            if (p.boosted != on) p.boosts += on ? 1 : -1;
            p.boosted = on;
        }
        return "";
    }

private:
    // Base URL for app.bsky reads: the PDS when logged in, else the public API.
    bool api(std::string& base, std::string& error) {
        if (!handle_.empty() && !password_.empty()) {
            if (!ensureSession(error)) return false;
            base = pds_;
        } else {
            base = publicApi();
        }
        return true;
    }
    static bool sessionGone(const HttpResponse& r) {
        return r.status == 401 || (r.status == 400 && (r.body.find("ExpiredToken") != std::string::npos ||
                                                       r.body.find("InvalidToken") != std::string::npos));
    }
    bool uploadBlob(const Attachment& a, json& blob, std::string& error) {
        HttpRequest req;
        req.method = "POST";
        req.url = pds_ + "/xrpc/com.atproto.repo.uploadBlob";
        req.timeoutSec = 120;
        if (!readAll(a.path, req.body)) {
            error = "Datei nicht lesbar";
            return false;
        }
        for (int attempt = 0; attempt < 2; ++attempt) {
            ++http::apiRequests;
            req.headers = {"Authorization: Bearer " + access_, "Content-Type: " + a.mime, "Accept: application/json"};
            HttpResponse resp = http::perform(req);
            if (attempt == 0 && sessionGone(resp)) {
                if (!refresh(error)) return false;
                continue;
            }
            json j;
            if (!parseJson(resp, j, error)) return false;
            blob = obj(j, "blob");
            if (!blob.is_object()) error = "unerwartete Antwort";
            return blob.is_object();
        }
        return false;
    }
    bool post(const std::string& url, const json& body, json& out, std::string& error) {
        HttpResponse resp = http::postJson(url, body.dump(), {"Authorization: Bearer " + access_});
        if (sessionGone(resp)) {
            if (!refresh(error)) return false;
            resp = http::postJson(url, body.dump(), {"Authorization: Bearer " + access_});
        }
        // Some calls (bookmarks) answer 200 with an empty body.
        if (resp.ok() && resp.body.empty()) {
            out = json::object();
            return true;
        }
        return parseJson(resp, out, error);
    }
    std::string publicApi() const {
        return service_.find("demo://") == 0 ? service_ : "https://public.api.bsky.app";
    }
    // Rich text for a new post: links, #tags and @mentions (resolved to DIDs),
    // as byte ranges of the UTF-8 text.
    json buildFacets(const std::string& t) {
        json facets = json::array();
        auto isSpace = [](char ch) { return ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r'; };
        auto trimEnd = [&](size_t b, size_t e) {
            while (e > b && std::strchr(".,;:!?)\"'", t[e - 1])) --e;
            return e;
        };
        size_t i = 0;
        while (i < t.size()) {
            bool start = i == 0 || isSpace(t[i - 1]) || t[i - 1] == '(' || (i >= 3 && wideSpace(t, i - 3));
            if (start && (t.compare(i, 8, "https://") == 0 || t.compare(i, 7, "http://") == 0)) {
                size_t e = i;
                while (e < t.size() && !isSpace(t[e]) && !wideSpace(t, e)) ++e;
                e = trimEnd(i, e);
                facets.push_back({{"index", {{"byteStart", i}, {"byteEnd", e}}},
                                  {"features", {{{"$type", "app.bsky.richtext.facet#link"}, {"uri", t.substr(i, e - i)}}}}});
                i = e;
                continue;
            }
            // Also the wide # and the wide space of Japanese keyboards.
            if (const size_t sign = start ? hashSign(t, i) : 0; sign && i + sign < t.size() && !isSpace(t[i + sign]) && !wideSpace(t, i + sign) && !hashSign(t, i + sign)) {
                const size_t b = i + sign;
                size_t e = b;
                while (e < t.size() && !isSpace(t[e]) && !wideSpace(t, e)) ++e;
                e = trimEnd(b, e);
                for (bool cut = true; cut;) { // 。 、 ！ ？ ） 」
                    cut = false;
                    for (const char* mark : {"\xE3\x80\x82", "\xE3\x80\x81", "\xEF\xBC\x81", "\xEF\xBC\x9F", "\xEF\xBC\x89", "\xE3\x80\x8D"})
                        if (e >= b + 3 && t.compare(e - 3, 3, mark) == 0) {
                            e -= 3;
                            cut = true;
                        }
                }
                if (e > b)
                    facets.push_back({{"index", {{"byteStart", i}, {"byteEnd", e}}},
                                      {"features", {{{"$type", "app.bsky.richtext.facet#tag"}, {"tag", t.substr(b, e - b)}}}}});
                i = e;
                continue;
            }
            if (start && t[i] == '@' && i + 1 < t.size()) {
                size_t e = i + 1;
                while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '.' || t[e] == '-')) ++e;
                while (e > i + 1 && t[e - 1] == '.') --e;
                std::string handle = t.substr(i + 1, e - i - 1);
                if (handle.find('.') != std::string::npos) {
                    json rj;
                    std::string err;
                    if (call(service_ + "/xrpc/com.atproto.identity.resolveHandle?handle=" + http::urlEncode(handle), rj, err) &&
                        !str(rj, "did").empty())
                        facets.push_back({{"index", {{"byteStart", i}, {"byteEnd", e}}},
                                          {"features", {{{"$type", "app.bsky.richtext.facet#mention"}, {"did", str(rj, "did")}}}}});
                }
                i = e;
                continue;
            }
            ++i;
        }
        return facets;
    }
    void keep() {
        if (sessions && service_.compare(0, 7, "demo://") != 0)
            sessions->put(section, {{"access", access_}, {"refresh", refresh_}, {"did", did_}, {"pds", pds_}, {"user", handle_}});
    }
    bool ensureSession(std::string& error) {
        if (!access_.empty()) return true;
        if (sessions && !restored_) { // session of an earlier start
            restored_ = true;
            if (sessions->get(section, "user") == handle_ && !sessions->get(section, "refresh").empty()) {
                access_ = sessions->get(section, "access");
                refresh_ = sessions->get(section, "refresh");
                did_ = sessions->get(section, "did");
                pds_ = sessions->get(section, "pds");
                if (!access_.empty() && !did_.empty() && !pds_.empty()) return true;
            }
        }
        json body = {{"identifier", handle_}, {"password", password_}};
        json j;
        HttpResponse resp = http::postJson(service_ + "/xrpc/com.atproto.server.createSession", body.dump());
        if (!parseJson(resp, j, error)) {
            if (resp.body.find("AuthFactorTokenRequired") != std::string::npos)
                error = "bitte ein App-Passwort verwenden, nicht das normale Passwort";
            else if (resp.status == 401) error = "Handle oder App-Passwort falsch";
            error = "Anmeldung: " + error;
            return false;
        }
        access_ = str(j, "accessJwt");
        refresh_ = str(j, "refreshJwt");
        did_ = str(j, "did");
        pds_ = service_;
        for (const auto& s : obj(obj(j, "didDoc"), "service")) {
            if (str(s, "id") == "#atproto_pds" && !str(s, "serviceEndpoint").empty())
                pds_ = stripSlash(str(s, "serviceEndpoint"));
        }
        if (access_.empty()) {
            error = "Anmeldung: kein Token erhalten";
            return false;
        }
        keep();
        return true;
    }
    bool refresh(std::string& error) {
        HttpRequest req;
        req.method = "POST";
        req.url = pds_ + "/xrpc/com.atproto.server.refreshSession";
        req.headers = {"Authorization: Bearer " + refresh_, "Accept: application/json"};
        json j;
        ++http::apiRequests;
        HttpResponse resp = http::perform(req);
        if (!parseJson(resp, j, error)) {
            // No connection or server trouble: keep the session for later.
            if (resp.status == 0 || resp.status == 429 || resp.status >= 500) return false;
            access_.clear();
            error.clear();
            return ensureSession(error); // log in again with the app password
        }
        access_ = str(j, "accessJwt");
        refresh_ = str(j, "refreshJwt");
        keep();
        return !access_.empty();
    }
    bool call(const std::string& url, json& j, std::string& error) {
        auto hdr = [&]() {
            std::vector<std::string> h;
            if (!access_.empty()) h.push_back("Authorization: Bearer " + access_);
            return h;
        };
        HttpResponse resp = http::get(url, hdr());
        if (!access_.empty() && sessionGone(resp)) {
            if (!refresh(error)) return false;
            resp = http::get(url, hdr());
        }
        return parseJson(resp, j, error);
    }

    std::string service_, handle_, password_, feed_;
    std::string access_, refresh_, pds_, cursor_, did_;
    bool started_ = false, restored_ = false;
};

// ================================================================== Lemmy

PostPtr parseLemmyPost(const json& pv, const std::string& host) {
    const json& post = obj(pv, "post");
    if (!post.is_object()) return nullptr;
    auto p = std::make_shared<Post>();
    p->platform = Platform::Lemmy;
    p->id = std::to_string(num(post, "id"));
    p->title = decodeEntities(str(post, "name"));
    p->url = str(post, "ap_id");
    p->createdAt = p->sortTime = parseIsoTime(str(post, "published"));
    const json& creator = obj(pv, "creator");
    p->author.displayName = str(creator, "display_name");
    if (p->author.displayName.empty()) p->author.displayName = str(creator, "name");
    p->author.handle = str(creator, "name") + "@" + hostOf(str(creator, "actor_id"));
    p->author.id = p->author.handle;
    p->author.avatarUrl = pictrsThumb(str(creator, "avatar"), 96);
    p->myVote = static_cast<int>(num(pv, "my_vote"));
    p->bookmarked = flag(pv, "saved");
    const json& com = obj(pv, "community");
    p->community = str(com, "name") + "@" + hostOf(str(com, "actor_id"));
    p->sensitive = flag(post, "nsfw") || flag(com, "nsfw");

    std::vector<Media> bodyImages;
    p->body = parseMarkdown(str(post, "body"), &bodyImages);

    std::string url = str(post, "url");
    std::string ctype = str(post, "url_content_type");
    std::string thumb = str(post, "thumbnail_url");
    if (!url.empty()) {
        bool img = ctype.compare(0, 6, "image/") == 0 || looksLikeImage(url);
        bool vid = ctype.compare(0, 6, "video/") == 0 || looksLikeVideo(url);
        if (img) {
            Media m;
            m.fullUrl = url;
            // GIFs: keep the original for the preview too, so it animates.
            bool gif = ctype == "image/gif" || url.find(".gif") != std::string::npos;
            m.previewUrl = gif ? url : (!thumb.empty() ? pictrsThumb(thumb, 720) : pictrsThumb(url, 720));
            m.alt = str(post, "alt_text");
            p->media.push_back(m);
        } else if (vid) {
            Media m;
            m.kind = MediaKind::Video;
            m.previewUrl = m.fullUrl = thumb.empty() ? "" : pictrsThumb(thumb, 720);
            m.videoUrl = url;
            p->media.push_back(m);
        } else {
            p->card.url = url;
            p->card.title = decodeEntities(str(post, "embed_title"));
            p->card.description = decodeEntities(str(post, "embed_description"));
            p->card.imageUrl = thumb.empty() ? "" : pictrsThumb(thumb, 256);
        }
    }
    for (Media& m : bodyImages) {
        m.previewUrl = pictrsThumb(m.fullUrl, 720);
        p->media.push_back(m);
    }
    const json& counts = obj(pv, "counts");
    p->score = static_cast<int>(num(counts, "score"));
    p->replies = static_cast<int>(num(counts, "comments"));
    p->hasScore = true;
    (void)host;
    return p;
}

PostPtr parseLemmyComment(const json& cv) {
    const json& c = obj(cv, "comment");
    if (!c.is_object()) return nullptr;
    auto p = std::make_shared<Post>();
    p->platform = Platform::Lemmy;
    p->id = "c" + std::to_string(num(c, "id"));
    p->lemmyPath = str(c, "path");
    p->createdAt = p->sortTime = parseIsoTime(str(c, "published"));
    const json& creator = obj(cv, "creator");
    p->author.displayName = str(creator, "display_name");
    if (p->author.displayName.empty()) p->author.displayName = str(creator, "name");
    p->author.handle = str(creator, "name") + "@" + hostOf(str(creator, "actor_id"));
    p->author.id = p->author.handle;
    p->author.avatarUrl = pictrsThumb(str(creator, "avatar"), 96);
    p->myVote = static_cast<int>(num(cv, "my_vote"));
    p->bookmarked = flag(cv, "saved");
    const json& onPost = obj(cv, "post");
    if (onPost.is_object()) {
        p->threadId = std::to_string(num(onPost, "id"));
        p->title.clear();
        p->community = decodeEntities(str(onPost, "name")); // used for profile lists only
    }
    if (flag(c, "deleted") || flag(c, "removed")) {
        Block b;
        b.spans.push_back({flag(c, "removed") ? "[entfernt]" : "[gelöscht]", StyleItalic, ""});
        p->body.blocks.push_back(b);
    } else {
        std::vector<Media> imgs;
        p->body = parseMarkdown(str(c, "content"), &imgs);
        for (Media& m : imgs) {
            m.previewUrl = pictrsThumb(m.fullUrl, 720);
            p->media.push_back(m);
        }
    }
    const json& counts = obj(cv, "counts");
    p->score = static_cast<int>(num(counts, "score"));
    p->replies = static_cast<int>(num(counts, "child_count"));
    p->hasScore = true;
    p->url = str(c, "ap_id");
    return p;
}

PostPtr parseLemmyPerson(const json& pv) {
    const json& person = obj(pv, "person");
    if (!person.is_object()) return nullptr;
    PostPtr h = header(ItemKind::Account, Platform::Lemmy);
    h->author.handle = str(person, "name") + "@" + hostOf(str(person, "actor_id"));
    h->id = h->author.id = h->author.handle;
    h->author.displayName = str(person, "display_name");
    if (h->author.displayName.empty()) h->author.displayName = str(person, "name");
    h->author.avatarUrl = pictrsThumb(str(person, "avatar"), 96);
    h->bannerUrl = pictrsThumb(str(person, "banner"), 720);
    h->body = parseMarkdown(str(person, "bio"));
    const json& counts = obj(pv, "counts");
    h->postsCount = static_cast<int>(num(counts, "post_count"));
    h->following = static_cast<int>(num(counts, "comment_count")); // shown as "Kommentare" for Lemmy
    h->url = str(person, "actor_id");
    h->numericId = std::to_string(num(person, "id"));
    return h;
}

PostPtr parseLemmyCommunity(const json& cv) {
    const json& c = obj(cv, "community");
    if (!c.is_object()) return nullptr;
    PostPtr h = header(ItemKind::Community, Platform::Lemmy);
    h->tagName = str(c, "name") + "@" + hostOf(str(c, "actor_id"));
    h->id = "!" + h->tagName;
    h->author.displayName = decodeEntities(str(c, "title"));
    h->author.handle = "!" + h->tagName;
    h->author.avatarUrl = pictrsThumb(str(c, "icon"), 96);
    h->bannerUrl = pictrsThumb(str(c, "banner"), 720);
    h->body = parseMarkdown(str(c, "description"));
    const json& counts = obj(cv, "counts");
    h->followers = static_cast<int>(num(counts, "subscribers"));
    h->postsCount = static_cast<int>(num(counts, "posts"));
    h->url = str(c, "actor_id");
    h->numericId = std::to_string(num(c, "id"));
    std::string sub = str(cv, "subscribed");
    h->iFollow = sub == "Subscribed" || sub == "Pending";
    return h;
}

class LemmySource : public Source {
public:
    LemmySource(std::string instance, std::string user, std::string pass, std::string listing, std::string sort,
                std::string totp = "")
        : totp_(std::move(totp)), base_(stripSlash(instance)), user_(std::move(user)), pass_(std::move(pass)), listing_(std::move(listing)),
          sort_(std::move(sort)) {
        host_ = hostOf(base_);
        if (listing_.empty()) listing_ = user_.empty() ? "All" : "Subscribed";
        if (sort_.empty()) sort_ = "New";
    }
    Platform platform() const override { return Platform::Lemmy; }
    std::string label() const override { return user_.empty() ? host_ : user_ + "@" + host_; }

    std::string accountName() const override { return self_; }
    PostPtr own(PostPtr p) {
        if (p && !self_.empty()) p->isSelf = p->author.handle == self_;
        return p;
    }
    PostPtr parseLemmyPost(const json& j, const std::string& host) { return own(::parseLemmyPost(j, host)); }
    PostPtr parseLemmyComment(const json& j) { return own(::parseLemmyComment(j)); }
    PostPtr parseLemmyPerson(const json& j) { return own(::parseLemmyPerson(j)); }

    FetchResult fetch(bool reset) override {
        FetchResult r;
        if (reset) feedCursor_ = PageCursor{};
        return listPosts(feedCursor_, sort_, 25);
    }

    bool ranked() const override { return true; }
    FetchResult best(Period p, PageCursor& c) override { return listPosts(c, topSort(p), 50); }
    FetchResult searchIn(const Post& who, const std::string& q, const Period& when, PageCursor& c) override {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        const bool community = who.kind == ItemKind::Community;
        for (int i = 0; i < 5; ++i) { // with a date further back: several pages at once
            json j;
            if (!lget(base_ + "/api/v3/search?listing_type=All&sort=New&limit=50&type_=" + (community ? "Posts" : "All") + "&page=" + std::to_string(c.page) +
                          (community ? "&community_id=" : "&creator_id=") + who.numericId + "&q=" + http::urlEncode(q), j, r.error))
                return r;
            c.started = true;
            ++c.page;
            bool old = false;
            auto add = [&](PostPtr p) {
                old |= p->createdAt < when.since();
                if (when.contains(p->createdAt)) r.posts.push_back(p);
            };
            for (const auto& pv : obj(j, "posts"))
                if (PostPtr p = parseLemmyPost(pv, host_)) add(p);
            for (const auto& cv : obj(j, "comments"))
                if (PostPtr p = parseLemmyComment(cv)) {
                    p->replyTo = "\xE2\x80\x9E" + p->community + "\xE2\x80\x9C";
                    p->community.clear();
                    add(p);
                }
            r.end = old || (obj(j, "posts").size() < 50 && obj(j, "comments").size() < 50);
            if (r.end || !r.posts.empty()) break;
        }
        return r;
    }

    bool ranksSearch() const override { return true; }
    // Lemmy cannot search between two dates: the smallest ranking that reaches
    // back far enough, the caller leaves out the rest.
    int rankedPages(const Period& p) const override { return p.kind == Period::Custom ? 10 : 2; }
    static const char* topSort(const Period& p) {
        switch (p.kind) {
        case Period::Hours6: return "TopSixHour";
        case Period::Day: return "TopDay";
        case Period::Week: return "TopWeek";
        case Period::Month: return "TopMonth";
        case Period::Year: return "TopYear";
        case Period::All: return "TopAll";
        case Period::Custom: {
            const long days = p.from > 0 ? (std::time(nullptr) - p.from) / 86400 + 1 : 100000;
            return days <= 7 ? "TopWeek" : days <= 28 ? "TopMonth" : days <= 89 ? "TopThreeMonths" : days <= 180 ? "TopSixMonths" : days <= 270 ? "TopNineMonths" : days <= 364 ? "TopYear" : "TopAll";
        }
        }
        return "TopDay";
    }

    FetchResult listPosts(PageCursor& c, const std::string& sort, int limit) {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        std::string url = base_ + "/api/v3/post/list?limit=" + std::to_string(limit) + "&type_=" + listing_ + "&sort=" + sort;
        if (!c.value.empty()) url += "&page_cursor=" + http::urlEncode(c.value);
        else if (c.page > 1) url += "&page=" + std::to_string(c.page);
        json j;
        if (!lget(url, j, r.error)) return r;
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        c.value = str(j, "next_page");
        ++c.page;
        r.end = obj(j, "posts").empty();
        return r;
    }

    ThreadResult thread(const Post& post) override {
        ThreadResult r;
        if (!user_.empty() && !login(r.error)) return r;
        json pj;
        std::string postId = post.threadId.empty() ? post.id : post.threadId;
        if (lget(base_ + "/api/v3/post?id=" + postId, pj, r.error))
            r.thread.root = parseLemmyPost(obj(pj, "post_view"), host_);
        if (!r.thread.root) {
            r.error.clear();
            r.thread.root = std::make_shared<Post>(post);
        }
        json j;
        std::string url = base_ + "/api/v3/comment/list?post_id=" + postId +
                          "&sort=Top&type_=All&max_depth=8&limit=50";
        if (!lget(url, j, r.error)) return r;
        // Build the tree from "0.12.34" paths, keep the server's order.
        std::map<std::string, std::vector<PostPtr>> children;
        std::vector<PostPtr> all;
        for (const auto& cv : obj(j, "comments")) {
            PostPtr c = parseLemmyComment(cv);
            if (!c) continue;
            std::string path = c->lemmyPath;
            size_t last = path.rfind('.');
            size_t prev = last == std::string::npos ? std::string::npos : path.rfind('.', last - 1);
            std::string parent = (last == std::string::npos) ? "0"
                                 : path.substr(prev == std::string::npos ? 0 : prev + 1,
                                               last - (prev == std::string::npos ? 0 : prev + 1));
            c->parentId = parent;
            children[parent].push_back(c);
            all.push_back(c);
        }
        std::function<void(const std::string&, int)> walk = [&](const std::string& id, int depth) {
            auto it = children.find(id);
            if (it == children.end()) return;
            for (const PostPtr& c : it->second) {
                c->depth = depth;
                r.thread.replies.push_back(c);
                walk(c->id.substr(1), depth + 1);
            }
        };
        walk("0", 1);
        // Orphans (parent not loaded) at the end.
        if (r.thread.replies.size() < all.size()) {
            for (const PostPtr& c : all) {
                if (std::find(r.thread.replies.begin(), r.thread.replies.end(), c) == r.thread.replies.end()) {
                    c->depth = 1;
                    r.thread.replies.push_back(c);
                }
            }
        }
        return r;
    }

    FetchResult profile(const std::string& ref, PageCursor& c) override {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        std::string name = ref[0] == '@' ? ref.substr(1) : ref;
        std::string url = base_ + "/api/v3/user?sort=New&limit=20&page=" + std::to_string(c.page) +
                          "&username=" + http::urlEncode(name);
        json j;
        if (!lget(url, j, r.error)) return r;
        if (!c.started) {
            if (PostPtr h = parseLemmyPerson(obj(j, "person_view"))) r.posts.push_back(h);
            c.started = true;
        }
        size_t before = r.posts.size();
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        for (const auto& cv : obj(j, "comments")) {
            if (PostPtr p = parseLemmyComment(cv)) {
                p->replyTo = "\xE2\x80\x9E" + p->community + "\xE2\x80\x9C";
                p->community.clear();
                r.posts.push_back(p);
            }
        }
        r.end = r.posts.size() == before;
        ++c.page;
        return r;
    }

    FetchResult community(const std::string& name, PageCursor& c) override {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        if (!c.started) {
            json cj;
            if (!lget(base_ + "/api/v3/community?name=" + http::urlEncode(name), cj, r.error))
                return r;
            if (PostPtr h = parseLemmyCommunity(obj(cj, "community_view"))) r.posts.push_back(h);
            c.started = true;
        }
        std::string url = base_ + "/api/v3/post/list?limit=25&sort=New&community_name=" + http::urlEncode(name);
        if (!c.value.empty()) url += "&page_cursor=" + http::urlEncode(c.value);
        else if (c.page > 1) url += "&page=" + std::to_string(c.page);
        json j;
        if (!lget(url, j, r.error)) return r;
        size_t before = r.posts.size();
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        c.value = str(j, "next_page");
        ++c.page;
        r.end = r.posts.size() == before;
        return r;
    }

    FetchResult search(const std::string& q) override {
        FetchResult r;
        r.end = true;
        if (!user_.empty() && !login(r.error)) return r;
        json j;
        std::string url = base_ + "/api/v3/search?type_=All&listing_type=All&sort=TopAll&limit=10&q=" + http::urlEncode(q);
        if (!lget(url, j, r.error)) return r;
        for (const auto& pv : obj(j, "users"))
            if (PostPtr h = parseLemmyPerson(pv)) r.posts.push_back(h);
        for (const auto& cv : obj(j, "communities"))
            if (PostPtr h = parseLemmyCommunity(cv)) r.posts.push_back(h);
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        return r;
    }

    std::string server() const override { return host_; }
    bool canFind(Find what) const override { return what != Find::Tags; }

    FetchResult find(const std::string& q, Find what, PageCursor& c, const Ranking* best) override {
        if (what == Find::All) return search(q);
        FetchResult r;
        if (what == Find::Tags) {
            r.end = true;
            return r;
        }
        if (!user_.empty() && !login(r.error)) return r;
        const bool com = what == Find::Communities, people = what == Find::Accounts;
        std::string text = q;
        if ((com || people) && !text.empty() && (text[0] == '@' || text[0] == '!')) text.erase(0, 1);
        size_t at = text.find('@');
        // Full name (name@server): ask the other server, ours may not know it yet.
        if (!c.started && (com || people) && at != std::string::npos && at > 0 && !jwt_.empty()) {
            json rj;
            std::string ignored;
            if (lget(base_ + "/api/v3/resolve_object?q=" + http::urlEncode((com ? "!" : "@") + text), rj, ignored)) {
                PostPtr h = com ? parseLemmyCommunity(obj(rj, "community")) : parseLemmyPerson(obj(rj, "person"));
                if (h) r.posts.push_back(h);
            }
        }
        c.started = true;
        if ((com || people) && at != std::string::npos) text = text.substr(0, at); // the search knows names only
        const int limit = best ? 50 : 20;
        json j;
        std::string url = base_ + "/api/v3/search?listing_type=All&limit=" + std::to_string(limit) + "&page=" + std::to_string(c.page) + "&type_=" +
                          (com ? "Communities" : people ? "Users" : "Posts") + "&sort=" + (com || people ? "TopAll" : !best ? "New" : best->hot ? "Hot" : topSort(best->period)) + "&q=" + http::urlEncode(text);
        if (!lget(url, j, r.error)) return r;
        size_t n = obj(j, "users").size() + obj(j, "communities").size() + obj(j, "posts").size();
        for (const auto& pv : obj(j, "users"))
            if (PostPtr h = parseLemmyPerson(pv)) r.posts.push_back(h);
        for (const auto& cv : obj(j, "communities"))
            if (PostPtr h = parseLemmyCommunity(cv)) r.posts.push_back(h);
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        ++c.page;
        r.end = n < static_cast<size_t>(limit);
        return r;
    }

    ComposeCaps composeCaps() const override {
        ComposeCaps c;
        c.reply = c.post = canAct(); // new posts only inside a community
        c.maxChars = 10000;
        c.maxImages = 1;
        return c;
    }

    std::string remove(const Post& p) override {
        std::string error;
        if (!login(error)) return error;
        bool comment = !p.id.empty() && p.id[0] == 'c';
        json body = {{"deleted", true}};
        body[comment ? "comment_id" : "post_id"] = std::atoll(p.id.c_str() + (comment ? 1 : 0));
        json j;
        return lpost("POST", base_ + (comment ? "/api/v3/comment/delete" : "/api/v3/post/delete"), body, j, error) ? "" : error;
    }

    // One page out of the 600 biggest communities of all servers.
    FetchResult popular(unsigned roll) override {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        json j;
        if (!lget(base_ + "/api/v3/community/list?type_=All&sort=TopAll&show_nsfw=false&limit=50&page=" + std::to_string(1 + roll % 12), j, r.error)) return r;
        for (const auto& cv : obj(j, "communities")) {
            if (flag(obj(cv, "community"), "nsfw") || num(obj(cv, "counts"), "posts") < 10) continue;
            if (PostPtr h = parseLemmyCommunity(cv)) r.posts.push_back(h);
        }
        return r;
    }

    FetchResult communities(PageCursor& c, const std::string& listing) override {
        FetchResult r;
        if (!user_.empty() && !login(r.error)) return r;
        json j;
        if (!lget(base_ + "/api/v3/community/list?type_=" + listing + "&sort=TopAll&limit=50&page=" + std::to_string(c.page), j, r.error)) return r;
        c.started = true;
        int n = 0;
        for (const auto& cv : obj(j, "communities"))
            if (PostPtr h = parseLemmyCommunity(cv)) {
                h->sortTime -= (c.page - 1) * 50 + n++; // keep the server's order
                r.posts.push_back(h);
            }
        ++c.page;
        r.end = n < 50;
        return r;
    }

    FetchResult bookmarks(PageCursor& c) override {
        FetchResult r;
        if (!canAct()) {
            r.end = true;
            return r;
        }
        if (!login(r.error)) return r;
        json j;
        if (!lget(base_ + "/api/v3/post/list?limit=25&type_=All&sort=New&saved_only=true&page=" + std::to_string(c.page), j, r.error))
            return r;
        c.started = true;
        ++c.page;
        for (const auto& pv : obj(j, "posts"))
            if (PostPtr p = parseLemmyPost(pv, host_)) r.posts.push_back(p);
        r.end = obj(j, "posts").size() < 25;
        return r;
    }

    std::string selfRef(std::string& error) override {
        if (!canAct()) {
            error = "kein Login in config.ini";
            return "";
        }
        if (!login(error)) return "";
        return self_.empty() ? user_ : self_;
    }

    std::string follow(Post& a, bool on) override {
        if (a.kind != ItemKind::Community) return "Lemmy: Personen kann man nicht folgen";
        std::string error;
        if (!login(error)) return error;
        json body = {{"community_id", std::atoll(a.numericId.c_str())}, {"follow", on}};
        json j;
        if (!lpost("POST", base_ + "/api/v3/community/follow", body, j, error)) return error;
        std::string sub = str(obj(j, "community_view"), "subscribed");
        a.iFollow = sub.empty() ? on : (sub == "Subscribed" || sub == "Pending");
        return "";
    }

    FetchResult notifications(PageCursor& c) override {
        FetchResult r;
        if (!canAct()) {
            r.end = true;
            return r;
        }
        if (!login(r.error)) return r;
        c.started = true;
        std::string page = "&page=" + std::to_string(c.page++);
        json rj, mj;
        size_t before = 0;
        if (lget(base_ + "/api/v3/user/replies?sort=New&limit=20&unread_only=false" + page, rj, r.error)) {
            for (const auto& v : obj(rj, "replies")) {
                if (PostPtr p = parseLemmyComment(v)) {
                    p->notifLine = "\xE2\x86\xA9 " + p->author.displayName + " hat geantwortet";
                    p->notifId = "r" + std::to_string(num(obj(v, "comment_reply"), "id"));
                    p->replyTo = "\xE2\x80\x9E" + p->community + "\xE2\x80\x9C";
                    p->community.clear();
                    r.posts.push_back(p);
                }
            }
        }
        before = r.posts.size();
        std::string err2;
        if (lget(base_ + "/api/v3/user/mention?sort=New&limit=20&unread_only=false" + page, mj, err2)) {
            for (const auto& v : obj(mj, "mentions")) {
                if (PostPtr p = parseLemmyComment(v)) {
                    p->notifLine = "\xF0\x9F\x92\xAC " + p->author.displayName + " hat dich erw\xC3\xA4hnt";
                    p->notifId = "m" + std::to_string(num(obj(v, "person_mention"), "id"));
                    p->replyTo = "\xE2\x80\x9E" + p->community + "\xE2\x80\x9C";
                    p->community.clear();
                    r.posts.push_back(p);
                }
            }
        }
        if (!r.posts.empty()) r.error.clear();
        r.end = r.posts.empty() || (before == 0 && r.posts.size() == before);
        return r;
    }

    std::string publish(const Compose& c, PostPtr& created) override {
        std::string error;
        if (!login(error)) return error;
        json j;
        std::string picture;
        if (!c.media.empty() && !uploadPicture(c.media[0], picture, error)) return "Bild hochladen: " + error;
        if (c.community) {
            json body = {{"name", c.title}, {"community_id", std::atoll(c.community->numericId.c_str())}};
            if (!c.text.empty()) body["body"] = c.text;
            if (!picture.empty()) {
                body["url"] = picture;
                if (!c.media[0].alt.empty()) body["alt_text"] = c.media[0].alt;
            }
            if (c.sensitive) body["nsfw"] = true;
            if (!lpost("POST", base_ + "/api/v3/post", body, j, error)) return error;
            created = parseLemmyPost(obj(j, "post_view"), host_);
            if (!created) {
                Author me;
                me.displayName = user_;
                me.handle = user_ + "@" + host_;
                created = localPost(Platform::Lemmy, me, c.text);
                created->title = c.title;
                created->community = c.community->tagName;
            }
            return "";
        }
        if (!c.replyTo) return "Lemmy: neue Beitr\xC3\xA4ge nur in einer Community";
        const Post& t = *c.replyTo;
        bool toComment = !t.id.empty() && t.id[0] == 'c';
        std::string text = c.text;
        if (!picture.empty()) text += (text.empty() ? "" : "\n\n") + ("![" + c.media[0].alt + "](" + picture + ")");
        json body = {{"content", text}};
        if (toComment) {
            body["post_id"] = std::atoll(t.threadId.c_str());
            body["parent_id"] = std::atoll(t.id.c_str() + 1);
        } else {
            body["post_id"] = std::atoll(t.id.c_str());
        }
        if (!lpost("POST", base_ + "/api/v3/comment", body, j, error)) return error;
        created = parseLemmyComment(obj(j, "comment_view"));
        if (!created) {
            Author me;
            me.displayName = user_;
            me.handle = user_ + "@" + host_;
            created = localPost(Platform::Lemmy, me, c.text);
            created->body = parseMarkdown(c.text);
            created->hasScore = true;
        }
        created->depth = t.depth + 1;
        created->community.clear();
        return "";
    }

    bool canAct() const override { return !user_.empty() && !pass_.empty(); }
    std::string act(Post& p, Action a, bool on) override {
        if (a == Action::Boost) return "Lemmy kennt kein Teilen";
        std::string error;
        if (!login(error)) return error;
        if (a == Action::Bookmark) {
            bool com = !p.id.empty() && p.id[0] == 'c';
            json sb = {{"save", on}}, sj;
            sb[com ? "comment_id" : "post_id"] = std::atoll(p.id.c_str() + (com ? 1 : 0));
            if (!lpost("PUT", base_ + (com ? "/api/v3/comment/save" : "/api/v3/post/save"), sb, sj, error)) return error;
            p.bookmarked = on;
            return "";
        }
        int score = 0;
        if (on) score = a == Action::Downvote ? -1 : 1;
        bool comment = !p.id.empty() && p.id[0] == 'c';
        json body = comment ? json{{"comment_id", std::atoll(p.id.c_str() + 1)}, {"score", score}}
                            : json{{"post_id", std::atoll(p.id.c_str())}, {"score", score}};
        json j;
        if (!lpost("POST", base_ + (comment ? "/api/v3/comment/like" : "/api/v3/post/like"), body, j, error))
            return error;
        p.score += score - p.myVote;
        p.myVote = score;
        p.liked = score > 0;
        return "";
    }

private:
    // The server treats an old session as "not logged in"; then log in again
    // once and repeat the call.
    static bool sessionGone(const HttpResponse& r) {
        return r.status == 401 || (r.status == 400 && (r.body.find("not_logged_in") != std::string::npos ||
                                                       r.body.find("incorrect_login") != std::string::npos));
    }
    bool again(std::string& error) {
        if (user_.empty() || jwt_.empty()) return false;
        jwt_.clear();
        if (sessions) sessions->erase(section);
        error.clear();
        return login(error);
    }
    bool lget(const std::string& url, json& j, std::string& error) {
        HttpResponse r = http::get(url, auth());
        if (sessionGone(r) && again(error)) r = http::get(url, auth());
        return parseJson(r, j, error);
    }
    bool lpost(const std::string& method, const std::string& url, const json& body, json& j, std::string& error) {
        HttpResponse r = http::sendJson(method, url, body.dump(), auth());
        if (sessionGone(r) && again(error)) r = http::sendJson(method, url, body.dump(), auth());
        return parseJson(r, j, error);
    }
    bool uploadPicture(const Attachment& a, std::string& url, std::string& error) {
        std::string bytes;
        if (!readAll(a.path, bytes)) {
            error = "Datei nicht lesbar";
            return false;
        }
        HttpResponse resp = http::postFile(base_ + "/pictrs/image", {}, "images[]", a.mime == "image/png" ? "bild.png" : "bild.jpg",
                                           a.mime, bytes, auth());
        json j;
        if (!parseJson(resp, j, error)) return false;
        const json& files = obj(j, "files");
        std::string file = files.is_array() && !files.empty() ? str(files[0], "file") : "";
        if (file.empty()) {
            error = str(j, "msg").empty() ? "unerwartete Antwort" : str(j, "msg");
            return false;
        }
        url = base_ + "/pictrs/image/" + file;
        return true;
    }
    // Who am I? Also tells whether a stored session still works: Lemmy answers
    // public requests with an expired session as if nobody was logged in.
    bool whoami(bool& valid, std::string& error) {
        json j;
        if (!parseJson(http::get(base_ + "/api/v3/site", auth()), j, error)) return false;
        const json& person = obj(obj(obj(j, "my_user"), "local_user_view"), "person");
        valid = person.is_object();
        if (valid) self_ = str(person, "name") + "@" + hostOf(str(person, "actor_id"));
        return true;
    }
    bool login(std::string& error) {
        if (!jwt_.empty()) return true;
        if (sessions && !restored_ && sessions->get(section, "user") == user_) {
            restored_ = true;
            jwt_ = sessions->get(section, "jwt");
            if (!jwt_.empty()) {
                bool valid = false;
                if (!whoami(valid, error)) {
                    jwt_.clear();
                    restored_ = false; // no connection: try the same session next time
                    return false;
                }
                if (valid) return true;
                jwt_.clear();
            }
        }
        json body = {{"username_or_email", user_}, {"password", pass_}};
        if (!totp_.empty()) body["totp_2fa_token"] = totp_;
        json j;
        if (!parseJson(http::postJson(base_ + "/api/v3/user/login", body.dump()), j, error)) {
            error = "Anmeldung: " + error;
            return false;
        }
        jwt_ = str(j, "jwt");
        if (jwt_.empty()) {
            error = "Anmeldung: kein Token (E-Mail best\xC3\xA4tigt?)";
            return false;
        }
        bool valid = false;
        std::string ignored;
        whoami(valid, ignored);
        if (sessions && base_.compare(0, 7, "demo://") != 0) sessions->put(section, {{"jwt", jwt_}, {"user", user_}});
        return true;
    }
    std::vector<std::string> auth() const {
        if (jwt_.empty()) return {};
        return {"Authorization: Bearer " + jwt_};
    }
    std::string totp_, base_, host_, user_, pass_, listing_, sort_, jwt_, self_;
    PageCursor feedCursor_;
    int page_ = 1;
    bool restored_ = false;
};

} // namespace

PostPtr mastodonStatus(const std::string& text, Platform p) {
    json j = json::parse(text, nullptr, false);
    return parseMastodon(j, p, "test.social");
}

std::vector<std::unique_ptr<Source>> createSources(const Config& cfg, std::vector<std::string>& warnings,
                                                   std::shared_ptr<SessionStore> sessions) {
    std::vector<std::unique_ptr<Source>> out;
    // Accept "@name.bsky.social" / "@user" as well.
    auto cleanName = [](std::string v) {
        while (!v.empty() && (v[0] == '@' || v[0] == ' ')) v.erase(0, 1);
        return v;
    };
    // Sections: [mastodon], [mastodon 2], [mastodon:arbeit], [lemmy.zweit] ...
    // Several accounts per platform are possible.
    auto platformOf = [](const std::string& sec, std::string& kind) {
        for (const char* k : {"mastodon", "pixelfed", "bluesky", "lemmy"}) {
            size_t n = std::strlen(k);
            if (sec.compare(0, n, k) == 0 && (sec.size() == n || std::strchr(" :.-_0123456789", sec[n]))) {
                kind = k;
                return true;
            }
        }
        return false;
    };
    std::set<std::string> seenKinds;
    for (const std::string& sec : cfg.sections()) {
        std::string kind;
        if (!platformOf(sec, kind)) continue;
        seenKinds.insert(kind);
        std::string why;
        if (!cfg.getBool(sec, "enabled", true)) why = "enabled = false";
        else if (kind != "bluesky" && cfg.get(sec, "instance").empty()) why = "instance ist leer";
        std::fprintf(stderr, "config [%s]: %s\n", sec.c_str(), why.empty() ? "aktiv" : ("nicht aktiv - " + why).c_str());
        if (!why.empty()) continue;
        std::unique_ptr<Source> src;
        if (kind == "mastodon" || kind == "pixelfed") {
            std::string token = cfg.get(sec, "token");
            Platform p = kind == "pixelfed" ? Platform::Pixelfed : Platform::Mastodon;
            if (token.empty()) warnings.push_back(sec + ": kein Token - zeige \xC3\xB6" "ffentliche lokale Timeline");
            src = std::make_unique<MastodonSource>(p, cfg.get(sec, "instance"), token, cfg.get(sec, "timeline", "home"));
        } else if (kind == "bluesky") {
            std::string handle = cleanName(cfg.get(sec, "handle")), pw = cfg.get(sec, "app_password");
            if (handle.empty() || pw.empty()) warnings.push_back(sec + ": kein Login - zeige Discover-Feed");
            src = std::make_unique<BlueskySource>(cfg.get(sec, "service", "https://bsky.social"), handle, pw,
                                                  cfg.get(sec, "feed", "timeline"));
        } else {
            std::string user = cleanName(cfg.get(sec, "username"));
            if (user.empty()) std::fprintf(stderr, "config [%s]: ohne username - nur \xC3\xB6" "ffentliche Beitr\xC3\xA4ge\n", sec.c_str());
            src = std::make_unique<LemmySource>(cfg.get(sec, "instance"), user, cfg.get(sec, "password"),
                                                cfg.get(sec, "listing"), cfg.get(sec, "sort"), cfg.get(sec, "totp"));
        }
        src->sessions = sessions;
        src->section = sec;
        src->name = cfg.get(sec, "name");
        out.push_back(std::move(src));
    }
    for (const char* k : {"mastodon", "pixelfed", "bluesky", "lemmy"})
        if (!seenKinds.count(k)) std::fprintf(stderr, "config [%s]: nicht aktiv - Abschnitt fehlt\n", k);
    return out;
}

// ================================================================= OAuth

namespace {
const char* kScopes = "read write:statuses write:favourites write:follows write:media write:bookmarks";
const char* kScopesPixelfed = "read write follow";
} // namespace

std::string cleanInstance(const std::string& input) {
    std::string v;
    for (char c : input)
        if (!std::isspace(static_cast<unsigned char>(c))) v += c;
    bool plainHttp = v.compare(0, 7, "http://") == 0;
    size_t p = v.find("://");
    if (p != std::string::npos) v = v.substr(p + 3);
    v = v.substr(0, v.find_first_of("/?#"));
    size_t at = v.rfind('@'); // "@me@host" or an address
    if (at != std::string::npos) v = v.substr(at + 1);
    for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (v.empty() || (v.find('.') == std::string::npos && v.find(':') == std::string::npos)) return "";
    return (plainHttp ? "http://" : "https://") + v;
}

std::string oauthRegister(const std::string& base, const std::string& redirect, OAuthApp& app) {
    json body = {{"client_name", "pocketfedi"},
                 {"redirect_uris", redirect},
                 {"scopes", app.pixelfed ? kScopesPixelfed : kScopes},
                 {"website", "https://github.com/Mr3Sepz/pocketfedi"}};
    json j;
    std::string error;
    if (!parseJson(http::postJson(base + "/api/v1/apps", body.dump()), j, error)) return error;
    app.base = base;
    app.redirect = redirect;
    app.clientId = str(j, "client_id");
    if (app.clientId.empty() && num(j, "client_id") > 0) app.clientId = std::to_string(num(j, "client_id"));
    app.clientSecret = str(j, "client_secret");
    return app.clientId.empty() || app.clientSecret.empty() ? "unerwartete Antwort des Servers" : "";
}

std::string oauthAuthorizeUrl(const OAuthApp& app, const std::string& state) {
    // The scopes must match the registration; Pixelfed is told apart by them.
    return app.base + "/oauth/authorize?response_type=code&client_id=" + http::urlEncode(app.clientId) +
           "&redirect_uri=" + http::urlEncode(app.redirect) + "&scope=" + http::urlEncode(app.pixelfed ? kScopesPixelfed : kScopes) +
           "&state=" + http::urlEncode(state);
}

std::string oauthToken(const OAuthApp& app, const std::string& code, std::string& token) {
    json body = {{"grant_type", "authorization_code"}, {"code", code},
                 {"client_id", app.clientId}, {"client_secret", app.clientSecret},
                 {"redirect_uri", app.redirect}, {"scope", app.pixelfed ? kScopesPixelfed : kScopes}};
    json j;
    std::string error;
    if (!parseJson(http::postJson(app.base + "/oauth/token", body.dump()), j, error)) return error;
    token = str(j, "access_token");
    return token.empty() ? "kein Zugang erhalten" : "";
}
