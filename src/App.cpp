#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <stb/stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>

using namespace ui;

App::App(AppOptions opt) : opt_(std::move(opt)) {}

App::~App() {
    http::abortAll();
    if (jobs_) jobs_->stop();
    images_.reset();
    text_.reset();
    shapes_.reset();
    for (SDL_GameController* c : pads_) SDL_GameControllerClose(c);
    if (screen_) SDL_DestroyTexture(screen_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
    http::cleanup();
}

// =================================================================== setup

bool App::initSdl() {
    if (opt_.headless) SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
    touch = opt_.touch;
    if (touch) {
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1"); // PC: the mouse is a finger
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    Uint32 wflags = SDL_WINDOW_SHOWN;
    if (opt_.fullscreen) wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (touch) wflags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    window_ = SDL_CreateWindow("pocketfedi", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, opt_.winW > 0 ? opt_.winW : W,
                               opt_.winH > 0 ? opt_.winH : H, wflags);
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return false;
    }
    Uint32 rflags = opt_.headless ? (SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE)
                                  : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    renderer_ = SDL_CreateRenderer(window_, -1, rflags);
    if (!renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_TARGETTEXTURE);
    if (!renderer_) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return false;
    }
    SDL_RendererInfo info;
    SDL_GetRendererInfo(renderer_, &info);
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(renderer_, &ow, &oh);
    std::fprintf(stderr, "renderer: %s, output %dx%d, max texture %dx%d\n", info.name, ow, oh,
                 info.max_texture_width, info.max_texture_height);
    if (touch) {
        density_ = opt_.density;
        if (density_ <= 0) {
            float dpi = 160;
            if (SDL_GetDisplayDPI(0, &dpi, nullptr, nullptr) != 0 || dpi < 80) dpi = 160;
            density_ = std::clamp(dpi / 160.0f, 1.0f, 5.0f);
        }
    } else {
        screen_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, W, H);
        if (!screen_) {
            std::fprintf(stderr, "render target: %s\n", SDL_GetError());
            return false;
        }
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        if (SDL_IsGameController(i))
            if (SDL_GameController* c = SDL_GameControllerOpen(i)) pads_.push_back(c);
    if (!touch) SDL_ShowCursor(SDL_DISABLE);
    return true;
}

void App::startSources() {
    std::string err;
    cfg_ = Config{};
    if (!cfg_.load(opt_.configPath, err) && !touch) {
        warnings_.push_back(err);
        return;
    }
    if (touch) {
        std::string none;
        user_ = Config{};
        user_.load(opt_.userConfigPath, none);
    }
    // Display settings: config.ini (in demo mode the user's, not demo.ini),
    // then settings.ini, which the menu writes.
    Config display = cfg_;
    if (!opt_.userConfigPath.empty() && opt_.userConfigPath != opt_.configPath) {
        Config user;
        std::string ignored;
        if (user.load(opt_.userConfigPath, ignored)) display = user;
    }
    fs_ = std::clamp(display.getInt("general", "font_size", touch ? 16 : 19), 12, 26);
    showSensitive_ = display.getBool("general", "show_sensitive", false);
    Config saved;
    std::string ignored;
    if (saved.load(opt_.baseDir + "/settings.ini", ignored)) {
        fs_ = std::clamp(saved.getInt("display", "font_size", fs_), 12, 26);
        showSensitive_ = saved.getBool("display", "show_sensitive", showSensitive_);
        order_ = static_cast<Order>(std::clamp(saved.getInt("display", "order", 0), 0, 4));
        volume_ = std::clamp(saved.getInt("display", "volume", volume_), 0, 130);
        recent_.clear();
        for (int i = 0; i < 12; ++i) {
            std::string q = saved.get("search", "q" + std::to_string(i));
            Recent r;
            int what = 0, used = 0;
            // "what:where:text"; older versions wrote only the text
            if (std::sscanf(q.c_str(), "%d:%d:%n", &what, &r.where, &used) == 2 && used > 0) {
                r.what = static_cast<Find>(std::clamp(what, 0, 4));
                r.where = std::clamp(r.where, -1, kPlatformCount - 1);
                q.erase(0, static_cast<size_t>(used));
            }
            r.q = q;
            if (!r.q.empty()) recent_.push_back(r);
        }
    }
    savedFs_ = fs_;
    if (opt_.fontSize > 0) fs_ = std::clamp(opt_.fontSize, 12, 26);
    if (touch) {
        if (opt_.fontSize > 0) savedFs_ = fs_;
        relayout();
    }
    VideoPlayer::configure(display.getBool("video", "fast", true), display.getBool("video", "cpu_boost", true));
    auto list = createSources(cfg_, warnings_, opt_.demo ? nullptr : sessions_);
    for (auto& s : list) {
        SourceState st;
        st.src = std::move(s);
        sources_.push_back(std::move(st));
    }
    for (const std::string& w : warnings_) std::fprintf(stderr, "config: %s\n", w.c_str());
    for (const SourceState& s : sources_)
        std::fprintf(stderr, "Quelle: %s %s [%s]\n", platformName(s.src->platform()), s.src->displayName().c_str(),
                     s.src->section.c_str());
    buildFilters();
    if (sources_.empty()) std::fprintf(stderr, "Keine Quellen: [mastodon]/[bluesky]/[lemmy] in config.ini pr\xC3\xBC" "fen\n");
}

// =============================================================== feed data

void App::refresh() {
    // At most one full reload every 10 seconds (SELECT can be pressed fast).
    if (lastRefreshMs_ != 0 && nowMs_ - lastRefreshMs_ < 10000) {
        if (!touch) toast("Bitte kurz warten \xE2\x80\xA6");
        else toast("Gerade erst geladen", 1500);
        return;
    }
    lastRefreshMs_ = nowMs_ == 0 ? 1 : nowMs_;
    limitToastShown_ = false;
    pinned_.clear();
    for (size_t i = 0; i < sources_.size(); ++i) refreshSource(i);
}

void App::refreshSource(size_t i) {
    // Popularity needs a selection to choose from: up to 3 pages per account.
    const int pages = order_ == Order::New || order_ == Order::Mix ? 1 : 3;
    {
        SourceState& s = sources_[i];
        if (s.loading) { // a page is on its way: reload right after it
            s.again = true;
            return;
        }
        s.loading = true;
        s.lastRequestMs = nowMs_;
        s.everRequested = true;
        auto src = s.src;
        Platform plat = src->platform();
        jobs_->api(static_cast<int>(i), [this, ep = epoch_, src, plat, i, pages]() {
            auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] {
                FetchResult r = src->fetch(true);
                for (int k = 1; k < pages && r.error.empty() && !r.end && !r.posts.empty(); ++k) {
                    FetchResult more = src->fetch(false);
                    if (!more.error.empty()) break; // the first page is enough
                    r.end = more.end;
                    r.posts.insert(r.posts.end(), more.posts.begin(), more.posts.end());
                }
                return r;
            }));
            jobs_->runOnMain([this, ep, res, plat, i]() {
                if (ep != epoch_) return;
                SourceState& st = sources_[i];
                st.loading = false;
                if (st.again) {
                    st.again = false;
                    refreshSource(i);
                }
                st.error = res->error;
                st.end = res->end;
                if (!res->error.empty()) {
                    if (!touch) toast(std::string(platformName(plat)) + ": " + res->error); // phone: strip below the top bar
                    std::fprintf(stderr, "%s: %s\n", platformName(plat), res->error.c_str());
                    return;
                }
                st.lastOk = std::time(nullptr);
                std::fprintf(stderr, "%s (%s): %zu Beitr\xC3\xA4ge geladen\n", platformName(plat),
                             st.src->displayName().c_str(), res->posts.size());
                if (res->posts.empty()) {
                    std::string hint = plat == Platform::Lemmy     ? " (keine Communities abonniert? listing = All probieren)"
                                       : plat == Platform::Bluesky ? " (folgst du jemandem? feed = discover probieren)"
                                                                   : "";
                    st.error.clear();
                    toast(std::string(platformName(plat)) + ": Timeline leer" + hint);
                    std::fprintf(stderr, "%s: Timeline leer%s\n", platformName(plat), hint.c_str());
                }
                mergePosts(plat, std::move(res->posts), true, static_cast<int>(i));
            });
        });
    }
}

