// Order of the common feed: newest, popular, best of a period, ...
//
// "Top" and "most discussed" look at a period (6 hours ... all time). Each
// period has its own pool of posts, so switching back costs no request.
// Lemmy ranks on the server. Mastodon and Bluesky only have timelines in
// order of time: these are read backwards page by page in the background
// until the period is covered or the page budget is used up. Every page is a
// job of its own, so a tapped like or thread never waits for the whole search.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>

using namespace ui;

namespace {
constexpr size_t kKeepBest = 250;          // per account
constexpr uint32_t kPoolMaxAge = 600000;   // ms, then a pool is loaded again when chosen

double engagement(const Post& p, bool talk) {
    double e = talk ? p.replies : p.hasScore ? std::max(0, p.score) + p.replies : p.likes + 2.0 * p.boosts + p.replies;
    return std::log2(1 + std::max(0.0, e));
}
std::time_t written(const Post& p) { return p.createdAt ? p.createdAt : p.sortTime; }
} // namespace

int periodKey(const Period& p) {
    if (p.kind != Period::Custom) return p.kind;
    static std::vector<Period> known;
    size_t i = 0;
    while (i < known.size() && known[i] != p) ++i;
    if (i == known.size()) known.push_back(p);
    return 100 + static_cast<int>(i);
}

std::string App::periodName(const Period& p) {
    switch (p.kind) {
    case Period::Hours6: return "6 Std.";
    case Period::Day: return "24 Std.";
    case Period::Week: return "7 Tage";
    case Period::Month: return "30 Tage";
    case Period::Year: return "1 Jahr";
    case Period::All: return "Insgesamt";
    case Period::Custom: break;
    }
    auto day = [](std::time_t t, const char* f) {
        std::tm tm{};
        localtime_r(&t, &tm);
        char buf[32];
        std::strftime(buf, sizeof buf, f, &tm);
        return std::string(buf);
    };
    const std::time_t last = p.to ? p.to - 1 : 0;
    if (!p.to) return "ab " + day(p.from, "%d.%m.%y");
    if (!p.from) return "bis " + day(last, "%d.%m.%y");
    if (day(p.from, "%d.%m.%y") == day(last, "%d.%m.%y")) return day(last, "%d.%m.%y");
    return day(p.from, day(p.from, "%y") == day(last, "%y") ? "%d.%m." : "%d.%m.%y") + "\xE2\x80\x93" + day(last, "%d.%m.%y");
}

std::string App::dateText(std::time_t t) {
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%d.%m.%Y", &tm);
    return buf;
}

// "10.05.2012", "10.5.12", "10052012" or "2012-05-10"; empty = open. The last
// day counts completely.
bool App::parseRange(const std::string& from, const std::string& to, Period& out) {
    auto parse = [](const std::string& s, int addDays, std::time_t& t) {
        std::vector<int> n;
        std::vector<size_t> len;
        for (size_t i = 0; i < s.size();) {
            if (!std::isdigit(static_cast<unsigned char>(s[i]))) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
            if (e - i > 8) return false;
            n.push_back(std::atoi(s.substr(i, e - i).c_str()));
            len.push_back(e - i);
            i = e;
        }
        t = 0;
        if (n.empty()) return s.find_first_not_of(" ") == std::string::npos;
        int d, m, y;
        if (n.size() == 1 && len[0] == 8) d = n[0] / 1000000, m = n[0] / 10000 % 100, y = n[0] % 10000;
        else if (n.size() == 1 && len[0] == 6) d = n[0] / 10000, m = n[0] / 100 % 100, y = n[0] % 100;
        else if (n.size() == 3 && len[0] == 4) y = n[0], m = n[1], d = n[2];
        else if (n.size() == 3) d = n[0], m = n[1], y = n[2];
        else return false;
        if (y < 100) y += 2000;
        std::tm tm{};
        tm.tm_year = y - 1900;
        tm.tm_mon = m - 1;
        tm.tm_mday = d;
        tm.tm_isdst = -1;
        std::tm check = tm;
        if (m < 1 || m > 12 || y < 1971 || y > 2100 || std::mktime(&check) < 0 || check.tm_mday != d || check.tm_mon != m - 1) return false;
        tm.tm_mday += addDays;
        t = std::mktime(&tm);
        return true;
    };
    std::time_t a = 0, b = 0;
    if (!parse(from, 0, a) || !parse(to, 1, b) || (!a && !b)) return false;
    if (a && b && a >= b) { // the wrong way round
        if (!parse(to, 0, a) || !parse(from, 1, b)) return false;
    }
    out = Period::between(a, b);
    return true;
}

