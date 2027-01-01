// The search page of the phone interface: WHAT (posts, profiles, hashtags,
// communities) and WHERE (all networks or one) stay visible above the
// results and can be changed without typing again.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "RichTextParse.h"
#include "UiConst.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
const char* const kWhat[] = {"Alles", "Beitr\xC3\xA4ge", "Profile", "Hashtags", "Communities"};
constexpr int kWhatCount = 5;
constexpr int kSearchPages = 10; // per account, when the server cannot sort by popularity

std::string trimmed(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    return s;
}
// "Retro Gaming" / "#RetroGaming" -> "RetroGaming"
std::string tagOf(const std::string& q) {
    std::string t;
    for (size_t i = 0; i < q.size();) {
        if (const size_t n = hashSign(q, i) + wideSpace(q, i)) {
            i += n;
            continue;
        }
        if (!std::isspace(static_cast<unsigned char>(q[i]))) t += q[i];
        ++i;
    }
    return t;
}
} // namespace

const char* App::placeholder(Find what) {
    switch (what) {
    case Find::All: return "Alles durchsuchen";
    case Find::Posts: return "Beitr\xC3\xA4ge durchsuchen";
    case Find::Accounts: return "Name oder @handle";
    case Find::Tags: return "Hashtag, zum Beispiel katzen";
    case Find::Communities: return "Community, zum Beispiel memes";
    }
    return "";
}

// One account per server is enough: two accounts on the same server (or two
// Bluesky accounts) would only find everything twice.
std::vector<int> App::searchSources(Find what) const {
    std::vector<int> out;
    std::set<std::string> seen;
    for (size_t i = 0; i < sources_.size(); ++i) {
        const Source& s = *sources_[i].src;
        if (!s.canFind(what)) continue;
        std::string key = std::string(platformName(s.platform())) + (s.platform() == Platform::Bluesky ? "" : s.server());
        if (seen.insert(key).second) out.push_back(static_cast<int>(i));
    }
    return out;
}

bool App::searchable(Find what, int where) const {
    for (int i : searchSources(what))
        if (where < 0 || static_cast<int>(sources_[static_cast<size_t>(i)].src->platform()) == where) return true;
    return false;
}

// The page of the bottom bar. The last choice of WHAT and WHERE is kept.
void App::openSearchPage() {
    if (!views_.empty() && views_[0]->box && views_[0]->root) {
        if (views_.size() > 1) views_.resize(1);
        else searchInput(); // tapped again: type
        dirty_ = true;
        return;
    }
    views_.clear();
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Search;
    v->title = "Suche";
    v->root = true;
    v->loading = false;
    v->grouped = true;
    v->box = std::make_unique<SearchBox>();
    v->box->what = searchable(lastWhat_, -1) ? lastWhat_ : Find::All;
    v->box->where = searchable(v->box->what, lastWhere_) ? lastWhere_ : -1;
    v->box->order = lastHow_;
    v->box->period = lastHowPeriod_;
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    ListView* raw = pushView(std::move(v));
    searchHome(raw);
}

// A hashtag tapped in a post: same page, but opened on top with "back".
void App::openTagSearch(const std::string& tag) {
    if (!searchable(Find::Tags, -1)) {
        toast("Kein Konto mit Hashtags eingerichtet");
        return;
    }
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Search;
    v->title = "#" + tag;
    v->loading = false;
    v->grouped = true;
    v->box = std::make_unique<SearchBox>();
    v->box->what = Find::Tags;
    v->box->exact = true;
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    ListView* raw = pushView(std::move(v));
    runSearch(raw, "#" + tag);
}

ListView* App::searchView() const { return !views_.empty() && views_.back()->box ? views_.back().get() : nullptr; }

void App::searchInput() {
    ListView* v = searchView();
    if (!v) return;
    uint64_t serial = v->serial;
    auto done = [this, v, serial](const std::string& text) {
        if (!viewAlive(v, serial)) return;
        v->box->exact = false;
        runSearch(v, trimmed(text));
    };
    if (!platform::native()) {
        openKeyboard();
        keyboard_->title = placeholder(v->box->what);
        keyboard_->text = v->box->q;
        keyboard_->done = done;
        return;
    }
    const SearchBox& b = *v->box;
    std::string where = b.where < 0 ? (b.what == Find::Communities ? "Lemmy" : "alle Netzwerke") : platformName(static_cast<Platform>(b.where));
    std::string note = "Sucht in: " + where + ".";
    if (b.what == Find::Communities) note += " Communities sind Themengruppen, wie Subreddits bei Reddit. Der volle Name name@server geht auch.";
    if (b.what == Find::Accounts) note += " Der volle Name @name@server findet auch Profile, die dein Server noch nicht kennt.";
    if (b.what == Find::All) note += " Tipp: #wort sucht Hashtags, @name Profile, !name Communities.";
    form({{"title", b.what == Find::All ? "Suchen" : std::string(kWhat[static_cast<int>(b.what)]) + " suchen"},
          {"note", note},
          {"button", "Suchen"},
          {"fields", {{{"key", "q"}, {"label", placeholder(b.what)}, {"type", "search"}, {"value", b.q}}}}},
         [done](const std::map<std::string, std::string>& values) { done(values.count("q") ? values.at("q") : ""); });
}