void App::loadMore() {
    // The feed keeps at most max_posts posts. Older pages are not requested
    // beyond that (otherwise new pages would be cut off again right away and
    // requested over and over).
    if (all_.size() >= maxPosts()) {
        if (!limitToastShown_)
            toast(touch ? "Ende des Feeds. Zum Aktualisieren ganz oben nach unten ziehen."
                        : "Feed-Ende: max_posts erreicht (SELECT l\xC3\xA4" "dt neu)");
        limitToastShown_ = true;
        return;
    }
    for (size_t i = 0; i < sources_.size(); ++i) {
        SourceState& s = sources_[i];
        if (s.loading || s.end || !s.error.empty()) continue;
        if (!filterMatchesSource(static_cast<int>(i))) continue;
        // At most one page per source every 3 seconds.
        if (s.everRequested && nowMs_ - s.lastRequestMs < 3000) continue;
        s.loading = true;
        s.lastRequestMs = nowMs_;
        s.everRequested = true;
        auto src = s.src;
        Platform plat = src->platform();
        jobs_->api(static_cast<int>(i), [this, ep = epoch_, src, plat, i]() {
            auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] { return src->fetch(false); }));
            jobs_->runOnMain([this, ep, res, plat, i]() {
                if (ep != epoch_) return;
                SourceState& st = sources_[i];
                st.loading = false;
                if (st.again) {
                    st.again = false;
                    refreshSource(i);
                }
                st.end = res->end || res->posts.empty();
                if (!res->error.empty()) {
                    st.error = res->error;
                    toast(std::string(platformName(plat)) + ": " + res->error);
                    return;
                }
                mergePosts(plat, std::move(res->posts), false, static_cast<int>(i));
            });
        });
    }
}

size_t App::maxPosts() const {
    return static_cast<size_t>(std::clamp(cfg_.getInt("general", "max_posts", 600), 100, 3000));
}

void App::mergePosts(Platform, std::vector<PostPtr> posts, bool reset, int sourceIndex) {
    for (PostPtr& p : posts) stamp(p, sourceIndex);
    std::string selKey = (feed_.sel < static_cast<int>(feed_.items.size())) ? feed_.items[feed_.sel]->key() : "";
    std::unordered_map<std::string, size_t> index;
    for (size_t i = 0; i < all_.size(); ++i) index[all_[i]->key()] = i;
    for (PostPtr& p : posts) {
        auto it = index.find(p->key());
        if (it != index.end()) {
            // keep the feed position of the first sighting, refresh the data
            std::time_t st = all_[it->second]->sortTime;
            p->sortTime = std::max(p->sortTime, st);
            all_[it->second] = p;
        } else {
            index[p->key()] = all_.size();
            all_.push_back(p);
        }
    }
    std::stable_sort(all_.begin(), all_.end(),
                     [](const PostPtr& a, const PostPtr& b) { return a->sortTime > b->sortTime; });
    // Only a reload trims the feed; pages loaded by scrolling are kept (see loadMore).
    if (reset && all_.size() > maxPosts()) all_.resize(maxPosts());
    for (SourceState& st : sources_) st.count = 0;
    for (const PostPtr& p : all_)
        if (p->source >= 0 && p->source < static_cast<int>(sources_.size())) ++sources_[p->source].count;
    cardCache_.clear();
    rebuildVisible();
    if (!selKey.empty()) {
        for (size_t i = 0; i < feed_.items.size(); ++i) {
            if (feed_.items[i]->key() == selKey) {
                feed_.sel = static_cast<int>(i);
                break;
            }
        }
    }
    // First load without a saved position: stay at the newest post while the
    // other accounts are still arriving.
    if (initialPhase_ && !userMoved_ && !restorePending_) {
        feed_.sel = 0;
        feed_.y = feed_.target = LIST_TOP;
    }
    tryRestore();
    bool loading = false;
    for (const SourceState& st : sources_) loading |= st.loading;
    if (!loading) initialPhase_ = false;
}

void App::loadState() {
    // Scripted test runs start at the top unless asked otherwise.
    if (!opt_.script.empty() && !opt_.withState) return;
    Config st;
    std::string err;
    if (!st.load(opt_.baseDir + "/state.ini", err)) return;
    savedKey_ = st.get("feed", "key");
    seenTime_ = static_cast<std::time_t>(std::atoll(st.get("feed", "seen").c_str()));
    restorePending_ = !savedKey_.empty() || seenTime_ > 0;
}

void App::saveState() {
    if (feed_.items.empty() || (!opt_.script.empty() && !opt_.withState)) return;
    std::string key = feed_.items[std::clamp(feed_.sel, 0, static_cast<int>(feed_.items.size()) - 1)]->key();
    std::string path = opt_.baseDir + "/state.ini";
    FILE* f = std::fopen((path + ".tmp").c_str(), "w");
    if (!f) return;
    std::fprintf(f, "; reading position, written by pocketfedi\n[feed]\nkey = %s\nseen = %lld\n", key.c_str(),
                 static_cast<long long>(seenTime_));
    std::fclose(f);
    std::rename((path + ".tmp").c_str(), path.c_str());
    lastSavedKey_ = key;
}

// After the first pages arrived: jump to the post read last time (or the
// first one older than what was seen). Stops as soon as the user moves.
void App::tryRestore() {
    if (order_ != Order::New) restorePending_ = false; // a position in time only makes sense there
    if (!restorePending_ || userMoved_ || feed_.items.empty()) return;
    int target = -1;
    for (size_t i = 0; i < feed_.items.size(); ++i)
        if (feed_.items[i]->key() == savedKey_) target = static_cast<int>(i);
    if (target < 0 && seenTime_ > 0)
        for (size_t i = 0; i < feed_.items.size() && target < 0; ++i)
            if (feed_.items[i]->sortTime <= seenTime_) target = static_cast<int>(i);
    bool loading = false;
    for (const SourceState& s : sources_) loading |= s.loading;
    if (target >= 0) {
        feed_.sel = target;
        feed_.y = feed_.target = LIST_TOP;
    }
    if (!loading) {
        restorePending_ = false;
        int n = newCount();
        if (n > 0) toast(std::to_string(n) + (n == 1 ? " neuer Beitrag" : " neue Beitr\xC3\xA4ge") + " \xE2\x96\xB2", 3000);
    }
}

int App::newCount() const {
    if (seenTime_ <= 0 || order_ != Order::New) return 0;
    int n = 0;
    for (const PostPtr& p : feed_.items)
        if (p->sortTime > seenTime_) ++n;
    return n;
}

void App::buildFilters() {
    filters_.clear();
    filters_.push_back({"Alle", -1, -1});
    for (int p = 0; p < kPlatformCount; ++p) {
        std::vector<int> idx;
        for (size_t i = 0; i < sources_.size(); ++i)
            if (static_cast<int>(sources_[i].src->platform()) == p) idx.push_back(static_cast<int>(i));
        if (idx.empty()) continue;
        filters_.push_back({platformName(static_cast<Platform>(p)), p, -1});
        if (idx.size() > 1)
            for (int i : idx)
                filters_.push_back({std::string(platformName(static_cast<Platform>(p))) + ": " +
                                        sources_[i].src->displayName(),
                                    p, i});
    }
    filter_ = 0;
}

bool App::filterMatches(const Post& p) const {
    if (filters_.empty()) return true;
    const FilterOption& f = filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)];
    if (f.source >= 0) return p.source == f.source;
    return f.platform < 0 || static_cast<int>(p.platform) == f.platform;
}

bool App::filterMatchesSource(int source) const {
    if (filters_.empty()) return true;
    const FilterOption& f = filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)];
    if (f.source >= 0) return source == f.source;
    return f.platform < 0 || static_cast<int>(sources_[source].src->platform()) == f.platform;
}

std::string App::filterName() const {
    if (filters_.empty()) return "Alle";
    return filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)].label;
}

void App::cycleFilter(int d) {
    int n = static_cast<int>(filters_.size());
    if (n == 0) return;
    filter_ = (filter_ + d + n) % n;
    feed_.items.clear(); // nothing keeps its place
    feed_.sel = 0;
    rebuildVisible();
    feed_.sel = 0;
    feed_.y = feed_.target = LIST_TOP;
    views_.clear();
}

const char* App::orderName(Order o) {
    switch (o) {
    case Order::New: return "Neueste";
    case Order::Hot: return "Angesagt";
    case Order::Top: return "Top 24 Std.";
    case Order::Talk: return "Viel diskutiert";
    case Order::Mix: return "Gemischt";
    }
    return "";
}

void App::setOrder(Order o) {
    if (o == order_) return;
    bool morePages = o != Order::New && o != Order::Mix && (order_ == Order::New || order_ == Order::Mix);
    order_ = o;
    pinned_.clear();
    feed_.items.clear();
    feed_.sel = 0;
    restorePending_ = false;
    rebuildVisible();
    feed_.y = feed_.target = LIST_TOP;
    views_.clear();
    saveSettings();
    // Choosing the best posts needs more than one page per account.
    if (morePages) {
        lastRefreshMs_ = 0;
        refresh();
    }
}