void App::askRange(const Period& current, std::function<void(Period)> done) {
    const bool has = current.kind == Period::Custom;
    const std::string a = has && current.from ? dateText(current.from) : "", b = has && current.to ? dateText(current.to - 1) : "";
    auto take = [this, done](const std::string& from, const std::string& to) {
        Period p;
        if (parseRange(from, to, p)) done(p);
        else toast("Das Datum konnte ich nicht lesen. Bitte so: 10.05.2012", 4000);
    };
    if (!platform::native()) { // one line: "10.05.2012-14.05.2012"
        openKeyboard();
        keyboard_->title = "Von-bis, z. B. 10.05.2012-14.05.2012";
        keyboard_->text = has ? a + "-" + b : "";
        keyboard_->done = [take](const std::string& s) {
            size_t m = s.find('-');
            take(s.substr(0, m), m == std::string::npos ? s : s.substr(m + 1));
        };
        return;
    }
    form({{"title", "Zeitraum"},
          {"note", "Beide Tage z\xC3\xA4hlen mit. Ein leeres Feld hei\xC3\x9Ft: ohne Grenze."},
          {"button", "Anzeigen"},
          {"fields", {{{"key", "from"}, {"label", "Von"}, {"hint", "10.05.2012"}, {"type", "date"}, {"value", a}},
                      {{"key", "to"}, {"label", "Bis"}, {"hint", "14.05.2012"}, {"type", "date"}, {"value", b}}}}},
         [take](const std::map<std::string, std::string>& v) { take(v.count("from") ? v.at("from") : "", v.count("to") ? v.at("to") : ""); });
}

std::string App::shortDate(std::time_t t) {
    std::time_t now = std::time(nullptr) + http::clockOffset();
    std::tm a{}, b{};
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    char buf[32];
    const char* f = a.tm_year != b.tm_year ? "%d.%m.%y" : a.tm_yday == b.tm_yday ? "%H:%M Uhr" : "%d.%m.";
    std::strftime(buf, sizeof buf, f, &a);
    return buf;
}

std::string App::orderName(Order o) const {
    switch (o) {
    case Order::New: return "Neueste";
    case Order::Hot: return "Angesagt";
    case Order::Top: return "Top";
    case Order::Talk: return "Viel diskutiert";
    case Order::Mix: return "Gemischt";
    }
    return "";
}

std::string App::orderLabel() const { return orderName(order_) + (ranged() ? std::string(" \xC2\xB7 ") + periodName(period_) : ""); }

std::time_t App::periodStart() const {
    return period_.since(std::time(nullptr) + http::clockOffset());
}