void App::remember(const SearchBox& b) {
    Recent r{b.q, b.what, b.where};
    recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const Recent& x) { return x.q == r.q && x.what == r.what && x.where == r.where; }),
                  recent_.end());
    recent_.insert(recent_.begin(), r);
    if (recent_.size() > 12) recent_.resize(12);
    lastWhat_ = b.what;
    lastWhere_ = b.where;
    saveSettings();
}

void App::runSearch(ListView* v, std::string q) {
    SearchBox& b = *v->box;
    q = trimmed(plainSigns(q));
    if (q.empty()) {
        b.q.clear();
        b.tabs.clear();
        ++b.run; // answers still on their way are no longer wanted
        searchHome(v);
        return;
    }
    // The first character says what is meant.
    auto choose = [&](Find what) {
        if (b.what == what || !searchable(what, -1)) return;
        b.what = what;
        if (!searchable(what, b.where)) b.where = -1;
    };
    if (q[0] == '#') choose(Find::Tags);
    else if (q[0] == '!') choose(Find::Communities);
    else if (q.compare(0, 2, "r/") == 0 || q.compare(0, 2, "c/") == 0 || q.compare(0, 3, "/c/") == 0 || q.compare(0, 3, "/r/") == 0) {
        choose(Find::Communities);
        q = q.substr(q.find_last_of('/') + 1);
    } else if (q[0] == '@' && b.what != Find::Posts) choose(Find::Accounts);
    if (b.what == Find::Tags) q = tagOf(q);
    if (b.what == Find::Communities && q[0] == '!') q.erase(0, 1);
    if (q.empty()) return;
    b.q = q;
    b.tabs.clear();
    ++b.run;
    v->page.reset();
    if (!b.exact) remember(b);
    showTab(v);
}

// Shows the results for the current WHAT and WHERE; loads what is missing.
void App::showTab(ListView* v) {
    fling_ = 0;
    dirty_ = true;
    v->error.clear();
    v->list = CardList{};
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    v->list.top = LIST_TOP;
    if (v->box->q.empty()) {
        searchHome(v);
        return;
    }
    loadSearch(v, false);
    rebuildSearch(v);
}

void App::setWhat(ListView* v, Find what) {
    SearchBox& b = *v->box;
    if (!searchable(what, -1)) {
        toast(what == Find::Communities ? "Communities gibt es bei Lemmy. Daf\xC3\xBCr fehlt ein Lemmy-Konto."
                                        : "Hashtags gibt es bei Mastodon, Bluesky und Pixelfed. Daf\xC3\xBCr fehlt ein Konto.", 5000);
        return;
    }
    b.what = what;
    if (!searchable(what, b.where)) b.where = -1;
    lastWhat_ = b.what;
    lastWhere_ = b.where;
    if (what == Find::Tags && !b.q.empty()) {
        std::string t = tagOf(b.q);
        if (t != b.q) { // "Retro Gaming" as a hashtag
            b.q = t;
            b.tabs.clear();
            ++b.run;
        }
    }
    showTab(v);
}

void App::setWhere(ListView* v, int where) {
    SearchBox& b = *v->box;
    if (!searchable(b.what, where)) {
        toast(b.what == Find::Communities ? "Communities gibt es nur bei Lemmy" : "Lemmy hat keine Hashtags. Dort suchst du nach Communities.", 4000);
        return;
    }
    b.where = where;
    lastWhere_ = where;
    showTab(v);
}

void App::setHow(ListView* v, Order o, Period p) {
    SearchBox& b = *v->box;
    b.order = static_cast<int>(o);
    b.period = p;
    if (!b.exact) {
        lastHow_ = b.order;
        lastHowPeriod_ = p;
        saveSettings();
    }
    showTab(v);
}

void App::loadSearch(ListView* v, bool more) {
    SearchBox& b = *v->box;
    if (b.q.empty()) return;
    const int key = b.key();
    SearchBox::Tab& tab = b.tabs[key];
    if (tab.pagers.empty())
        for (int s : searchSources(b.what)) {
            Pager pg;
            pg.source = s;
            tab.pagers.push_back(pg);
        }
    // One row per account on top: any hashtag can be followed, known or not.
    if (b.what == Find::Tags && tab.heads.empty())
        for (const auto& other : b.tabs) // known from another order
            if (other.first % 10 == static_cast<int>(Find::Tags) && !other.second.heads.empty()) tab.heads = other.second.heads;
    if (b.what == Find::Tags && tab.heads.empty())
        for (size_t i = 0; i < sources_.size(); ++i) {
            auto src = sources_[i].src;
            if (!src->canFollowTags()) continue;
            auto h = std::make_shared<Post>();
            h->kind = ItemKind::Tag;
            h->platform = src->platform();
            h->tagName = b.q;
            h->id = "#" + b.q;
            h->followRef = "?";
            h->sortTime = static_cast<std::time_t>(4102444800LL) + 2000000 - static_cast<std::time_t>(i);
            stamp(h, static_cast<int>(i));
            tab.heads.push_back(h);
            jobs_->api(static_cast<int>(i), [this, ep = epoch_, src, h, q = b.q] {
                auto info = std::make_shared<PostPtr>();
                guardedText([&] {
                    *info = src->tagInfo(q);
                    return std::string();
                });
                jobs_->runOnMain([this, ep, h, info] {
                    if (ep != epoch_) return;
                    h->followRef.clear();
                    if (*info) {
                        h->iFollow = (*info)->iFollow;
                        h->postsCount = (*info)->postsCount;
                    }
                    dirty_ = true;
                });
            });
        }
    for (size_t i = 0; i < tab.pagers.size(); ++i) {
        Pager& pg = tab.pagers[i];
        if (b.where >= 0 && static_cast<int>(sources_[static_cast<size_t>(pg.source)].src->platform()) != b.where) continue;
        if (pg.loading || pg.end || !pg.error.empty()) continue;
        if (more ? !pg.requested || nowMs_ - pg.lastMs < 3000 : pg.requested) continue;
        searchStep(v, key, i);
    }
}