// items are sorted by time (newest first); [0, frozen) stays as it is.
void App::orderFeed(std::vector<PostPtr>& items, size_t frozen) const {
    if (order_ == Order::New || items.size() <= frozen) return;
    if (order_ == Order::Mix) {
        // One post of each account in turn, newest first.
        std::map<int, std::deque<PostPtr>> queues;
        std::vector<int> turn;
        for (size_t i = frozen; i < items.size(); ++i) {
            if (!queues.count(items[i]->source)) turn.push_back(items[i]->source);
            queues[items[i]->source].push_back(items[i]);
        }
        size_t at = frozen;
        while (at < items.size())
            for (int s : turn) {
                auto& q = queues[s];
                if (q.empty()) continue;
                items[at++] = q.front();
                q.pop_front();
            }
    } else {
        // Numbers differ a lot between the networks (thousands of likes on
        // Bluesky, a dozen on a small server): compare every post with what
        // is usual in its own network (standard score of the logarithm).
        auto weight = [&](const Post& p) {
            double e = order_ == Order::Talk ? p.replies
                       : p.hasScore          ? std::max(0, p.score) + p.replies
                                             : p.likes + 2.0 * p.boosts + p.replies;
            return std::log2(1 + std::max(0.0, e));
        };
        struct Stat {
            double n = 0, sum = 0, sq = 0;
        };
        std::map<Platform, Stat> stats;
        for (const PostPtr& p : items) {
            Stat& st = stats[p->platform];
            double w = weight(*p);
            st.n += 1;
            st.sum += w;
            st.sq += w * w;
        }
        std::time_t now = std::time(nullptr) + http::clockOffset();
        std::unordered_map<const Post*, double> score;
        for (const PostPtr& p : items) {
            const Stat& st = stats[p->platform];
            double mean = st.sum / st.n, dev = std::sqrt(std::max(0.0, st.sq / st.n - mean * mean));
            double hours = std::max(0.0, static_cast<double>(now - p->sortTime) / 3600);
            double v = (weight(*p) - mean) / std::max(dev, 0.7);
            if (order_ == Order::Top) v -= hours > 24 ? 100 + hours : 0; // older ones follow after the day's best
            else v -= hours / (order_ == Order::Hot ? 8 : 16);
            score[p.get()] = v;
        }
        std::stable_sort(items.begin() + static_cast<long>(frozen), items.end(),
                         [&](const PostPtr& a, const PostPtr& b) { return score[a.get()] > score[b.get()]; });
    }
    if (!pinned_.empty())
        for (size_t i = frozen; i < items.size(); ++i)
            if (items[i]->key() == pinned_) {
                std::rotate(items.begin() + static_cast<long>(frozen), items.begin() + static_cast<long>(i), items.begin() + static_cast<long>(i) + 1);
                break;
            }
}

void App::openOrderMenu() {
    auto m = std::make_unique<ActionMenu>();
    m->title = "Reihenfolge im Feed";
    const std::pair<Order, const char*> all[] = {{Order::New, "Neueste zuerst"},
                                                 {Order::Hot, "Angesagt: beliebt und frisch"},
                                                 {Order::Top, "Top: das Beste aus 24 Stunden"},
                                                 {Order::Talk, "Viel diskutiert"},
                                                 {Order::Mix, "Gemischt: Konten im Wechsel"}};
    for (const auto& o : all) {
        Order v = o.first;
        ActionItem it;
        it.label = (v == order_ ? "\xE2\x9C\x93 " : "") + std::string(o.second);
        it.run = [this, v] { setOrder(v); };
        if (v == order_) m->sel = static_cast<int>(m->items.size());
        m->items.push_back(std::move(it));
    }
    actions_ = std::move(m);
}

void App::rebuildVisible() {
    // Keep the reading position when rows come and go.
    std::vector<PostPtr> before = feed_.items;
    PostPtr cur = feed_.sel >= 0 && feed_.sel < static_cast<int>(feed_.items.size()) ? feed_.items[static_cast<size_t>(feed_.sel)] : nullptr;
    feed_.items.clear();
    // The same public post can arrive through two accounts: show it once.
    std::unordered_map<std::string, int> urls;
    for (const PostPtr& p : all_) {
        if (!filterMatches(*p)) continue;
        if (!p->url.empty()) {
            auto it = urls.emplace(p->url, p->source);
            if (!it.second && it.first->second != p->source) continue;
        }
        feed_.items.push_back(p);
    }
    if (order_ != Order::New) {
        // What the user has already scrolled past keeps its place; only the
        // rest is sorted. At the top everything may move.
        size_t frozen = 0;
        if (feed_.sel > 0) {
            size_t want = static_cast<size_t>(std::max(touch ? lastVisible_ : 0, feed_.sel + 3)) + 1;
            std::unordered_map<std::string, size_t> pos;
            for (size_t i = 0; i < std::min(want, before.size()); ++i) pos[before[i]->key()] = i;
            std::stable_sort(feed_.items.begin(), feed_.items.end(), [&](const PostPtr& a, const PostPtr& b) {
                auto x = pos.find(a->key()), y = pos.find(b->key());
                return (x == pos.end() ? SIZE_MAX : x->second) < (y == pos.end() ? SIZE_MAX : y->second);
            });
            for (const PostPtr& p : feed_.items) frozen += pos.count(p->key());
        }
        orderFeed(feed_.items, frozen);
    }
    if (cur)
        for (size_t i = 0; i < feed_.items.size(); ++i)
            if (feed_.items[i] == cur) feed_.sel = static_cast<int>(i);
    feed_.modes.assign(feed_.items.size(), CardMode::Feed);
    feed_.sel = std::clamp(feed_.sel, 0, std::max(0, static_cast<int>(feed_.items.size()) - 1));
}

void App::openThread(const PostPtr& p) {
    auto tv = std::make_unique<ListView>();
    tv->kind = ViewKind::Thread;
    tv->post = p;
    tv->title = p->title.empty() ? "Thread" : p->title;
    tv->list.items = {p};
    tv->list.modes = {CardMode::Detail};
    tv->list.y = tv->list.target = LIST_TOP;
    ListView* raw = pushView(std::move(tv));
    int si = sourceFor(*p);
    if (si < 0) {
        raw->loading = false;
        return;
    }
    auto src = sources_[si].src;
    Post copy = *p;
    jobs_->api(si, [this, ep = epoch_, serial = raw->serial, src, copy, raw, si]() {
        auto res = std::make_shared<ThreadResult>(guarded<ThreadResult>([&] { return src->thread(copy); }));
        jobs_->runOnMain([this, ep, serial, res, raw, si]() {
            if (ep != epoch_) return;
            if (!viewAlive(raw, serial)) return;
            raw->loading = false;
            raw->error = res->error;
            if (!res->error.empty()) toast(res->error);
            if (!res->thread.root) return;
            CardList& l = raw->list;
            PostPtr root = res->thread.root;
            if (root->boostedBy.empty()) {
                root->boostedBy = raw->post->boostedBy;
                root->boostedById = raw->post->boostedById;
            }
            stamp(root, si);
            l.items.clear();
            l.modes.clear();
            for (auto& a : res->thread.ancestors) {
                stamp(a, si);
                l.items.push_back(a);
                l.modes.push_back(CardMode::Compact);
            }
            int rootIndex = static_cast<int>(l.items.size());
            l.items.push_back(root);
            l.modes.push_back(CardMode::Detail);
            for (auto& r : res->thread.replies) {
                stamp(r, si);
                l.items.push_back(r);
                l.modes.push_back(CardMode::Detail);
            }
            // Keep the root where it is on screen.
            if (l.sel == 0) l.sel = rootIndex;
            raw->post = root;
            cardCache_.clear();
        });
    });
}

// =================================================================== input

bool App::repeat(Btn b) const {
    int i = static_cast<int>(b);
    if (pressed_[i]) return true;
    int f = heldFrames_[i];
    return f > 16 && (f - 16) % 4 == 0;
}