void App::switchPool(int from) {
    const int to = poolKey();
    if (from == to) return;
    bool complete = !all_.empty();
    for (const SourceState& s : sources_) complete &= !s.loading && s.error.empty();
    Pool& o = pools_[from];
    o.all = std::move(all_);
    o.deep = std::move(deep_);
    o.end.clear();
    for (const SourceState& s : sources_) o.end.push_back(s.end);
    o.complete = complete;
    o.loadedMs = lastRefreshMs_;
    ++gen_; // answers still on their way belong to the other pool
    Pool& n = pools_[to];
    all_ = std::move(n.all);
    deep_ = std::move(n.deep);
    lastRefreshMs_ = n.loadedMs;
    for (size_t i = 0; i < sources_.size(); ++i) {
        SourceState& s = sources_[i];
        s.loading = s.again = s.everRequested = s.tagsLoading = false;
        s.tagUntil = 0;
        s.error.clear();
        s.end = i < n.end.size() && n.end[i];
        s.count = 0;
    }
    for (const PostPtr& p : all_)
        if (p->source >= 0 && p->source < static_cast<int>(sources_.size())) ++sources_[static_cast<size_t>(p->source)].count;
    n.all.clear();
    n.deep.clear();
    if (all_.empty() || !n.complete || nowMs_ - n.loadedMs > kPoolMaxAge) lastRefreshMs_ = 0;
    limitToastShown_ = false;
    initialPhase_ = lastRefreshMs_ == 0;
    userMoved_ = false;
}

void App::setOrder(Order o, Period p) {
    if (o == order_ && p == period_) return;
    const int from = poolKey();
    order_ = o;
    period_ = p;
    pinned_.clear();
    switchPool(from);
    feed_.items.clear();
    feed_.sel = 0;
    restorePending_ = false;
    rebuildVisible();
    feed_.y = feed_.target = static_cast<float>(LIST_TOP);
    views_.clear();
    fling_ = 0;
    dirty_ = true;
    saveSettings();
    // Choosing popular posts needs more than one page per account.
    if (order_ == Order::Hot && livePages_ < 3) lastRefreshMs_ = 0;
    if (lastRefreshMs_ == 0) refresh();
}

// Best posts of the period: reads on until enough is known (see top).
void App::startDeep(size_t i) {
    if (deep_.size() < sources_.size()) deep_.resize(sources_.size());
    SourceState& s = sources_[i];
    if (s.loading) return;
    deep_[i] = Deep{};
    s.error.clear();
    s.end = false;
    deepStep(i);
}

void App::deepStep(size_t i) {
    SourceState& s = sources_[i];
    s.loading = true;
    s.everRequested = true;
    s.lastRequestMs = nowMs_;
    s.loadingSince = s.loadingSince ? s.loadingSince : nowMs_;
    auto src = s.src;
    auto cursor = std::make_shared<PageCursor>(deep_[i].cursor);
    Period period = period_;
    jobs_->api(static_cast<int>(i), [this, ep = epoch_, gen = gen_, src, cursor, period, i] {
        auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] { return src->best(period, *cursor); }));
        jobs_->runOnMain([this, ep, gen, src, cursor, res, i] {
            if (ep != epoch_ || gen != gen_) return;
            SourceState& st = sources_[i];
            Deep& d = deep_[i];
            const std::time_t start = periodStart();
            const bool ranked = src->ranked();
            d.cursor = *cursor;
            bool old = !res->posts.empty(), fresh = false;
            for (const PostPtr& p : res->posts) {
                if (p->sortTime >= start) old = false;
                if (!d.ids.insert(p->key()).second) continue;
                fresh = true;
                ++d.seen;
                if (!ranked && (d.oldest == 0 || p->sortTime < d.oldest)) d.oldest = p->sortTime;
                if (written(*p) >= start && (!period_.until() || written(*p) < period_.until())) d.found.push_back(p);
            }
            ++d.pages;
            const bool failed = !res->error.empty();
            const bool finish = failed || res->end || !fresh || (ranked ? d.pages >= src->rankedPages(period_) : old || d.pages >= src->bestPages());
            d.covered = ranked || old;
            if (finish) {
                st.loading = false;
                st.loadingSince = 0;
                // After a first page a failure only means: the rest is missing.
                if (failed && d.pages == 1) {
                    st.error = res->error;
                    if (!touch) toast(std::string(platformName(src->platform())) + ": " + res->error);
                } else {
                    st.lastOk = std::time(nullptr);
                }
                st.end = !ranked || failed || res->end || !fresh;
            }
            if ((d.pages == 1 || finish) && !failed) {
                // Show something at once, everything when the search is done.
                std::vector<PostPtr> best = d.found;
                const bool talk = order_ == Order::Talk;
                std::stable_sort(best.begin(), best.end(), [&](const PostPtr& a, const PostPtr& b) { return engagement(*a, talk) > engagement(*b, talk); });
                if (best.size() > kKeepBest) best.resize(kKeepBest);
                mergePosts(src->platform(), std::move(best), false, static_cast<int>(i));
            }
            if (finish) {
                d.found.clear();
                loadLocalTags(i, start, period_.until());
            } else {
                deepStep(i);
            }
            if (!anyLoading()) initialPhase_ = false;
            if (finish && !failed && !d.covered && d.oldest > start && d.pages > 1)
                toast(std::string(platformName(src->platform())) + " reicht nur bis " + shortDate(d.oldest) + " zur\xC3\xBC" "ck", 5000);
            dirty_ = true;
        });
    });
}

