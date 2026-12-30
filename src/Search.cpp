// The search page of the phone interface: WHAT (posts, profiles, hashtags,
// communities) and WHERE (all networks or one) stay visible above the
// results and can be changed without typing again.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>

using namespace ui;

namespace {
const char* const kWhat[] = {"Alles", "Beitr\xC3\xA4ge", "Profile", "Hashtags", "Communities"};
constexpr int kWhatCount = 5;

std::string trimmed(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    return s;
}
// "Retro Gaming" / "#RetroGaming" -> "RetroGaming"
std::string tagOf(const std::string& q) {
    std::string t;
    for (char c : q)
        if (!std::isspace(static_cast<unsigned char>(c)) && c != '#') t += c;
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

void App::loadSearch(ListView* v, bool more) {
    SearchBox& b = *v->box;
    if (b.q.empty()) return;
    const int key = static_cast<int>(b.what);
    SearchBox::Tab& tab = b.tabs[key];
    if (tab.pagers.empty())
        for (int s : searchSources(b.what)) {
            Pager pg;
            pg.source = s;
            tab.pagers.push_back(pg);
        }
    // One row per account on top: any hashtag can be followed, known or not.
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
        pg.loading = pg.requested = true;
        pg.lastMs = nowMs_;
        auto src = sources_[static_cast<size_t>(pg.source)].src;
        auto cursor = pg.cursor;
        std::string q = b.q;
        Find what = b.what;
        bool exact = b.exact;
        int si = pg.source, run = b.run;
        jobs_->api(si, [this, ep = epoch_, serial = v->serial, v, i, src, cursor, q, what, exact, si, run, key] {
            auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] {
                if (what != Find::Tags) return src->find(q, what, *cursor);
                // Hashtag: its posts, on the first page also similar hashtags.
                bool first = !cursor->started;
                FetchResult r = src->tag(q, *cursor);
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
            jobs_->runOnMain([this, ep, serial, v, i, res, si, run, key] {
                if (ep != epoch_ || !viewAlive(v, serial) || !v->box || v->box->run != run) return;
                SearchBox::Tab& tab = v->box->tabs[key];
                Pager& pg = tab.pagers[i];
                pg.loading = false;
                pg.end = res->end;
                pg.error = res->error;
                std::set<std::string> have;
                for (const PostPtr& p : tab.all) have.insert(p->url.empty() ? p->key() : p->url);
                for (PostPtr& p : res->posts) {
                    stamp(p, si);
                    // The same person/community/post through two servers: once.
                    if (have.insert(p->url.empty() ? p->key() : p->url).second) tab.all.push_back(p);
                }
                if (static_cast<int>(v->box->what) == key) rebuildSearch(v);
                dirty_ = true;
            });
        });
    }
}

void App::rebuildSearch(ListView* v) {
    SearchBox& b = *v->box;
    SearchBox::Tab& tab = b.tabs[static_cast<int>(b.what)];
    std::string want = b.q;
    if (!want.empty() && want[0] == '@') want.erase(0, 1);
    auto low = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    want = low(want);
    std::vector<PostPtr> exact, rest;
    for (const PostPtr& p : tab.all) {
        if (b.where >= 0 && static_cast<int>(p->platform) != b.where) continue;
        // Exactly what was typed comes first.
        bool hit = false;
        if (p->kind == ItemKind::Community) hit = low(p->tagName).compare(0, want.size(), want) == 0 && (p->tagName.size() == want.size() || p->tagName[want.size()] == '@');
        if (p->kind == ItemKind::Account) {
            std::string h = low(p->author.handle);
            if (!h.empty() && h[0] == '@') h.erase(0, 1);
            hit = h.compare(0, want.size(), want) == 0 && (h.size() == want.size() || h[want.size()] == '@' || h[want.size()] == '.');
        }
        if (p->kind == ItemKind::Tag) hit = low(p->tagName) == want;
        (hit ? exact : rest).push_back(p);
    }
    exact.insert(exact.end(), rest.begin(), rest.end());
    v->all.clear();
    std::map<int, int> count;
    size_t exactCount = exact.size() - rest.size();
    for (size_t i = 0; i < exact.size(); ++i) {
        PostPtr p = exact[i];
        if (p->kind != ItemKind::Post) {
            if (b.what == Find::Tags && p->kind == ItemKind::Tag && low(p->tagName) == want) continue; // its posts are below anyway
            // "Alles" is an overview: a few of each kind, the headings lead to all of them.
            if (b.what == Find::All && ++count[static_cast<int>(p->kind)] > 4) continue;
            // rebuildView sorts by time: keep this order.
            p->sortTime = static_cast<std::time_t>(4102444800LL) - static_cast<std::time_t>(i) + (i < exactCount ? 1000000 : 0);
        }
        v->all.push_back(p);
    }
    const bool content = !v->all.empty();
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
        h->title = failed > 0 ? "Beitr\xC3\xA4ge sind gerade nicht abrufbar" : b.what == Find::All ? "Sonst nichts gefunden" : "Noch keine Beitr\xC3\xA4ge mit #" + b.q;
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
            addHit({cx - S(3), ry - S(3), w + S(6), S(38)}, std::string(line == 0 ? "what|" : "where|") + label, [tap, i] { tap(i); });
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
}