void App::pollEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: quit_ = true; break;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP: onFinger(e); break;
        case SDL_WINDOWEVENT:
            dirty_ = true;
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) relayout();
            break;
        case SDL_APP_WILLENTERBACKGROUND: saveState(); break;
        case SDL_APP_LOWMEMORY: images_->reset(); break;
        case SDL_APP_DIDENTERFOREGROUND:
            dirty_ = true;
            fingers_.clear();
            break;
        case SDL_RENDER_TARGETS_RESET:
        case SDL_RENDER_DEVICE_RESET:
            // The graphics context was replaced: all textures are gone.
            if (touch) {
                images_->reset();
                text_->reset();
                shapes_->reset();
                dirty_ = true;
            }
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            bool d = e.type == SDL_KEYDOWN;
            Btn b = Btn::Count;
            if (touch) {
                if (d && (e.key.keysym.sym == SDLK_AC_BACK || e.key.keysym.sym == SDLK_ESCAPE)) goBack();
                break;
            }
            switch (e.key.keysym.sym) {
            case SDLK_UP: b = Btn::Up; break;
            case SDLK_DOWN: b = Btn::Down; break;
            case SDLK_LEFT: b = Btn::Left; break;
            case SDLK_RIGHT: b = Btn::Right; break;
            case SDLK_RETURN:
            case SDLK_SPACE:
            case SDLK_a: b = Btn::A; break;
            case SDLK_ESCAPE:
            case SDLK_BACKSPACE:
            case SDLK_b: b = Btn::B; break;
            case SDLK_x: b = Btn::X; break;
            case SDLK_y: b = Btn::Y; break;
            case SDLK_q:
            case SDLK_PAGEUP: b = Btn::L1; break;
            case SDLK_w:
            case SDLK_PAGEDOWN: b = Btn::R1; break;
            case SDLK_s: b = Btn::Start; break;
            case SDLK_TAB:
            case SDLK_r: b = Btn::Select; break;
            case SDLK_F12: quit_ = d ? true : quit_; break;
            default: break;
            }
            if (b != Btn::Count) kbd_[static_cast<int>(b)] = d;
            break;
        }
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            bool d = e.type == SDL_CONTROLLERBUTTONDOWN;
            Btn b = Btn::Count;
            switch (e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: b = Btn::Up; break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: b = Btn::Down; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: b = Btn::Left; break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: b = Btn::Right; break;
            case SDL_CONTROLLER_BUTTON_A: b = Btn::A; break;
            case SDL_CONTROLLER_BUTTON_B: b = Btn::B; break;
            case SDL_CONTROLLER_BUTTON_X: b = Btn::X; break;
            case SDL_CONTROLLER_BUTTON_Y: b = Btn::Y; break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: b = Btn::L1; break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: b = Btn::R1; break;
            case SDL_CONTROLLER_BUTTON_START: b = Btn::Start; break;
            case SDL_CONTROLLER_BUTTON_BACK: b = Btn::Select; break;
            case SDL_CONTROLLER_BUTTON_GUIDE: b = Btn::Menu; break;
            default: break;
            }
            if (b != Btn::Count) pad_[static_cast<int>(b)] = d;
            break;
        }
        case SDL_CONTROLLERAXISMOTION: {
            // L2/R2 as page keys, left stick as d-pad.
            int v = e.caxis.value;
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) pad_[static_cast<int>(Btn::L2)] = v > 16000;
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) pad_[static_cast<int>(Btn::R2)] = v > 16000;
            break;
        }
        case SDL_CONTROLLERDEVICEADDED:
            if (SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which)) pads_.push_back(c);
            break;
        default: break;
        }
    }
    std::memcpy(prevDown_, down_, sizeof down_);
    for (int i = 0; i < static_cast<int>(Btn::Count); ++i) {
        down_[i] = kbd_[i] || pad_[i] || scriptBtn_[i];
        pressed_[i] = down_[i] && !prevDown_[i];
        heldFrames_[i] = down_[i] ? heldFrames_[i] + 1 : 0;
    }
    if (held(Btn::Select) && held(Btn::Start)) quit_ = true;
    if (pressed(Btn::Menu)) quit_ = true;
}

void App::scriptStep() {
    std::memset(scriptBtn_, 0, sizeof scriptBtn_);
    if (script_.empty() || scriptPos_ >= script_.size()) return;
    if (scriptWait_ > 0) {
        --scriptWait_;
        return;
    }
    const std::string t = script_[scriptPos_];
    if (t == "idle") {
        bool idle = jobs_->idle() && http::active == 0 && images_->pending() == 0;
        idleFrames_ = idle ? idleFrames_ + 1 : 0;
        if (idleFrames_ < 4 && scriptWait_ > -600) {
            --scriptWait_; // negative: counts frames spent waiting (max 10 s)
            if (scriptWait_ <= -600) scriptWait_ = 0;
            else return;
        }
        scriptWait_ = 0;
        idleFrames_ = 0;
        ++scriptPos_;
        return;
    }
    ++scriptPos_;
    if (touch && scriptTouch(t)) return;
    if (t.compare(0, 5, "wait:") == 0) {
        scriptWait_ = std::atoi(t.c_str() + 5);
        return;
    }
    if (t.compare(0, 5, "shot:") == 0) {
        screenshot(t.substr(5));
        return;
    }
    if (t == "quit") {
        quit_ = true;
        return;
    }
    if (t.compare(0, 4, "act:") == 0) { // run the action menu entry containing the text
        if (actions_) {
            std::string needle = t.substr(4);
            for (const ActionItem& it : actions_->items) {
                if (it.label.find(needle) != std::string::npos) {
                    ActionItem copy = it;
                    actions_.reset();
                    if (copy.run) copy.run();
                    return;
                }
            }
            std::fprintf(stderr, "script: action '%s' not found\n", needle.c_str());
        }
        return;
    }
    if (t.compare(0, 5, "type:") == 0) { // enter text into the open keyboard
        if (keyboard_) keyboard_->text = t.substr(5);
        if (compose_) {
            std::string& f = compose_->editingTitle ? compose_->title : compose_->text;
            f += t.substr(5);
            compose_->cursor = f.size();
        }
        return;
    }
    if (t.compare(0, 5, "find:") == 0) { // select the first post containing the text
        std::string needle = t.substr(5);
        CardList& l = views_.empty() ? feed_ : views_.back()->list;
        for (size_t i = 0; i < l.items.size(); ++i) {
            const Post& p = *l.items[i];
            if ((p.title + " " + p.body.plain()).find(needle) != std::string::npos) {
                l.sel = static_cast<int>(i);
                l.y = l.target = LIST_TOP;
                dirty_ = true;
                return;
            }
        }
        std::fprintf(stderr, "script: '%s' not found\n", needle.c_str());
        return;
    }
    static const std::pair<const char*, Btn> names[] = {
        {"up", Btn::Up}, {"down", Btn::Down}, {"left", Btn::Left}, {"right", Btn::Right},
        {"a", Btn::A},   {"b", Btn::B},       {"x", Btn::X},       {"y", Btn::Y},
        {"l1", Btn::L1}, {"r1", Btn::R1},     {"start", Btn::Start}, {"select", Btn::Select},
        {"l2", Btn::L2}, {"r2", Btn::R2},
    };
    // "down*3" presses three times; "hold-down:30" holds for 30 frames.
    std::string name = t;
    int times = 1, holdFrames = 0;
    size_t star = name.find('*');
    if (star != std::string::npos) {
        times = std::max(1, std::atoi(name.c_str() + star + 1));
        name = name.substr(0, star);
    }
    if (name.compare(0, 5, "hold-") == 0) {
        size_t c = name.find(':');
        holdFrames = c == std::string::npos ? 30 : std::atoi(name.c_str() + c + 1);
        name = name.substr(5, c == std::string::npos ? std::string::npos : c - 5);
    }
    for (auto& n : names) {
        if (name == n.first) {
            // Expand into press/release frames.
            std::vector<std::string> expanded;
            for (int k = 0; k < times; ++k) {
                expanded.push_back("#" + name + ":" + std::to_string(holdFrames > 0 ? holdFrames : 2));
                expanded.push_back("wait:6");
            }
            script_.insert(script_.begin() + static_cast<long>(scriptPos_), expanded.begin(), expanded.end());
            return;
        }
    }
    if (!name.empty() && name[0] == '#') {
        size_t c = name.find(':');
        std::string btn = name.substr(1, c - 1);
        int frames = std::atoi(name.c_str() + c + 1);
        for (auto& n : names) {
            if (btn == n.first) {
                scriptBtn_[static_cast<int>(n.second)] = true;
                if (frames > 1) {
                    // keep it held: re-insert with one frame less
                    script_.insert(script_.begin() + static_cast<long>(scriptPos_),
                                   "#" + btn + ":" + std::to_string(frames - 1));
                }
            }
        }
        return;
    }
    std::fprintf(stderr, "script: unknown step '%s'\n", t.c_str());
}

// ================================================================== update