bool App::anyLoading() const {
    for (const SourceState& s : sources_)
        if (s.loading || s.tagsLoading) return true;
    return false;
}

// Bluesky: posts with the hashtags followed in this app, for the same span of
// time as the timeline that was just loaded.
void App::loadLocalTags(size_t i, std::time_t since, std::time_t until) {
    auto src = sources_[i].src;
    if (src->localTags().empty()) return;
    sources_[i].tagsLoading = true;
    const bool top = ranged();
    jobs_->api(static_cast<int>(i), [this, ep = epoch_, gen = gen_, src, since, until, top, i] {
        auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] { return src->tagPosts(since, until, top); }));
        jobs_->runOnMain([this, ep, gen, src, res, i] {
            if (ep != epoch_ || gen != gen_) return;
            sources_[i].tagsLoading = false;
            if (!res->error.empty()) std::fprintf(stderr, "hashtags: %s\n", res->error.c_str());
            // Unfollowed in the meantime, or in the timeline anyway?
            std::set<std::string> tags, have;
            for (const std::string& t : src->localTags()) tags.insert(t);
            for (const PostPtr& p : all_)
                if (p->viaTag.empty()) have.insert(p->key());
            std::vector<PostPtr> posts;
            for (const PostPtr& p : res->posts)
                if (tags.count(p->viaTag) && !have.count(p->key())) posts.push_back(p);
            mergePosts(src->platform(), std::move(posts), false, static_cast<int>(i));
            dirty_ = true;
        });
    });
}

// What could not be searched: Mastodon keeps about 800 posts per timeline.
std::string App::coverageNote() const {
    if (!ranged()) return "";
    std::string s;
    for (size_t i = 0; i < sources_.size() && i < deep_.size(); ++i) {
        const Deep& d = deep_[i];
        if (!filterMatchesSource(static_cast<int>(i)) || sources_[i].loading || d.covered || d.pages == 0 || d.oldest == 0) continue;
        s += (s.empty() ? "" : "\n") + sources_[i].src->displayName() + " (" + platformName(sources_[i].src->platform()) + "): die neuesten " +
             std::to_string(d.seen) + " Beitr\xC3\xA4ge, zur\xC3\xBC" "ck bis " + shortDate(d.oldest);
    }
    return s.empty() ? s : "Nicht der ganze Zeitraum ist durchsuchbar:\n" + s;
}

