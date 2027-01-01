// "Surprise me": opens a random popular community (Lemmy) or hashtag
// (Mastodon, Bluesky, Pixelfed). On the page a button rolls again.
#include "App.h"

#include "UiConst.h"

#include <algorithm>
#include <random>

using namespace ui;

namespace {
constexpr uint32_t kFresh = 1800000; // ms, then the list is asked for again
}

unsigned App::random() {
    static std::mt19937 gen{opt_.headless ? 7u : std::random_device{}()};
    return static_cast<unsigned>(gen());
}

// One account per server; the networks that fit the wish.
std::vector<int> App::diceSources(Dice d, int where) const {
    std::vector<int> out;
    for (Find f : {Find::Communities, Find::Tags}) {
        if ((d == Dice::Communities && f == Find::Tags) || (d == Dice::Tags && f == Find::Communities)) continue;
        for (int i : searchSources(f))
            if (where < 0 || static_cast<int>(sources_[static_cast<size_t>(i)].src->platform()) == where) out.push_back(i);
    }
    return out;
}

void App::rollDice(Dice d, int where) {
    if (diceRolling_) return;
    std::vector<int> list = diceSources(d, where);
    if (list.empty()) {
        toast(d == Dice::Communities ? "Daf\xC3\xBCr fehlt ein Lemmy-Konto" : d == Dice::Tags ? "Daf\xC3\xBCr fehlt ein Konto bei Mastodon, Bluesky oder Pixelfed" : "Noch kein Konto eingerichtet");
        return;
    }
    // Every network has the same chance, however many accounts it has.
    std::map<Platform, std::vector<int>> byNet;
    for (int i : list) byNet[sources_[static_cast<size_t>(i)].src->platform()].push_back(i);
    std::vector<int> order;
    while (!byNet.empty()) {
        auto it = std::next(byNet.begin(), static_cast<long>(random() % byNet.size()));
        for (size_t n = it->second.size(); n > 0; --n) {
            size_t k = random() % n;
            order.push_back(it->second[k]);
            it->second.erase(it->second.begin() + static_cast<long>(k));
        }
        byNet.erase(it);
    }
    rollFrom(d, where, order);
}

// Takes the first account; when it has nothing or fails, the next one.
void App::rollFrom(Dice d, int where, std::vector<int> order) {
    if (order.empty()) {
        diceRolling_ = false;
        toast("Gerade nichts gefunden. Versuch es gleich noch einmal.");
        return;
    }
    const int si = order.front();
    order.erase(order.begin());
    DicePool& pool = dicePools_[si];
    if (pool.loadedMs && nowMs_ - pool.loadedMs < kFresh && openFromPool(d, where, si)) return;
    diceRolling_ = true;
    dirty_ = true;
    auto src = sources_[static_cast<size_t>(si)].src;
    jobs_->api(si, [this, ep = epoch_, src, si, d, where, order, roll = random()] {
        auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] { return src->popular(roll); }));
        jobs_->runOnMain([this, ep, res, si, d, where, order] {
            dirty_ = true;
            diceRolling_ = false;
            if (ep != epoch_) return;
            if (!res->error.empty()) std::fprintf(stderr, "random: %s\n", res->error.c_str());
            DicePool& p = dicePools_[si];
            p.items.clear();
            for (PostPtr& x : res->posts) {
                stamp(x, si);
                p.items.push_back(x);
            }
            p.loadedMs = res->error.empty() ? std::max<uint32_t>(1, nowMs_) : 0;
            // Everything was shown once: start again.
            if (std::all_of(p.items.begin(), p.items.end(), [&](const PostPtr& x) { return diceSeen_.count(x->id) > 0; })) diceSeen_.clear();
            if (!openFromPool(d, where, si)) rollFrom(d, where, order);
        });
    });
}

bool App::openFromPool(Dice d, int where, int source) {
    DicePool& p = dicePools_[source];
    while (!p.items.empty()) {
        const size_t k = random() % p.items.size();
        PostPtr x = p.items[k];
        p.items.erase(p.items.begin() + static_cast<long>(k));
        if (!diceSeen_.insert(x->id).second) continue;
        // "Another one" replaces the page, back leads to where it began.
        if (!views_.empty() && views_.back()->dice && !views_.back()->root) views_.pop_back();
        if (x->kind == ItemKind::Community) openCommunity(source, x->tagName);
        else openTagSearch(x->tagName);
        if (!views_.empty()) {
            views_.back()->dice = 1 + static_cast<int>(d);
            views_.back()->diceWhere = where;
        }
        dirty_ = true;
        return true;
    }
    p.loadedMs = 0; // all shown: ask for more next time
    return false;
}

void App::drawDice(int x, int y, int size, SDL_Color c, SDL_Color dots) {
    shapes_->roundRect({x, y, size, size}, size / 4, c);
    const int r = std::max(2, size / 6);
    for (auto [px, py] : {std::pair{28, 28}, {72, 28}, {50, 50}, {28, 72}, {72, 72}})
        shapes_->roundRect({x + size * px / 100 - r / 2, y + size * py / 100 - r / 2, r, r}, r / 2, dots);
}

void App::drawDiceButton(const ListView& v) {
    const int h = S(44), size = S(15), ds = S(20);
    const std::string label = diceRolling_ ? "W\xC3\xBCrfelt \xE2\x80\xA6" : "Noch einmal";
    const int w = S(14) + ds + S(9) + static_cast<int>(text_->measure(label, size, FontStyle::Bold)) + S(16);
    const int x = S(12), y = H - BOT - h - S(12);
    shapes_->roundRect({x, y, w, h}, h / 2, kAccent);
    drawDice(x + S(14), y + (h - ds) / 2, ds, kBg, kAccent);
    text_->draw(label, x + S(14) + ds + S(9), y + (h - text_->lineHeight(size)) / 2, size, FontStyle::Bold, kBg);
    const Dice d = static_cast<Dice>(v.dice - 1);
    addHit({x - S(4), y - S(4), w + S(8), h + S(8)}, "dice", [this, d, where = v.diceWhere] { rollDice(d, where); });
}