void App::toast(const std::string& msg, uint32_t ms) {
    dirty_ = true;
    toast_ = msg;
    toastUntil_ = nowMs_ + ms;
}

int App::cardHeight(const PostPtr& p, CardMode mode, int indent) {
    return card(*p, CARD_X + indent, 0, CARD_W - indent, mode, false, false);
}

void App::updateList(CardList& l, bool isFeed) {
    int n = static_cast<int>(l.items.size());
    if (n == 0) return;
    l.sel = std::clamp(l.sel, 0, n - 1);
    auto indentOf = [&](int i) {
        return std::min(l.items[i]->depth, MAX_DEPTH) * DEPTH_INDENT;
    };
    auto height = [&](int i) { return cardHeight(l.items[i], l.modes[i], indentOf(i)); };
    const int viewH = LIST_BOTTOM - LIST_TOP;
    int h = height(l.sel);
    int step = viewH * 2 / 3;

    if (repeat(Btn::Down)) {
        if (l.target + h > LIST_BOTTOM + 1) {
            l.target = std::max(l.target - step, static_cast<float>(LIST_BOTTOM - h));
        } else if (l.sel + 1 < n) {
            l.y += h + GAP;
            l.target += h + GAP;
            ++l.sel;
            int h2 = height(l.sel);
            if (l.target + h2 > LIST_BOTTOM) l.target = h2 > viewH ? LIST_TOP : static_cast<float>(LIST_BOTTOM - h2);
            if (l.target < LIST_TOP && h2 <= viewH) l.target = LIST_TOP;
        }
    }
    if (repeat(Btn::Up)) {
        if (l.target < LIST_TOP - 1) {
            l.target = std::min(l.target + step, static_cast<float>(LIST_TOP));
        } else if (l.sel > 0) {
            int hp = height(l.sel - 1);
            --l.sel;
            l.y -= hp + GAP;
            l.target -= hp + GAP;
            if (l.target < LIST_TOP) l.target = hp > viewH ? static_cast<float>(LIST_BOTTOM - hp) : LIST_TOP;
        }
    }
    int jump = 0;
    if (repeat(Btn::R1) || repeat(Btn::R2)) jump = 5;
    if (repeat(Btn::L1) || repeat(Btn::L2)) jump = -5;
    if (jump) {
        int ns = std::clamp(l.sel + jump, 0, n - 1);
        if (ns != l.sel) {
            l.sel = ns;
            l.y = l.target = LIST_TOP;
            // slide in from the direction of travel
            l.y += jump > 0 ? 60 : -60;
        } else if (jump < 0) {
            l.target = LIST_TOP;
        }
    }
    float d = l.target - l.y;
    l.y = std::fabs(d) < 0.5f ? l.target : l.y + d * 0.35f;

    if (isFeed && l.sel >= n - 8) loadMore();
}

void App::updateViewer() {
    Viewer& v = *viewer_;
    const Post& p = *v.post;
    int n = static_cast<int>(p.media.size());
    if (n == 0) {
        viewer_.reset();
        return;
    }
    v.index = std::clamp(v.index, 0, n - 1);
    const Media& m = p.media[v.index];
    for (int b = 0; b < static_cast<int>(Btn::Count); ++b)
        if (down_[b]) v.lastInput = nowMs_;
    if (!m.videoUrl.empty() && updateVideo(m)) return;
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = (full && full->state == ImageEntry::Ready) ? full : images_->get(m.previewUrl, ImageClass::Preview);
    int iw = 0, ih = 0;
    if (e && e->state == ImageEntry::Ready) {
        iw = e->srcW;
        ih = e->srcH;
    } else if (m.width > 0 && m.height > 0) {
        iw = m.width;
        ih = m.height;
    }
    if (!v.initialised && iw > 0) {
        v.fitWidth = static_cast<double>(ih) / iw > 1.4; // tall memes: fit width, start at the top
        v.initialised = true;
    }
    auto change = [&](int d) {
        int ni = v.index + d;
        if (ni < 0 || ni >= n) return;
        v.index = ni;
        v.zoom = 1;
        v.panX = v.panY = 0;
        v.initialised = false;
    };
    if (pressed(Btn::B)) {
        revealed_.insert(p.key());
        viewer_.reset();
        return;
    }
    if (pressed(Btn::L1)) change(-1);
    if (pressed(Btn::R1)) change(1);
    if (pressed(Btn::Select)) v.showAlt = !v.showAlt;
    if (pressed(Btn::A)) {
        v.fitWidth = !v.fitWidth;
        v.zoom = 1;
        v.panX = v.panY = 0;
    }
    if (iw <= 0) return;
    double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
    double base = v.fitWidth ? static_cast<double>(W) / iw : fit;
    double oldScale = base * v.zoom;
    if (repeat(Btn::X)) v.zoom = std::min(8.0f, v.zoom * 1.4f);
    if (repeat(Btn::Y)) v.zoom = std::max(1.0f, v.zoom / 1.4f);
    double scale = base * v.zoom;
    if (scale != oldScale) {
        // zoom around the screen centre
        double cx = (v.panX + W / 2.0) / oldScale, cy = (v.panY + H / 2.0) / oldScale;
        v.panX = static_cast<float>(cx * scale - W / 2.0);
        v.panY = static_cast<float>(cy * scale - H / 2.0);
    }
    double dw = iw * scale, dh = ih * scale;
    bool panX = dw > W + 1, panY = dh > H + 1;
    float speed = held(Btn::R2) ? 30.0f : 14.0f;
    if (held(Btn::Up)) v.panY -= speed;
    if (held(Btn::Down)) v.panY += speed;
    if (panX) {
        if (held(Btn::Left)) v.panX -= speed;
        if (held(Btn::Right)) v.panX += speed;
    } else {
        if (pressed(Btn::Left)) change(-1);
        if (pressed(Btn::Right)) change(1);
    }
    v.panX = panX ? std::clamp(v.panX, 0.0f, static_cast<float>(dw - W)) : 0;
    v.panY = panY ? std::clamp(v.panY, 0.0f, static_cast<float>(dh - H)) : 0;
}

void App::setFontSize(int size) {
    size = std::clamp(size, 12, 26);
    if (size == (touch ? savedFs_ : fs_)) return;
    fs_ = S(size);
    savedFs_ = size; // chosen in the menu: this one is saved
    theme_.size = fs_;
    cardCache_.clear();
    saveSettings();
}

void App::saveSettings() {
    std::string path = opt_.baseDir + "/settings.ini";
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return;
    }
    std::fprintf(f, "; written by pocketfedi (menu). Delete to use config.ini values again.\n[display]\n");
    std::fprintf(f, "font_size = %d\nshow_sensitive = %s\nvolume = %d\norder = %d\n", savedFs_, showSensitive_ ? "true" : "false",
                 volume_, static_cast<int>(order_));
    if (!recent_.empty()) {
        std::fprintf(f, "[search]\n");
        for (size_t i = 0; i < recent_.size(); ++i) {
            std::string q = recent_[i].q;
            for (char& c : q)
                if (c == '\n' || c == '\r') c = ' ';
            std::fprintf(f, "q%zu = %d:%d:%s\n", i, static_cast<int>(recent_[i].what), recent_[i].where, q.c_str());
        }
    }
    std::fclose(f);
}

void App::updateMenu() {
    const int items = 11;
    if (repeat(Btn::Down)) menuSel_ = (menuSel_ + 1) % items;
    if (repeat(Btn::Up)) menuSel_ = (menuSel_ + items - 1) % items;
    if (menuSel_ == 5 && pressed(Btn::Left)) cycleFilter(-1);
    if (menuSel_ == 5 && pressed(Btn::Right)) cycleFilter(1);
    if (menuSel_ == 6 && repeat(Btn::Left)) setFontSize(fs_ - 1);
    if (menuSel_ == 6 && repeat(Btn::Right)) setFontSize(fs_ + 1);
    if (pressed(Btn::A)) {
        switch (menuSel_) {
        case 0:
            views_.clear();
            refresh();
            menuOpen_ = false;
            break;
        case 1:
            menuOpen_ = false;
            openKeyboard();
            break;
        case 2:
            menuOpen_ = false;
            openNotifications();
            break;
        case 3:
            menuOpen_ = false;
            openNewPostPicker();
            break;
        case 4:
            menuOpen_ = false;
            openOwnProfile();
            break;
        case 5: cycleFilter(1); break;
        case 6: setFontSize(fs_ >= 26 ? 12 : fs_ + 1); break;
        case 7:
            showSensitive_ = !showSensitive_;
            cardCache_.clear();
            saveSettings();
            break;
        case 8:
            infoOpen_ = true;
            menuOpen_ = false;
            break;
        case 9:
            menuOpen_ = false;
            openOrderMenu();
            break;
        case 10: quit_ = true; break;
        }
    }
    if (pressed(Btn::B) || pressed(Btn::Start)) menuOpen_ = false;
}