// One page of one account. By popularity where the server cannot sort: reads
// on by itself until the period is covered or the page budget is used up.
void App::searchStep(ListView* v, int key, size_t i) {
    SearchBox& b = *v->box;
    Pager& pg = b.tabs[key].pagers[i];
    pg.loading = pg.requested = true;
    pg.lastMs = nowMs_;
    auto src = sources_[static_cast<size_t>(pg.source)].src;
    auto cursor = pg.cursor;
    const bool popular = b.sortable() && b.order != 0;
    Ranking best;
    best.hot = b.order == static_cast<int>(Order::Hot);
    best.period = b.period;
    jobs_->api(pg.source, [this, ep = epoch_, serial = v->serial, v, i, src, cursor, q = b.q, what = b.what, exact = b.exact, si = pg.source, run = b.run, key, popular, best] {
        auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] {
            const Ranking* how = popular ? &best : nullptr;
            if (what != Find::Tags) return src->find(q, what, *cursor, how);
            // Hashtag: its posts, on the first page also similar hashtags.
            bool first = !cursor->started;
            FetchResult r = src->tag(q, *cursor, how);
            if (first && !exact && r.error.empty()) {
                PageCursor c;
                FetchResult tags = src->find(q, Find::Tags, c);
                int n = 0;
                for (PostPtr& t : tags.posts)
                    if (t->kind == ItemKind::Tag && n < 5) {
                        r.posts.push_back(t);
                        ++n;
                    }
            }
            return r;
        }));
        jobs_->runOnMain([this, ep, serial, v, i, src, res, si, run, key, popular, best, what] {
            if (ep != epoch_ || !viewAlive(v, serial) || !v->box || v->box->run != run) return;
            SearchBox::Tab& tab = v->box->tabs[key];
            Pager& pg = tab.pagers[i];
            const bool ranked = src->ranksSearch();
            const std::time_t start = popular && !best.hot ? best.since() : 0, until = popular ? best.until() : 0;
            std::set<std::string> have;
            for (const PostPtr& p : tab.all) have.insert(p->url.empty() ? p->key() : p->url);
            bool old = true, fresh = false;
            int posts = 0;
            for (PostPtr& p : res->posts) {
                stamp(p, si);
                if (p->kind == ItemKind::Post) {
                    const std::time_t t = p->createdAt ? p->createdAt : p->sortTime;
                    ++posts;
                    if (t >= start) old = false;
                    if (pg.oldest == 0 || t < pg.oldest) pg.oldest = t;
                    if (t < start || (until && t >= until)) {
                        fresh = true; // not wanted, but the page was not a repeat
                        continue;
                    }
                }
                // The same person/community/post through two servers: once.
                if (!have.insert(p->url.empty() ? p->key() : p->url).second) continue;
                fresh = true;
                tab.all.push_back(p);
            }
            pg.seen += posts;
            ++pg.pages;
            pg.end = res->end;
            pg.error = res->error;
            if (popular) {
                const int budget = ranked ? src->rankedPages(best.period) : best.hot ? 3 : kSearchPages;
                const bool more = pg.error.empty() && !pg.end && posts > 0 && fresh && !(old && !ranked) && pg.pages < budget;
                if (pg.pages > 1) pg.error.clear(); // only the rest is missing
                if (!more && !ranked) {
                    if (what == Find::Tags && !best.hot && !old && posts > 0 && !pg.end && pg.oldest > start)
                        toast(std::string(platformName(src->platform())) + ": die neuesten " + std::to_string(pg.seen) + " Beitr\xC3\xA4ge durchsucht, zur\xC3\xBC" "ck bis " + shortDate(pg.oldest), 5000);
                    pg.end = true;
                }
                if (more) {
                    if (v->box->key() == key) {
                        if (pg.pages == 1) rebuildSearch(v); // something to read at once
                        dirty_ = true;
                        searchStep(v, key, i);
                        return;
                    }
                    pg.end = false; // another order was chosen: goes on when this one is shown again
                    pg.requested = false;
                }
            }
            pg.loading = false;
            if (v->box->key() == key) rebuildSearch(v);
            dirty_ = true;
        });
    });
}