// Most popular first, [0, frozen) stays as it is.
void App::rankPosts(std::vector<PostPtr>& items, size_t frozen, Order order) const {
    const bool best = order == Order::Top || order == Order::Talk; // otherwise "hot": age counts too
    // Numbers differ a lot between the networks (thousands of likes on
    // Bluesky, a dozen on a small server): compare every post with what
    // is usual in its own network.
    const bool talk = order == Order::Talk;
    std::map<Platform, std::vector<double>> weights;
    for (const PostPtr& p : items) weights[p->platform].push_back(engagement(*p, talk));
    struct Stat {
        double mean = 0, dev = 0.7;
    };
    std::map<Platform, Stat> stats;
    for (auto& [platform, w] : weights) {
        size_t n = w.size();
        Stat& st = stats[platform];
        if (best) {
            // Lemmy sends only the best posts, the others everything. An
            // average would put Lemmy at a disadvantage, so the tenth best
            // post of each network is the yardstick.
            std::sort(w.rbegin(), w.rend());
            n = std::min<size_t>(n, 30);
        }
        double sum = 0, sq = 0;
        for (size_t i = 0; i < n; ++i) {
            sum += w[i];
            sq += w[i] * w[i];
        }
        double mean = sum / static_cast<double>(n);
        st.dev = std::max(0.7, std::sqrt(std::max(0.0, sq / static_cast<double>(n) - mean * mean)));
        st.mean = best ? w[std::min<size_t>(9, w.size() - 1)] : mean;
    }
    std::time_t now = std::time(nullptr) + http::clockOffset();
    std::unordered_map<const Post*, double> score;
    for (const PostPtr& p : items) {
        const Stat& st = stats[p->platform];
        double v = (engagement(*p, talk) - st.mean) / st.dev;
        if (!best) v -= std::max(0.0, static_cast<double>(now - p->sortTime) / 3600) / 8;
        score[p.get()] = v;
    }
    std::stable_sort(items.begin() + static_cast<long>(frozen), items.end(),
                     [&](const PostPtr& a, const PostPtr& b) { return score[a.get()] > score[b.get()]; });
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
        rankPosts(items, frozen, order_);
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
                                                 {Order::Top, "Top: die beliebtesten"},
                                                 {Order::Talk, "Viel diskutiert"},
                                                 {Order::Mix, "Gemischt: Konten im Wechsel"}};
    for (const auto& o : all) {
        Order v = o.first;
        ActionItem it;
        it.label = (v == order_ ? "\xE2\x9C\x93 " : "") + std::string(o.second);
        if (v == Order::Top || v == Order::Talk) {
            it.label += v == order_ ? std::string(" (") + periodName(period_) + ")" : " \xE2\x80\xA6";
            it.run = [this, v] { openPeriodMenu(v); };
        } else {
            it.run = [this, v] { setOrder(v, period_); };
        }
        if (v == order_) m->sel = static_cast<int>(m->items.size());
        m->items.push_back(std::move(it));
    }
    actions_ = std::move(m);
}

void App::openPeriodMenu(Order o) {
    openPeriodMenu(o, o == order_, period_, [this, o](Period p) { setOrder(o, p); });
}

void App::openPeriodMenu(Order o, bool active, Period current, std::function<void(Period)> choose) {
    auto m = std::make_unique<ActionMenu>();
    m->title = orderName(o) + ": aus welchem Zeitraum?";
    const std::pair<Period::Kind, const char*> all[] = {{Period::Hours6, "Letzte 6 Stunden"}, {Period::Day, "Letzte 24 Stunden"}, {Period::Week, "Letzte 7 Tage"},
                                                  {Period::Month, "Letzte 30 Tage"},    {Period::Year, "Letztes Jahr"},     {Period::All, "Insgesamt"}};
    for (const auto& a : all) {
        Period p = a.first;
        ActionItem it;
        bool on = p == current && active;
        it.label = (on ? "\xE2\x9C\x93 " : "") + std::string(a.second);
        it.run = [choose, p] { choose(p); };
        if (p == current) m->sel = static_cast<int>(m->items.size());
        m->items.push_back(std::move(it));
    }
    ActionItem it;
    const bool on = current.kind == Period::Custom;
    it.label = (on && active ? "\xE2\x9C\x93 " : "") + std::string("Von \xE2\x80\x93 bis") + (on ? ": " + periodName(current) : " \xE2\x80\xA6");
    it.run = [this, current, choose] { askRange(current, choose); };
    if (on) m->sel = static_cast<int>(m->items.size());
    m->items.push_back(std::move(it));
    actions_ = std::move(m);
}