void App::update() {
    if (touch) {
        updateTouch();
        if (keyboard_) updateKeyboard();
        return;
    }
    if (infoOpen_) {
        if (pressed(Btn::B) || pressed(Btn::A) || pressed(Btn::Start)) infoOpen_ = false;
        return;
    }
    if (menuOpen_) {
        updateMenu();
        return;
    }
    if (viewer_) {
        updateViewer();
        return;
    }
    if (compose_) {
        updateCompose();
        return;
    }
    if (keyboard_) {
        updateKeyboard();
        return;
    }
    if (actions_) {
        updateActions();
        return;
    }
    CardList& l = views_.empty() ? feed_ : views_.back()->list;
    bool isFeed = views_.empty();
    if (pressed(Btn::Start)) {
        menuOpen_ = true;
        menuSel_ = 0;
        return;
    }
    if (pressed(Btn::R2)) {
        openKeyboard();
        return;
    }
    if (isFeed && pressed(Btn::Select)) {
        refresh();
        toast("Lade neu \xE2\x80\xA6");
    }
    if (isFeed && pressed(Btn::L2)) {
        cycleFilter(1);
        toast("Filter: " + filterName(), 2000);
    }
    if (!isFeed && pressed(Btn::B)) {
        views_.pop_back();
        return;
    }
    PostPtr cur = l.items.empty() ? nullptr : l.items[std::clamp(l.sel, 0, static_cast<int>(l.items.size()) - 1)];
    auto openViewer = [&](const PostPtr& p) {
        PostPtr target = p;
        if (p->media.empty() && p->quote && !p->quote->media.empty()) target = p->quote;
        if (target->media.empty()) {
            toast("Keine Bilder in diesem Beitrag");
            return;
        }
        viewer_ = std::make_unique<Viewer>();
        viewer_->post = target;
        viewer_->lastInput = nowMs_;
    };
    if (cur && pressed(Btn::X) && cur->kind == ItemKind::Post) openViewer(cur);
    if (cur && pressed(Btn::Y)) openActions(cur);
    if (cur && pressed(Btn::A)) {
        if (cur->kind != ItemKind::Post) {
            activate(cur);
        } else if (isFeed) {
            openThread(cur);
        } else {
            ListView* v = views_.back().get();
            bool isRoot = v->kind == ViewKind::Thread && cur == v->post;
            if (v->kind != ViewKind::Thread) openThread(cur);
            else if (hasImages(*cur)) openViewer(cur);
            else if (!isRoot && cur->platform != Platform::Lemmy) openThread(cur);
        }
    }
    if (isFeed && (pressed(Btn::Up) || pressed(Btn::Down) || pressed(Btn::L1) || pressed(Btn::R1)))
        userMoved_ = true;
    updateList(l, isFeed);
    if (isFeed && !feed_.items.empty() && !restorePending_ && !initialPhase_) {
        const PostPtr& cur2 = feed_.items[std::clamp(feed_.sel, 0, static_cast<int>(feed_.items.size()) - 1)];
        if (cur2->sortTime > seenTime_ && cur2->sortTime < 4102444800LL) seenTime_ = cur2->sortTime;
        // Save the position now and then (the device may just be switched off).
        if (cur2->key() != lastSavedKey_ && nowMs_ - lastStateSave_ > 5000) {
            saveState();
            lastStateSave_ = nowMs_;
        }
    }
    if (!isFeed && views_.back()->kind != ViewKind::Thread && l.sel >= static_cast<int>(l.items.size()) - 6)
        loadView(views_.back().get(), true);
}

// ================================================================= drawing

void App::fillRect(const SDL_Rect& r, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(renderer_, &r);
}

void App::rectOutline(const SDL_Rect& r, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_RenderDrawRect(renderer_, &r);
}

std::string App::timeAgo(std::time_t t) const {
    if (t <= 0) return "";
    std::time_t now = std::time(nullptr) + http::clockOffset();
    long d = static_cast<long>(now - t);
    if (d < 60) return "jetzt";
    if (d < 3600) return std::to_string(d / 60) + " Min.";
    if (d < 86400) return std::to_string(d / 3600) + " Std.";
    if (d < 7 * 86400) return std::to_string(d / 86400) + " T.";
    std::tm tm{};
    localtime_r(&t, &tm);
    std::tm nowTm{};
    localtime_r(&now, &nowTm);
    char b[32];
    if (tm.tm_year == nowTm.tm_year) std::strftime(b, sizeof b, "%d.%m.", &tm);
    else std::strftime(b, sizeof b, "%d.%m.%y", &tm);
    return b;
}

App::CardCache& App::cache(const Post& p, int w, CardMode mode) {
    CardCache& c = cardCache_[&p];
    if (c.width == w && c.mode == mode) return c;
    c = CardCache{};
    c.width = w;
    c.mode = mode;
    TextTheme th = theme_;
    th.size = mode == CardMode::Quote || mode == CardMode::Compact ? fs_ - S(1) : fs_;
    c.body = layoutRich(*text_, p.body, w, th);
    if (!p.title.empty())
        c.title = layoutPlain(*text_, p.title, w, mode == CardMode::Detail ? fs_ + S(3) : fs_ + S(2), FontStyle::Bold, kText);
    if (!p.contentWarning.empty())
        c.cw = layoutPlain(*text_, "\xE2\x9A\xA0 " + p.contentWarning, w - S(12), fs_ - S(1), FontStyle::Bold, kWarn);
    return c;
}

void App::drawTopBar() {
    fillRect({0, 0, W, TOP}, {20, 20, 26, 255});
    fillRect({0, TOP - 1, W, 1}, {44, 44, 56, 255});
    float x = 8;
    x += text_->draw("pocketfedi", x, 3, 15, FontStyle::Bold, kText);
    std::string where;
    if (!views_.empty()) {
        where = views_.back()->title;
        if (views_.back()->loading) where += "  \xE2\x80\xA6";
    } else {
        where = filterName();
    }
    x += text_->drawClipped("  \xC2\xB7  " + where, x, 4, 300, 14, FontStyle::Regular, kDim);
    if (views_.empty()) {
        int n = 0;
        for (int i = 0; i < feed_.sel && i < static_cast<int>(feed_.items.size()); ++i)
            if (feed_.items[i]->sortTime > seenTime_ && seenTime_ > 0 && order_ == Order::New) ++n;
        if (n > 0) text_->draw("  \xE2\x96\xB2 " + std::to_string(n) + " neu", x, 4, 14, FontStyle::Bold, kAccent);
    }

    // right: sources, image loads, clock
    std::time_t now = std::time(nullptr) + http::clockOffset();
    std::tm tm{};
    localtime_r(&now, &tm);
    char clock[8];
    std::strftime(clock, sizeof clock, "%H:%M", &tm);
    float cw = text_->measure(clock, 14, FontStyle::Bold);
    float rx = W - 8 - cw;
    text_->draw(clock, rx, 4, 14, FontStyle::Bold, kText);
    rx -= 12;
    if (images_->pending() > 0) {
        std::string s = "\xE2\x87\xA3" + std::to_string(images_->pending());
        float sw = text_->measure(s, 13, FontStyle::Regular);
        rx -= sw;
        text_->draw(s, rx, 5, 13, FontStyle::Regular, kDim);
        rx -= 10;
    }
    for (int i = static_cast<int>(sources_.size()) - 1; i >= 0; --i) {
        const SourceState& s = sources_[i];
        SDL_Color c = platformColor(s.src->platform());
        rx -= 12;
        SDL_Rect dot{static_cast<int>(rx), 9, 9, 9};
        bool blink = s.loading && (nowMs_ / 250) % 2;
        if (!s.error.empty()) {
            fillRect(dot, kError);
        } else if (blink) {
            rectOutline(dot, c);
        } else {
            fillRect(dot, c);
        }
    }
}

void App::drawHints(const std::string& t) {
    fillRect({0, H - BOT, W, BOT}, {20, 20, 26, 255});
    fillRect({0, H - BOT, W, 1}, {44, 44, 56, 255});
    text_->drawClipped(t, 8, H - BOT + 2, W - 16, 13, FontStyle::Regular, kDim);
}