// How likely is this the account (or community) that was meant? want: what was
// typed, lower case, without '@'.
double App::profileScore(const Post& p, const std::string& want) {
    auto low = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const bool community = p.kind == ItemKind::Community;
    std::string handle = low(community ? p.tagName : p.author.handle), name = low(p.author.displayName);
    if (!handle.empty() && (handle[0] == '@' || handle[0] == '!')) handle.erase(0, 1);
    if (handle == want && want.find_first_of("@.") != std::string::npos) return 1000; // the full name
    const bool bsky = p.platform == Platform::Bluesky;
    const std::string local = handle.substr(0, handle.find(bsky ? '.' : '@'));
    auto match = [&](const std::string& s, double whole) { return s == want ? whole : s.compare(0, want.size(), want) == 0 ? whole / 2 : s.find(want) != std::string::npos ? whole / 4 : 0.0; };
    double v = match(local, 4) + match(name, 3);
    // Size: every factor of ten counts the same.
    v += 1.6 * std::log10(1.0 + p.followers) + 0.6 * std::log10(1.0 + p.postsCount);
    const bool lemmyUser = p.platform == Platform::Lemmy && !community; // "following" holds the comments
    if (lemmyUser) v += 0.6 * std::log10(1.0 + p.following);
    if (p.postsCount == 0 && !(lemmyUser && p.following > 0)) v -= 12; // nothing to see there
    if (community) return v;
    // A confirmed web site, or a domain as Bluesky handle, with that name.
    const bool domain = bsky && handle.size() > 12 && handle.compare(handle.size() - 12, 12, ".bsky.social") != 0;
    if (low(p.verified).find(want) != std::string::npos || (domain && local == want)) v += 6;
    else if (!p.verified.empty()) v += 2;
    const std::string about = low(p.body.plain()) + " " + name + " " + handle;
    for (const char* s : {"inoffiziell", "nicht offiziell", "kein offiziell", "unofficial", "not affiliated", "parodie", "parody", "fanaccount", "fan account", "fan-account"})
        if (about.find(s) != std::string::npos) {
            v -= 8;
            break;
        }
    if (p.iFollow) v += 4;
    if (p.lastActive && std::time(nullptr) - p.lastActive > 365 * 86400L) v -= 3;
    return v;
}

// Search inside one account or community.
void App::askInside(const PostPtr& who) {
    const std::string name = who->author.displayName;
    if (!platform::native()) {
        openKeyboard();
        keyboard_->title = "Suche bei " + name;
        keyboard_->done = [this, who](const std::string& text) {
            if (std::string q = trimmed(text); !q.empty()) openInside(who, q, Period::All);
        };
        return;
    }
    std::string note = who->platform == Platform::Mastodon || who->platform == Platform::Pixelfed
                           ? "Findet Beitr\xC3\xA4ge, die alle W\xC3\xB6rter enthalten. Die App liest dazu das Profil St\xC3\xBC" "ck f\xC3\xBCr St\xC3\xBC" "ck zur\xC3\xBC" "ck. Mit einem Datum geht es schneller."
                           : "Findet Beitr\xC3\xA4ge mit diesen W\xC3\xB6rtern. Datum und Stichwort d\xC3\xBCrfen auch leer bleiben.";
    form({{"title", "Suche bei " + name},
          {"note", note},
          {"button", "Suchen"},
          {"fields", {{{"key", "q"}, {"label", "Stichwort"}, {"hint", "zum Beispiel Klima"}, {"type", "search"}, {"value", ""}},
                      {{"key", "from"}, {"label", "Von (freiwillig)"}, {"hint", "10.05.2012"}, {"type", "date"}, {"value", ""}},
                      {{"key", "to"}, {"label", "Bis (freiwillig)"}, {"hint", "14.05.2012"}, {"type", "date"}, {"value", ""}}}}},
         [this, who](const std::map<std::string, std::string>& v) {
             auto get = [&](const char* k) { return v.count(k) ? trimmed(v.at(k)) : std::string(); };
             Period when = Period::All;
             const std::string q = get("q"), from = get("from"), to = get("to");
             if ((!from.empty() || !to.empty()) && !parseRange(from, to, when)) {
                 toast("Das Datum konnte ich nicht lesen. Bitte so: 10.05.2012", 4000);
                 return;
             }
             if (!q.empty() || when.kind == Period::Custom) openInside(who, q, when);
         });
}