void App::drawViewer() {
    Viewer& v = *viewer_;
    fillRect({0, 0, W, H}, {0, 0, 0, 255});
    const Post& p = *v.post;
    if (p.media.empty()) return;
    const Media& m = p.media[std::clamp(v.index, 0, static_cast<int>(p.media.size()) - 1)];
    if (!m.videoUrl.empty()) {
        drawVideo(m);
        return;
    }
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = full;
    bool fullReady = full && full->state == ImageEntry::Ready;
    if (!fullReady) {
        ImageEntry* pre = images_->get(m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl, ImageClass::Preview);
        if (pre && pre->state == ImageEntry::Ready) e = pre;
    }
    if (e && e->state == ImageEntry::Ready) {
        int iw = e->srcW, ih = e->srcH;
        double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
        double base = v.fitWidth ? static_cast<double>(W) / iw : fit;
        double scale = base * v.zoom;
        int dw = static_cast<int>(iw * scale), dh = static_cast<int>(ih * scale);
        SDL_Rect dst{dw > W ? -static_cast<int>(v.panX) : (W - dw) / 2, dh > H ? -static_cast<int>(v.panY) : (H - dh) / 2,
                     dw, dh};
        SDL_RenderCopy(renderer_, images_->texture(e, nowMs_), nullptr, &dst);
        // scroll indicator for tall images
        if (dh > H) {
            int barH = std::max(20, H * H / dh);
            int barY = static_cast<int>((H - barH) * (v.panY / std::max(1.0f, static_cast<float>(dh - H))));
            fillRect({W - 4, barY, 3, barH}, {255, 255, 255, 120});
        }
    } else if (e && e->state == ImageEntry::Failed) {
        text_->draw("Bild nicht ladbar: " + e->error, 20, H / 2 - 10, fs_, FontStyle::Regular, kError);
    } else {
        text_->draw("Lade Bild \xE2\x80\xA6", W / 2 - 50, H / 2 - 10, fs_, FontStyle::Regular, kDim);
    }
    if (!fullReady && e != full && e && e->state == ImageEntry::Ready) {
        text_->draw("\xE2\x87\xA3 volle Aufl\xC3\xB6sung", 8, 6, 12, FontStyle::Regular, {255, 255, 255, 170});
    }

    // overlay
    std::string info = std::to_string(v.index + 1) + "/" + std::to_string(p.media.size());
    if (e && e->state == ImageEntry::Ready) info += "  \xC2\xB7  " + std::to_string(e->srcW) + "\xC3\x97" + std::to_string(e->srcH);
    if (m.kind == MediaKind::Video) info += "  \xC2\xB7  Video (nur Vorschaubild)";
    if (m.kind == MediaKind::Gifv) info += "  \xC2\xB7  GIF-Video (nur Vorschaubild)";
    if (m.kind == MediaKind::Audio) info += "  \xC2\xB7  Audio";
    std::string hints = "A Anpassen  X/Y Zoom  L/R Bild  B Zur\xC3\xBC" "ck";
    if (!m.alt.empty()) hints = "SELECT Alt-Text  " + hints;
    if (v.showAlt && !m.alt.empty()) {
        Layout al = layoutPlain(*text_, m.alt, W - 24, fs_ - 2, FontStyle::Regular, kText);
        int ah = std::min(al.height, H - 80) + 16;
        fillRect({0, H - BOT - ah, W, ah}, {0, 0, 0, 200});
        drawLayout(renderer_, *text_, al, 12, H - BOT - ah + 8, -1, H - BOT - ah, H - BOT);
    }
    if (nowMs_ - v.lastInput > 3000 && !v.showAlt) return;
    fillRect({0, H - BOT, W, BOT}, {0, 0, 0, 170});
    float iw = text_->draw(info, 8, H - BOT + 2, 13, FontStyle::Bold, kText);
    text_->drawClipped(hints, 8 + iw + 16, H - BOT + 2, W - iw - 32, 13, FontStyle::Regular, kDim);
}

void App::drawMenu() {
    fillRect({0, 0, W, H}, {0, 0, 0, 160});
    // Fixed sizes: the menu must stay usable at any font size.
    SDL_Rect box{W / 2 - 180, 28, 360, 424};
    fillRect(box, {30, 30, 40, 255});
    rectOutline(box, {70, 70, 90, 255});
    text_->draw("Men\xC3\xBC", box.x + 16, box.y + 10, 20, FontStyle::Bold, kText);
    std::vector<std::string> items = {
        "Neu laden",
        "\xF0\x9F\x94\x8D Suchen \xE2\x80\xA6",
        "\xF0\x9F\x94\x94 Benachrichtigungen",
        "\xE2\x9C\x8F Neuer Beitrag \xE2\x80\xA6",
        "\xF0\x9F\x91\xA4 Mein Profil",
        "Filter: \xE2\x97\x80 " + filterName() + " \xE2\x96\xB6",
        "Schriftgr\xC3\xB6\xC3\x9F" "e: \xE2\x97\x80 " + std::to_string(fs_) + " \xE2\x96\xB6",
        std::string("Sensible Medien: ") + (showSensitive_ ? "anzeigen" : "verbergen"),
        "Quellen & Status",
        std::string("Reihenfolge: ") + orderName(order_) + " \xE2\x80\xA6",
        "Beenden",
    };
    for (size_t i = 0; i < items.size(); ++i) {
        SDL_Rect r{box.x + 10, box.y + 42 + static_cast<int>(i) * 34, box.w - 20, 32};
        if (static_cast<int>(i) == menuSel_) fillRect(r, {54, 54, 74, 255});
        text_->draw(items[i], r.x + 10, r.y + 5, 17, FontStyle::Regular, kText);
    }
}

void App::drawInfo() {
    fillRect({0, 0, W, H}, {14, 14, 18, 255});
    int y = 12;
    text_->draw("Quellen & Status", 16, y, fs_ + 2, FontStyle::Bold, kText);
    y += 34;
    for (const SourceState& s : sources_) {
        SDL_Color c = platformColor(s.src->platform());
        fillRect({16, y + 5, 10, 10}, c);
        std::string line = std::string(platformName(s.src->platform())) + "  " + s.src->displayName();
        if (!s.src->name.empty()) line += "  (" + s.src->label() + ")";
        text_->drawClipped(line, 34, y, W - 50, fs_ - 1, FontStyle::Bold, kText);
        y += text_->lineHeight(fs_ - 1);
        std::string st = s.loading ? "l\xC3\xA4" "dt \xE2\x80\xA6" : s.error.empty() ? "ok" : "Fehler";
        st += "  \xC2\xB7  " + std::to_string(s.count) + " Beitr\xC3\xA4ge";
        if (s.end) st += "  \xC2\xB7  Ende erreicht";
        text_->drawClipped(st, 34, y, W - 50, fs_ - 4, FontStyle::Regular, kDim);
        y += text_->lineHeight(fs_ - 4);
        if (!s.error.empty()) {
            Layout el = layoutPlain(*text_, s.error, W - 50, fs_ - 4, FontStyle::Regular, kError);
            drawLayout(renderer_, *text_, el, 34, y);
            y += el.height;
        }
        y += 8;
    }
    for (const std::string& w : warnings_) {
        Layout wl = layoutPlain(*text_, w, W - 32, fs_ - 4, FontStyle::Regular, kWarn);
        drawLayout(renderer_, *text_, wl, 16, y);
        y += wl.height + 4;
    }
    char buf[220];
    std::snprintf(buf, sizeof buf,
                  "API-Anfragen: %d  \xC2\xB7  Bilder: %.0f MB im Speicher, %d laden  \xC2\xB7  %.1f MB geladen  \xC2\xB7  Uhr %+lds",
                  http::apiRequests.load(), images_->usedBytes() / 1048576.0, images_->pending(),
                  http::bytesLoaded / 1048576.0, http::clockOffset());
    text_->drawClipped(buf, 16, H - BOT - 26, W - 32, 12, FontStyle::Regular, kDim);
    drawHints("B Zur\xC3\xBC" "ck");
}

void App::drawToast() {
    if (toast_.empty() || nowMs_ > toastUntil_ || infoOpen_ || keyboard_) return;
    float tw = std::min<float>(W - 40, text_->measure(toast_, 14, FontStyle::Regular));
    SDL_Rect r{static_cast<int>((W - tw) / 2) - 12, H - BOT - 40, static_cast<int>(tw) + 24, 30};
    fillRect(r, {50, 50, 66, 235});
    text_->drawClipped(toast_, r.x + 12, r.y + 5, tw, 14, FontStyle::Regular, kText);
}