void App::openInside(const PostPtr& who, const std::string& q, const Period& when) {
    const int si = sourceFor(*who);
    if (si < 0) return;
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Tag;
    v->title = (q.empty() ? periodName(when) : "\xE2\x80\x9E" + q + "\xE2\x80\x9C") + " bei " + who->author.displayName;
    v->insideWhen = when;
    v->inside = who;
    v->insideQuery = q;
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    Pager pg;
    pg.source = si;
    pg.fetch = [who, q, when](Source& s, PageCursor& c) { return s.searchIn(*who, q, when, c); };
    v->pagers.push_back(pg);
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

// How far the search got, with a way to go on.
void App::insideFooter(ListView* v) {
    if (!v->inside || v->loading) return;
    const Pager& pg = v->pagers[0];
    const PageCursor& c = *pg.cursor;
    if (c.scanned == 0 && (pg.end || v->all.empty())) return; // the server searched everything
    auto h = std::make_shared<Post>();
    h->kind = ItemKind::Header;
    if (pg.end && v->insideWhen.kind == Period::Custom) {
        h->id = "header:end";
        h->title = (v->all.empty() ? "Nichts gefunden: " : "Ende: ") + periodName(v->insideWhen);
    } else if (pg.end) {
        h->id = "header:end";
        h->title = (v->all.empty() ? "Nichts gefunden in " : "Ende: ") + std::to_string(c.scanned) + " Beitr\xC3\xA4gen";
    } else {
        h->id = "header:more";
        h->title = (v->all.empty() ? "Nichts bis " : "Durchsucht bis ") + shortDate(c.oldest);
    }
    v->list.items.push_back(h);
    v->list.modes.push_back(CardMode::Feed);
}

void App::rebuildSearch(ListView* v) {
    SearchBox& b = *v->box;
    SearchBox::Tab& tab = b.tabs[b.key()];
    std::string want = b.q;
    if (!want.empty() && want[0] == '@') want.erase(0, 1);
    auto low = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    want = low(want);
    // The most likely one first: the name, then how big and how alive it is.
    std::vector<PostPtr> found;
    std::map<const Post*, double> score;
    for (const PostPtr& p : tab.all) {
        if (b.where >= 0 && static_cast<int>(p->platform) != b.where) continue;
        found.push_back(p);
        if (p->kind == ItemKind::Account || p->kind == ItemKind::Community) score[p.get()] = profileScore(*p, want);
        if (p->kind == ItemKind::Tag) score[p.get()] = (low(p->tagName) == want ? 100 : 0) + std::log10(1.0 + p->postsCount);
    }
    std::stable_sort(found.begin(), found.end(), [&](const PostPtr& x, const PostPtr& y) {
        return x->kind == y->kind && x->kind != ItemKind::Post ? score[x.get()] > score[y.get()] : static_cast<int>(x->kind) < static_cast<int>(y->kind);
    });
    v->all.clear();
    std::map<int, int> count;
    for (size_t i = 0; i < found.size(); ++i) {
        PostPtr p = found[i];
        if (p->kind != ItemKind::Post) {
            if (b.what == Find::Tags && p->kind == ItemKind::Tag && low(p->tagName) == want) continue; // its posts are below anyway
            // "Alles" is an overview: a few of each kind, the headings lead to all of them.
            if (b.what == Find::All && ++count[static_cast<int>(p->kind)] > 4) continue;
            // rebuildView sorts by time: keep this order.
            p->sortTime = static_cast<std::time_t>(4102444800LL) - static_cast<std::time_t>(i);
        }
        v->all.push_back(p);
    }
    const bool content = !v->all.empty();
    v->rank.clear();
    if (b.sortable() && b.order != 0) {
        std::vector<PostPtr> posts;
        for (const PostPtr& p : v->all)
            if (p->kind == ItemKind::Post) posts.push_back(p);
        rankPosts(posts, 0, static_cast<Order>(b.order));
        for (size_t i = 0; i < posts.size(); ++i) v->rank[posts[i].get()] = static_cast<int>(i);
    }
    if (b.what == Find::Tags)
        for (const PostPtr& h : tab.heads)
            if (b.where < 0 || static_cast<int>(h->platform) == b.where) v->all.push_back(h);
    bool loading = false;
    int failed = 0, asked = 0;
    std::string error;
    for (const Pager& pg : tab.pagers) {
        Platform pl = sources_[static_cast<size_t>(pg.source)].src->platform();
        if (b.where >= 0 && static_cast<int>(pl) != b.where) continue;
        ++asked;
        loading |= pg.loading;
        if (!pg.error.empty()) {
            ++failed;
            error += (error.empty() ? "" : "\n") + std::string(platformName(pl)) + ": " + pg.error;
        }
    }
    // "Alles": what was typed can always be opened as a hashtag, even when no
    // server suggests it.
    if (b.what == Find::All && (content || !loading) && !tagOf(b.q).empty() && b.q[0] != '@' && b.q[0] != '!' && searchable(Find::Tags, b.where)) {
        const std::string t = tagOf(b.q);
        bool known = false;
        for (const PostPtr& p : v->all) known |= p->kind == ItemKind::Tag && low(p->tagName) == low(t);
        if (!known) {
            auto h = std::make_shared<Post>();
            h->kind = ItemKind::Tag;
            h->platform = Platform::Mastodon;
            h->tagName = t;
            h->id = "#" + t;
            h->followRef = "-";
            h->notifLine = "Beitr\xC3\xA4ge ansehen und folgen \xE2\x80\xBA";
            h->sortTime = static_cast<std::time_t>(4102444800LL) + 2000000;
            v->all.push_back(h);
        }
    }
    v->loading = loading;
    v->error = failed > 0 && v->all.empty() ? error : "";
    if (!loading && failed > 0 && (failed < asked || !content) && !v->all.empty() && error != b.shownError) toast(error, 4000);
    if (!loading) b.shownError = error;
    float y = v->list.y;
    int sel = v->list.sel;
    bool atTop = sel == 0 || v->list.items.empty() || (sel == 1 && y > LIST_TOP);
    rebuildView(v);
    if (!content && !loading && !v->list.items.empty()) { // only the rows for following
        auto h = std::make_shared<Post>();
        h->kind = ItemKind::Header;
        h->id = "header:none";
        h->title = failed > 0 ? "Beitr\xC3\xA4ge sind gerade nicht abrufbar" : b.what == Find::All ? "Sonst nichts gefunden" : b.ranged() && b.period != Period::All ? "Keine Beitr\xC3\xA4ge in diesem Zeitraum (" + std::string(periodName(b.period)) + ")"
                                                                                      : "Noch keine Beitr\xC3\xA4ge mit #" + b.q;
        v->list.items.push_back(h);
        v->list.modes.push_back(CardMode::Feed);
    }
    if (atTop) { // while results arrive the list stays at its beginning
        v->list.sel = 0;
        v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    }
}

std::string App::nothingFound(const SearchBox& b) const {
    std::string s = "Nichts gefunden f\xC3\xBCr \xE2\x80\x9E" + b.q + "\xE2\x80\x9C.";
    if (b.ranged() && b.period != Period::All) s += "\n\nGesucht wurde nur im gew\xC3\xA4hlten Zeitraum (" + std::string(periodName(b.period)) + "). Ein l\xC3\xA4ngerer findet vielleicht mehr.";
    if (b.where >= 0) s += "\n\nTippe oben auf \xE2\x80\x9E" "Alle\xE2\x80\x9C, um in allen Netzwerken zu suchen.";
    if ((b.what == Find::Posts || b.what == Find::All) && (b.where < 0 || b.where == static_cast<int>(Platform::Mastodon)))
        s += "\n\nViele Mastodon-Server durchsuchen Beitr\xC3\xA4ge gar nicht oder nur eigene. Hashtags findest du dort besser.";
    if (b.what == Find::Accounts) s += "\n\nMit dem vollen Namen @name@server findet dein Server auch unbekannte Profile.";
    if (b.what == Find::Communities) s += "\n\nMit dem vollen Namen name@server findet dein Server auch Communities, die er noch nicht kennt.";
    return s;
}

// Before anything is typed: recent searches and things to discover.
void App::searchHome(ListView* v) {
    v->all.clear();
    v->list = CardList{};
    v->loading = false;
    v->error.clear();
    v->page = std::make_unique<Page>();
    uint64_t serial = v->serial;
    v->page->build = [this, v, serial](std::vector<Row>& rows) {
        const SearchBox& b = *v->box;
        auto text = [&](const std::string& t) {
            Row r;
            r.type = Row::Text;
            r.label = t;
            rows.push_back(r);
        };
        auto head = [&](const std::string& t) {
            Row r;
            r.type = Row::Section;
            r.label = t;
            rows.push_back(r);
        };
        auto item = [&](Icon ic, const std::string& label, const std::string& sub, std::function<void()> fn, SDL_Color c = kAccent) {
            Row r;
            r.icon = static_cast<int>(ic);
            r.label = label;
            r.sub = sub;
            r.tap = std::move(fn);
            r.chevron = true;
            r.tint = c;
            rows.push_back(r);
        };
        switch (b.what) {
        case Find::All: text("W\xC3\xA4hle oben, was und wo du suchst. Tippe dann auf das Suchfeld."); break;
        case Find::Posts: text("Sucht W\xC3\xB6rter in Beitr\xC3\xA4gen. Bei Mastodon h\xC3\xA4ngt es vom Server ab, ob das geht."); break;
        case Find::Accounts: text("Findet Personen \xC3\xBC" "ber Namen oder @handle."); break;
        case Find::Tags: text("Zeigt Beitr\xC3\xA4ge mit einem Hashtag, aus allen Netzwerken gemischt oder nur aus einem. Du kannst jedem Hashtag folgen, auch wenn er nirgends vorgeschlagen wird."); break;
        case Find::Communities: text("Communities sind bei Lemmy die Themengruppen, wie Subreddits bei Reddit."); break;
        }
        const bool coms = !diceSources(Dice::Communities, b.where).empty(), tags = !diceSources(Dice::Tags, b.where).empty();
        auto dice = [&](const std::string& label, const std::string& sub, Dice d) { item(Icon::Star, label, sub, [this, d, where = b.where] { rollDice(d, where); }); };
        if ((coms || tags) && (b.what == Find::All || (b.what == Find::Communities && coms) || (b.what == Find::Tags && tags))) {
            head("ZUF\xC3\x84LLIG ENTDECKEN");
            if (b.what == Find::All && coms && tags) dice("\xC3\x9C" "berrasch mich", "Irgendeine beliebte Community oder ein Hashtag", Dice::Any);
            if (b.what != Find::Tags && coms) dice("Zuf\xC3\xA4llige Community", "Eine von 600 gro\xC3\x9F" "en bei Lemmy", Dice::Communities);
            if (b.what != Find::Communities && tags) dice("Zuf\xC3\xA4lliger Hashtag", "Gerade beliebt", Dice::Tags);
        }
        if (b.what == Find::Communities || b.what == Find::All) {
            bool first = true;
            for (int s : searchSources(Find::Communities)) {
                if (first) head("COMMUNITIES ENTDECKEN");
                first = false;
                const Source& src = *sources_[static_cast<size_t>(s)].src;
                SDL_Color c = platformColor(Platform::Lemmy);
                if (src.canAct()) item(Icon::Users, "Meine Communities", "Was du abonniert hast \xC2\xB7 " + src.displayName(), [this, s] { openCommunityList(s, "Subscribed"); }, c);
                item(Icon::Star, "Beliebte Communities", "Auf allen Lemmy-Servern", [this, s] { openCommunityList(s, "All"); }, c);
                if (b.what == Find::Communities) item(Icon::Home, "Communities auf " + src.server(), "Nur dieser Server", [this, s] { openCommunityList(s, "Local"); }, c);
            }
        }
        if ((b.what == Find::Accounts || b.what == Find::All) && (b.where < 0 || b.where == static_cast<int>(Platform::Mastodon)) && mediaSource() >= 0) {
            head("NACHRICHTEN");
            item(Icon::Users, "Medien im Fediverse", "Offizielle Accounts von Zeitungen und Sendern", [this] { openMedia(); }, platformColor(Platform::Mastodon));
        }
        bool tagHead = false;
        if (b.what == Find::Tags || b.what == Find::All)
            for (const SourceState& s : sources_)
                if (s.src->canFollowTags() && !tagHead) {
                    head("HASHTAGS");
                    tagHead = true;
                    item(Icon::Bookmark, "Meine Hashtags", "Denen du folgst", [this] { openFollowedTags(); });
                }
        if (b.what == Find::Tags || b.what == Find::All)
            for (int s : searchSources(Find::Tags)) {
                const Source& src = *sources_[static_cast<size_t>(s)].src;
                if (src.platform() != Platform::Mastodon) continue;
                if (b.where >= 0 && b.where != static_cast<int>(Platform::Mastodon)) continue;
                if (!tagHead) head("HASHTAGS");
                item(Icon::Star, "Angesagte Hashtags", "Heute beliebt auf " + src.server(), [this, s] { openTrends(s); }, platformColor(Platform::Mastodon));
                break;
            }
        bool any = false;
        for (const Recent& r : recent_) {
            if (b.what != Find::All && r.what != b.what) continue;
            if (!any) head("ZULETZT GESUCHT");
            any = true;
            std::string sub = std::string(kWhat[static_cast<int>(r.what)]) + " \xC2\xB7 " + (r.where < 0 ? (r.what == Find::Communities ? "Lemmy" : "alle Netzwerke") : platformName(static_cast<Platform>(r.where)));
            std::string label = (r.what == Find::Tags ? "#" : r.what == Find::Communities ? "!" : "") + r.q;
            item(Icon::Search, label, sub, [this, v, serial, r] {
                if (!viewAlive(v, serial)) return;
                v->box->what = searchable(r.what, -1) ? r.what : Find::All;
                v->box->where = searchable(v->box->what, r.where) ? r.where : -1;
                runSearch(v, r.q);
            }, kDim);
        }
        if (any) {
            Row r;
            r.type = Row::Button;
            r.label = "Suchverlauf l\xC3\xB6schen";
            r.tap = [this] {
                recent_.clear();
                saveSettings();
            };
            rows.push_back(r);
        }
    };
}

void App::openCommunityList(int source, const std::string& listing) {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Follows;
    v->title = listing == "Subscribed" ? "Meine Communities" : listing == "All" ? "Beliebte Communities" : "Communities auf " + sources_[static_cast<size_t>(source)].src->server();
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    Pager pg;
    pg.source = source;
    pg.fetch = [listing](Source& s, PageCursor& c) { return s.communities(c, listing); };
    v->pagers.push_back(pg);
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openFollowedTags() {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Follows;
    v->title = "Meine Hashtags";
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (!sources_[i].src->canFollowTags()) continue;
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [](Source& s, PageCursor& c) { return s.followedTags(c); };
        v->pagers.push_back(pg);
    }
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openTrends(int source) {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Follows;
    v->title = "Angesagte Hashtags";
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    Pager pg;
    pg.source = source;
    pg.fetch = [](Source& s, PageCursor& c) { return s.trendingTags(c); };
    v->pagers.push_back(pg);
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

// Search field and the two rows of choices.
void App::drawSearchTop(ListView& v) {
    SearchBox& b = *v.box;
    ListView* raw = &v;
    const int y = SAFE_TOP, fh = S(40);
    int x = S(12);
    if (!v.root) {
        int is = S(24);
        shapes_->icon(Icon::Back, S(14), y + (S(52) - is) / 2, is, kText);
        addHit({0, y, S(52), S(52)}, "back", [this] { goBack(); });
        x = S(50);
    }
    SDL_Rect f{x, y + S(8), W - x - S(12), fh};
    shapes_->roundRect(f, fh / 2, {44, 44, 56, 255});
    const int is = S(18), ts = S(16);
    shapes_->icon(Icon::Search, f.x + S(13), f.y + (fh - is) / 2, is, kDim);
    std::string shown = b.q.empty() ? placeholder(b.what) : (b.what == Find::Tags ? "#" : b.what == Find::Communities ? "!" : "") + b.q;
    text_->drawClipped(shown, f.x + S(40), f.y + (fh - text_->lineHeight(ts)) / 2, f.w - S(84), ts, FontStyle::Regular, b.q.empty() ? kDim : kText);
    addHit(f, "searchfield", [this] { searchInput(); });
    if (b.q.empty() && v.root) {
        drawDice(f.x + f.w - S(34), f.y + (fh - S(20)) / 2, S(20), kAccent, {44, 44, 56, 255});
        const Dice d = b.what == Find::Communities ? Dice::Communities : b.what == Find::Tags ? Dice::Tags : Dice::Any;
        addHit({f.x + f.w - S(46), y, S(58), S(52)}, "roll", [this, d, where = b.where] { rollDice(d, where); });
    }
    if (!b.q.empty() && v.root) {
        shapes_->icon(Icon::Close, f.x + f.w - S(32), f.y + (fh - is) / 2, is, kDim);
        addHit({f.x + f.w - S(46), y, S(58), S(52)}, "searchclear", [this, raw] { runSearch(raw, ""); });
    }
    // Rows
    const int ch = S(32), cs = S(13);
    auto row = [&](int line, const char* title, int n, std::function<std::string(int)> name, std::function<bool(int)> on, std::function<bool(int)> enabled,
                   std::function<SDL_Color(int)> color, std::function<void(int)> tap) {
        int ry = y + S(54) + line * S(39);
        const int lw = S(34);
        int cx = S(12) + lw - static_cast<int>(b.scroll[line]);
        int start = cx, onLeft = 0, onRight = 0;
        for (int i = 0; i < n; ++i) {
            std::string label = name(i);
            if (label.empty()) continue;
            int w = static_cast<int>(text_->measure(label, cs, FontStyle::Bold)) + S(18);
            SDL_Rect r{cx, ry, w, ch};
            SDL_Color c = color(i);
            auto mix = [&](Uint8 a, int base) { return static_cast<Uint8>(a * 45 / 100 + base * 55 / 100); };
            shapes_->roundRect(r, ch / 2, on(i) ? SDL_Color{mix(c.r, 20), mix(c.g, 20), mix(c.b, 26), 255} : SDL_Color{36, 36, 46, 255});
            text_->draw(label, cx + S(9), ry + (ch - text_->lineHeight(cs)) / 2, cs, FontStyle::Bold, on(i) ? kText : enabled(i) ? kDim : kFaint);
            addHit({cx - S(3), ry - S(3), w + S(6), S(38)}, std::string(line == 0 ? "what|" : line == 1 ? "where|" : "how|") + label, [tap, i] { tap(i); });
            if (on(i)) onLeft = cx - start, onRight = onLeft + w;
            cx += w + S(5);
        }
        b.width[line] = cx - start + lw + S(20);
        // A choice made elsewhere (typed "#...", a recent search) must be in view.
        if (b.shownChoice[line] != onLeft) {
            b.shownChoice[line] = onLeft;
            float room = static_cast<float>(W - S(12) - lw - S(12));
            float to = std::clamp(b.scroll[line], std::max(0.0f, onRight - room), static_cast<float>(onLeft));
            if (to != b.scroll[line]) {
                b.scroll[line] = to;
                dirty_ = true;
            }
        }
        // The title stays in place, choices scroll below it.
        fillRect({0, ry - S(3), S(12) + lw - S(4), S(38)}, {20, 20, 26, 255});
        text_->draw(title, S(12), ry + (ch - text_->lineHeight(S(13))) / 2, S(13), FontStyle::Bold, kDim);
    };
    row(0, "Was", kWhatCount, [](int i) { return std::string(kWhat[i]); }, [&](int i) { return static_cast<int>(b.what) == i; },
        [&](int i) { return searchable(static_cast<Find>(i), -1); }, [](int) { return kAccent; }, [this, raw](int i) { setWhat(raw, static_cast<Find>(i)); });
    // -1 = all, then the networks with an account
    row(1, "Wo", kPlatformCount + 1,
        [&](int i) {
            if (i == 0) return std::string("Alle");
            for (const SourceState& s : sources_)
                if (static_cast<int>(s.src->platform()) == i - 1) return std::string(platformName(static_cast<Platform>(i - 1)));
            return std::string();
        },
        [&](int i) { return b.where == i - 1; }, [&](int i) { return searchable(b.what, i - 1); },
        [](int i) { return i == 0 ? kAccent : platformColor(static_cast<Platform>(i - 1)); }, [this, raw](int i) { setWhere(raw, i - 1); });
    if (!b.sortable()) return;
    static const Order kHow[] = {Order::New, Order::Top, Order::Hot, Order::Talk};
    row(2, "Wie", 4,
        [&](int i) { return orderName(kHow[i]) + (b.ranged() && static_cast<int>(kHow[i]) == b.order ? std::string(" \xC2\xB7 ") + periodName(b.period) : ""); },
        [&](int i) { return static_cast<int>(kHow[i]) == b.order; }, [](int) { return true; }, [](int) { return kAccent; },
        [this, raw](int i) {
            const Order o = kHow[i];
            if (o != Order::Top && o != Order::Talk) {
                setHow(raw, o, raw->box->period);
                return;
            }
            uint64_t serial = raw->serial;
            openPeriodMenu(o, static_cast<int>(o) == raw->box->order, raw->box->period, [this, raw, serial, o](Period p) {
                if (viewAlive(raw, serial)) setHow(raw, o, p);
            });
        });
}