void App::render() {
    if (touch) {
        SDL_SetRenderTarget(renderer_, nullptr);
        renderTouch();
        return;
    }
    SDL_SetRenderTarget(renderer_, screen_);
    fillRect({0, 0, W, H}, kBg);
    if (viewer_) {
        drawViewer();
    } else {
        CardList& l = views_.empty() ? feed_ : views_.back()->list;
        if (l.items.empty() && !views_.empty()) {
            const ListView& v = *views_.back();
            std::string msg = v.loading ? "Lade \xE2\x80\xA6" : v.error.empty() ? "Nichts gefunden." : v.error;
            Layout ml = layoutPlain(*text_, msg, W - 80, fs_, FontStyle::Regular, v.error.empty() ? kDim : kError);
            drawLayout(renderer_, *text_, ml, 40, 140);
        } else if (l.items.empty()) {
            int y = 120;
            bool loading = false;
            for (auto& s : sources_) loading |= s.loading;
            std::string msg = sources_.empty() ? "Keine Quellen eingerichtet." : loading ? "Lade Feeds \xE2\x80\xA6" : "Keine Beitr\xC3\xA4ge.";
            text_->draw(msg, 40, y, fs_ + 2, FontStyle::Bold, kText);
            y += 40;
            if (sources_.empty()) {
                Layout hl = layoutPlain(*text_,
                                        "Trage deine Konten in config.ini im Ordner ports/pocketfedi ein "
                                        "(Vorlage: config.example.ini). Ohne Konten zeigt der Demo-Modus "
                                        "Beispielbeitr\xC3\xA4ge: [general] demo=true.",
                                        W - 80, fs_ - 1, FontStyle::Regular, kDim);
                drawLayout(renderer_, *text_, hl, 40, y);
                y += hl.height + 12;
            }
            for (const std::string& w : warnings_) {
                Layout wl = layoutPlain(*text_, w, W - 80, fs_ - 3, FontStyle::Regular, kWarn);
                drawLayout(renderer_, *text_, wl, 40, y);
                y += wl.height + 6;
            }
        } else {
            drawList(l);
        }
        if (!views_.empty() && views_.back()->loading && !l.items.empty()) {
            text_->draw("Lade \xE2\x80\xA6", W / 2 - 30, H - BOT - 26, 13, FontStyle::Italic, kDim);
        }
        drawTopBar();
        if (views_.empty())
            drawHints("A Thread  X Bilder  Y Aktionen  R2 Suche  L2 Filter  SELECT Neu  START Men\xC3\xBC");
        else if (views_.back()->kind == ViewKind::Thread)
            drawHints("A \xC3\x96" "ffnen/Bilder  X Bilder  Y Aktionen  B Zur\xC3\xBC" "ck  R2 Suche  START Men\xC3\xBC");
        else
            drawHints("A \xC3\x96" "ffnen  X Bilder  Y Aktionen  B Zur\xC3\xBC" "ck  R2 Suche  START Men\xC3\xBC");
        if (actions_) drawActions();
        if (keyboard_) drawKeyboard();
        if (compose_) drawCompose();
        if (menuOpen_) drawMenu();
        if (infoOpen_) drawInfo();
    }
    drawToast();
}

void App::screenshot(const std::string& name) {
    std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
    SDL_SetRenderTarget(renderer_, screen_);
    if (touch) render();
    if (SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ABGR8888, px.data(), W * 4) != 0) {
        std::fprintf(stderr, "screenshot: %s\n", SDL_GetError());
        return;
    }
    std::string path = opt_.shotDir + "/" + name + ".png";
    stbi_write_png(path.c_str(), W, H, 4, px.data(), W * 4);
    std::printf("shot %s\n", path.c_str());
}

// ==================================================================== run

int App::run() {
    std::string base = opt_.baseDir;
    http::init(base + "/cacert.pem", opt_.fixturesDir, "pocketfedi/" + opt_.version + (opt_.touch ? " (Android; +https://github.com/Mr3Sepz/pocketfedi)" : " (handheld; +https://github.com/Mr3Sepz/pocketfedi)"));
    if (!initSdl()) return 1;
    text_ = std::make_unique<TextRenderer>(renderer_);
    shapes_ = std::make_unique<Shapes>(renderer_);
    sessions_ = std::make_shared<SessionStore>(base + "/sessions.ini");
    text_->inlineImage = [this](const std::string& url, const SDL_Rect& r) {
        ImageEntry* e = images_->get(url, ImageClass::Avatar);
        if (SDL_Texture* t = images_->texture(e, nowMs_)) {
            double k = std::min(static_cast<double>(r.w) / e->w, static_cast<double>(r.h) / e->h);
            int w = std::max(1, static_cast<int>(e->w * k)), h = std::max(1, static_cast<int>(e->h * k));
            SDL_Rect d{r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h};
            SDL_RenderCopy(renderer_, t, nullptr, &d);
        }
    };
    std::string err;
    if (!text_->loadFonts(base + "/fonts", err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    theme_.size = fs_;
    jobs_ = std::make_unique<Jobs>(touch ? 4 : 3);
    images_ = std::make_unique<ImageCache>(renderer_, *jobs_, (touch ? 320u : 160u) << 20);
    startSources();
    {
        int mb = std::clamp(cfg_.getInt("general", "image_cache_mb", 200), 0, 4000);
        images_->setDiskCache(opt_.baseDir + "/cache", static_cast<size_t>(mb) << 20);
    }
    relayout();
    theme_.size = fs_;
    theme_.text = kText;
    theme_.dim = kDim;
    theme_.accent = kAccent;
    feed_.y = feed_.target = LIST_TOP;
    loadState();
    if (!sources_.empty()) refresh();

    if (!opt_.script.empty()) {
        std::stringstream ss(opt_.script);
        std::string t;
        while (std::getline(ss, t, ',')) {
            while (!t.empty() && t.front() == ' ') t.erase(0, 1);
            if (!t.empty()) script_.push_back(t);
        }
    }

    uint32_t start = SDL_GetTicks();
    while (!quit_) {
        ++frame_;
        nowMs_ = opt_.headless ? static_cast<uint32_t>(frame_ * 16) : SDL_GetTicks() - start;
        images_->frame(frame_);
        if (jobs_->pumpMain() > 0) dirty_ = true;
        if (touch) pollPlatform();
        scriptStep();
        pollEvents();
        update();
        if (touch) {
            // Only draw when something changed or moves: saves the battery.
            bool loading = addingAccount_;
            for (const SourceState& st : sources_) loading |= st.loading;
            bool moving = !fingers_.empty() || fling_ != 0 || pull_ > 0 || animating_ || loading;
            if (!toast_.empty() && nowMs_ >= toastUntil_) {
                toast_.clear();
                dirty_ = true;
            }
            if (!opt_.headless && !dirty_ && !moving && nowMs_ - lastRenderMs_ < 20000) {
                // (SDL_WaitEventTimeout would wake up every millisecond on Android)
                for (int i = 0; i < 4; ++i) {
                    SDL_PumpEvents();
                    if (SDL_HasEvents(SDL_FIRSTEVENT, SDL_LASTEVENT)) break;
                    SDL_Delay(10);
                }
                continue;
            }
            dirty_ = !opt_.hitsFile.empty();
            lastRenderMs_ = nowMs_;
            render();
            writeHits();
            SDL_RenderPresent(renderer_);
            if (opt_.headless) SDL_Delay(1);
            if (!script_.empty() && scriptPos_ >= script_.size()) quit_ = true;
            continue;
        }
        render();
        // The script's screenshot step reads the target before presenting.
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);
        int ow = W, oh = H;
        SDL_GetRendererOutputSize(renderer_, &ow, &oh);
        double s = std::min(static_cast<double>(ow) / W, static_cast<double>(oh) / H);
        SDL_Rect dst{static_cast<int>((ow - W * s) / 2), static_cast<int>((oh - H * s) / 2), static_cast<int>(W * s),
                     static_cast<int>(H * s)};
        SDL_RenderCopy(renderer_, screen_, nullptr, &dst);
        SDL_RenderPresent(renderer_);
        if (opt_.headless) SDL_Delay(1);
        if (opt_.frames > 0 && static_cast<int>(frame_) >= opt_.frames) quit_ = true;
        if (!script_.empty() && scriptPos_ >= script_.size() && opt_.frames == 0) quit_ = true;
    }
    if (!restorePending_) saveState();
    jobs_->stop();
    std::fprintf(stderr, "posts: %zu, glyphs: %zu, images: %.1f MB\n", all_.size(), text_->glyphCount(),
                 images_->usedBytes() / 1048576.0);
    if (scriptFails_ > 0) std::fprintf(stderr, "script: %d FAILED\n", scriptFails_);
    return scriptFails_ > 0 ? 3 : 0;
}
