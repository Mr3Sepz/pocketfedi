// Profiles, hashtags, communities, search, the action menu (Y) and the
// on-screen keyboard.
#include "App.h"

#include "Http.h"
#include "UiConst.h"

#include <algorithm>
#include <set>

using namespace ui;

// ================================================================== helpers

bool App::viewAlive(const ListView* v) const {
    for (const auto& x : views_)
        if (x.get() == v) return true;
    return false;
}

void App::stamp(const PostPtr& p, int source) {
    if (!p) return;
    p->source = source;
    if (p->quote) p->quote->source = source;
}

int App::sourceFor(const Post& p) const {
    if (p.source >= 0 && p.source < static_cast<int>(sources_.size())) return p.source;
    for (size_t i = 0; i < sources_.size(); ++i)
        if (sources_[i].src->platform() == p.platform) return static_cast<int>(i);
    return -1;
}

// ==================================================================== views

namespace {
int groupRank(ItemKind k) {
    switch (k) {
    case ItemKind::Account: return 0;
    case ItemKind::Tag: return 1;
    case ItemKind::Community: return 2;
    default: return 3;
    }
}
const char* groupTitle(int rank) {
    static const char* t[] = {"Profile", "Hashtags", "Communities", "Beitr\xC3\xA4ge"};
    return t[rank];
}
} // namespace

void App::rebuildView(ListView* v) {
    std::string selKey;
    if (v->list.sel < static_cast<int>(v->list.items.size())) selKey = v->list.items[v->list.sel]->key();
    std::vector<PostPtr> sorted = v->all;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const PostPtr& a, const PostPtr& b) {
        if (v->grouped && groupRank(a->kind) != groupRank(b->kind)) return groupRank(a->kind) < groupRank(b->kind);
        return a->sortTime > b->sortTime;
    });
    v->list.items.clear();
    v->list.modes.clear();
    int lastGroup = -1;
    for (const PostPtr& p : sorted) {
        if (v->grouped && groupRank(p->kind) != lastGroup) {
            lastGroup = groupRank(p->kind);
            auto h = std::make_shared<Post>();
            h->kind = ItemKind::Header;
            h->id = std::string("header:") + groupTitle(lastGroup);
            h->title = groupTitle(lastGroup);
            v->list.items.push_back(h);
            v->list.modes.push_back(CardMode::Feed);
        }
        v->list.items.push_back(p);
        // The profile/community header of its own view is shown large.
        bool own = (v->kind == ViewKind::Profile || v->kind == ViewKind::Community) && p->kind != ItemKind::Post &&
                   v->list.items.size() == 1;
        v->list.modes.push_back(own ? CardMode::Detail : CardMode::Feed);
    }
    v->list.sel = 0;
    for (size_t i = 0; i < v->list.items.size(); ++i)
        if (v->list.items[i]->key() == selKey) v->list.sel = static_cast<int>(i);
    // Search: start on the first real result, not on a section header.
    if (selKey.empty() && v->grouped && v->list.items.size() > 1) {
        v->list.sel = 1;
        float below = static_cast<float>(LIST_TOP + text_->lineHeight(fs_) + 8 + GAP);
        v->list.y = v->list.target = below; // keep the "Profile" heading visible
    }
    cardCache_.clear();
}

void App::loadView(ListView* v, bool more) {
    if (v->kind == ViewKind::Thread) return;
    for (size_t i = 0; i < v->pagers.size(); ++i) {
        Pager& pg = v->pagers[i];
        if (pg.loading || pg.end || !pg.error.empty()) continue;
        if (more && pg.requested && nowMs_ - pg.lastMs < 3000) continue; // same throttle as the feed
        if (more && !pg.requested) continue;
        if (!more && pg.requested) continue;
        if (pg.source < 0 || pg.source >= static_cast<int>(sources_.size())) continue;
        pg.loading = true;
        pg.requested = true;
        pg.lastMs = nowMs_;
        v->loading = true;
        Source* src = sources_[pg.source].src.get();
        auto fetch = pg.fetch;
        auto cursor = pg.cursor;
        int si = pg.source;
        jobs_->api([this, v, i, src, fetch, cursor, si]() {
            auto res = std::make_shared<FetchResult>(fetch(*src, *cursor));
            jobs_->runOnMain([this, v, i, res, si]() {
                if (!viewAlive(v)) return;
                Pager& pg = v->pagers[i];
                pg.loading = false;
                pg.end = res->end;
                pg.error = res->error;
                bool any = false;
                for (const Pager& o : v->pagers) any |= o.loading;
                v->loading = any;
                if (!res->error.empty()) {
                    std::string name = platformName(sources_[si].src->platform());
                    toast(name + ": " + res->error);
                    if (v->pagers.size() == 1 && v->all.empty()) v->error = name + ": " + res->error;
                }
                std::set<std::string> have;
                for (const PostPtr& p : v->all) have.insert(p->key());
                for (PostPtr& p : res->posts) {
                    stamp(p, si);
                    if (have.insert(p->key()).second) v->all.push_back(p);
                }
                rebuildView(v);
            });
        });
    }
}

namespace {
std::unique_ptr<ListView> newView(ViewKind k, const std::string& title) {
    auto v = std::make_unique<ListView>();
    v->kind = k;
    v->title = title;
    v->list.y = v->list.target = LIST_TOP;
    return v;
}
} // namespace

void App::openProfile(int source, const std::string& ref, const std::string& title) {
    if (source < 0 || ref.empty()) {
        toast("Profil nicht verf\xC3\xBCgbar");
        return;
    }
    auto v = newView(ViewKind::Profile, "\xF0\x9F\x91\xA4 " + title);
    Pager pg;
    pg.source = source;
    pg.fetch = [ref](Source& s, PageCursor& c) { return s.profile(ref, c); };
    v->pagers.push_back(pg);
    ListView* raw = v.get();
    views_.push_back(std::move(v));
    loadView(raw, false);
}

void App::openTag(const std::string& tagIn) {
    std::string tag = tagIn;
    while (!tag.empty() && tag[0] == '#') tag.erase(0, 1);
    if (tag.empty()) return;
    auto v = newView(ViewKind::Tag, "#" + tag);
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (!sources_[i].src->supportsTags()) continue;
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [tag](Source& s, PageCursor& c) { return s.tag(tag, c); };
        v->pagers.push_back(pg);
    }
    if (v->pagers.empty()) {
        toast("Keine Quelle mit Hashtags eingerichtet");
        return;
    }
    ListView* raw = v.get();
    views_.push_back(std::move(v));
    loadView(raw, false);
}

void App::openCommunity(int source, const std::string& nameIn) {
    std::string name = nameIn;
    if (!name.empty() && name[0] == '!') name.erase(0, 1);
    if (source < 0 || sources_[source].src->platform() != Platform::Lemmy) {
        source = -1;
        for (size_t i = 0; i < sources_.size(); ++i)
            if (sources_[i].src->platform() == Platform::Lemmy) source = static_cast<int>(i);
    }
    if (source < 0 || name.empty()) {
        toast("Kein Lemmy-Konto eingerichtet");
        return;
    }
    auto v = newView(ViewKind::Community, "!" + name);
    Pager pg;
    pg.source = source;
    pg.fetch = [name](Source& s, PageCursor& c) { return s.community(name, c); };
    v->pagers.push_back(pg);
    ListView* raw = v.get();
    views_.push_back(std::move(v));
    loadView(raw, false);
}

void App::openSearch(const std::string& q) {
    if (q.empty()) return;
    lastQuery_ = q;
    // "#tag" is a hashtag timeline, "!name@host" a Lemmy community.
    if (q[0] == '#' && q.find(' ') == std::string::npos) {
        openTag(q);
        return;
    }
    if (q[0] == '!' && q.find('@') != std::string::npos && q.find(' ') == std::string::npos) {
        openCommunity(-1, q);
        return;
    }
    auto v = newView(ViewKind::Search, "\xF0\x9F\x94\x8D " + q);
    v->grouped = true;
    for (size_t i = 0; i < sources_.size(); ++i) {
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [q](Source& s, PageCursor& c) {
            c.started = true;
            return s.search(q);
        };
        v->pagers.push_back(pg);
    }
    ListView* raw = v.get();
    views_.push_back(std::move(v));
    loadView(raw, false);
}

void App::activate(const PostPtr& p) {
    switch (p->kind) {
    case ItemKind::Account: {
        // Already the header of this profile? Nothing to open.
        if (!views_.empty() && views_.back()->kind == ViewKind::Profile && !views_.back()->list.items.empty() &&
            views_.back()->list.items[0] == p) {
            openActions(p); // follow, lists
            return;
        }
        openProfile(sourceFor(*p), p->author.id, p->author.displayName);
        break;
    }
    case ItemKind::Tag: openTag(p->tagName); break;
    case ItemKind::Community:
        if (!views_.empty() && views_.back()->kind == ViewKind::Community && !views_.back()->list.items.empty() &&
            views_.back()->list.items[0] == p) {
            openActions(p);
            return;
        }
        openCommunity(sourceFor(*p), p->tagName);
        break;
    default: break;
    }
}

// ============================================================ action menu

void App::runAction(const PostPtr& p, Action a, bool on) {
    int si = sourceFor(*p);
    if (si < 0) return;
    Source* src = sources_[si].src.get();
    if (!src->canAct()) {
        toast(p->platform == Platform::Mastodon || p->platform == Platform::Pixelfed
                  ? "Daf\xC3\xBCr fehlt ein Token mit Schreibrecht (config.ini)"
                  : "Daf\xC3\xBCr fehlt ein Login (config.ini)");
        return;
    }
    Post copy = *p;
    PostPtr target = p;
    jobs_->api([this, src, copy, target, a, on]() mutable {
        std::string err = src->act(copy, a, on);
        auto result = std::make_shared<Post>(copy);
        jobs_->runOnMain([this, err, result, target, a, on]() {
            if (!err.empty()) {
                toast(err);
                return;
            }
            // The same post can exist as separate objects (feed, profile,
            // hashtag, search): update every copy.
            std::string key = target->key();
            auto apply = [&](const PostPtr& x) {
                if (!x || x->key() != key) return;
                x->liked = result->liked;
                x->boosted = result->boosted;
                x->likes = result->likes;
                x->boosts = result->boosts;
                x->score = result->score;
                x->myVote = result->myVote;
                x->likeRef = result->likeRef;
                x->boostRef = result->boostRef;
            };
            apply(target);
            for (const PostPtr& x : all_) {
                apply(x);
                if (x->quote) apply(x->quote);
            }
            for (const auto& v : views_) {
                for (const PostPtr& x : v->list.items) {
                    apply(x);
                    if (x->quote) apply(x->quote);
                }
                for (const PostPtr& x : v->all) apply(x);
            }
            const char* what = "";
            switch (a) {
            case Action::Like: what = on ? "\xE2\x99\xA5 gesetzt" : "\xE2\x99\xA5 entfernt"; break;
            case Action::Boost: what = on ? "\xE2\x87\x84 geteilt" : "\xE2\x87\x84 zur\xC3\xBC" "ckgenommen"; break;
            case Action::Upvote: what = on ? "\xE2\x96\xB2 Upvote" : "Vote entfernt"; break;
            case Action::Downvote: what = on ? "\xE2\x96\xBC Downvote" : "Vote entfernt"; break;
            }
            toast(what, 1800);
        });
    });
}

void App::openActions(const PostPtr& p) {
    auto m = std::make_unique<ActionMenu>();
    int si = sourceFor(*p);
    bool canAct = si >= 0 && sources_[si].src->canAct();
    std::set<std::string> seen;
    auto add = [&](const std::string& label, std::function<void()> fn, bool enabled = true) {
        if (!seen.insert(label).second) return;
        m->items.push_back({label, std::move(fn), enabled});
    };

    if (p->kind == ItemKind::Post) {
        m->title = p->author.displayName;
        switch (p->platform) {
        case Platform::Mastodon:
        case Platform::Pixelfed:
            add(p->liked ? "\xE2\x99\xA5 Favorit entfernen" : "\xE2\x99\xA5 Favorisieren",
                [this, p] { runAction(p, Action::Like, !p->liked); }, canAct);
            add(p->boosted ? "\xE2\x87\x84 Boost zur\xC3\xBC" "cknehmen" : "\xE2\x87\x84 Boosten",
                [this, p] { runAction(p, Action::Boost, !p->boosted); }, canAct);
            break;
        case Platform::Bluesky:
            add(p->liked ? "\xE2\x99\xA5 Gef\xC3\xA4llt mir entfernen" : "\xE2\x99\xA5 Gef\xC3\xA4llt mir",
                [this, p] { runAction(p, Action::Like, !p->liked); }, canAct);
            add(p->boosted ? "\xE2\x87\x84 Repost entfernen" : "\xE2\x87\x84 Reposten",
                [this, p] { runAction(p, Action::Boost, !p->boosted); }, canAct);
            break;
        case Platform::Lemmy:
            add(p->myVote > 0 ? "\xE2\x96\xB2 Upvote entfernen" : "\xE2\x96\xB2 Upvote",
                [this, p] { runAction(p, Action::Upvote, p->myVote <= 0); }, canAct);
            add(p->myVote < 0 ? "\xE2\x96\xBC Downvote entfernen" : "\xE2\x96\xBC Downvote",
                [this, p] { runAction(p, Action::Downvote, p->myVote >= 0); }, canAct);
            break;
        }
        if (si >= 0 && sources_[si].src->composeCaps().reply) {
            std::string prefill;
            if ((p->platform == Platform::Mastodon || p->platform == Platform::Pixelfed) && !p->author.handle.empty())
                prefill = p->author.handle + " ";
            add("\xE2\x86\xA9 Antworten", [this, p, si, prefill] { openCompose(si, p, nullptr, prefill); });
        }
        bool inOwnThread = !views_.empty() && views_.back()->kind == ViewKind::Thread && views_.back()->post == p;
        if (!inOwnThread)
            add("\xF0\x9F\x92\xAC Thread \xC3\xB6" "ffnen", [this, p] { openThread(p); });
        if (!p->media.empty())
            add("\xF0\x9F\x96\xBC Bilder ansehen", [this, p] {
                viewer_ = std::make_unique<Viewer>();
                viewer_->post = p;
                viewer_->lastInput = nowMs_;
            });
        add("\xF0\x9F\x91\xA4 " + p->author.displayName,
            [this, p, si] { openProfile(si, p->author.id, p->author.displayName); });
        if (!p->boostedBy.empty() && !p->boostedById.empty())
            add("\xF0\x9F\x91\xA4 " + p->boostedBy + " (hat geteilt)",
                [this, p, si] { openProfile(si, p->boostedById, p->boostedBy); });
        if (!p->community.empty() && !p->title.empty())
            add("\xF0\x9F\x91\xA5 !" + p->community, [this, p, si] { openCommunity(si, p->community); });
        // Mentions, hashtags and communities in the text (also in a quote).
        auto scan = [&](const Post& post) {
            for (const Block& b : post.body.blocks) {
                for (const Span& sp : b.spans) {
                    std::string text = sp.text;
                    if (sp.style & StyleMention) {
                        std::string ref = !sp.href.empty() ? sp.href : text;
                        add("\xF0\x9F\x91\xA4 " + text, [this, ref, text, si] { openProfile(si, ref, text); });
                    } else if (sp.style & StyleTag) {
                        if (!text.empty() && text[0] == '!')
                            add("\xF0\x9F\x91\xA5 " + text, [this, text, si] { openCommunity(si, text); });
                        else {
                            std::string tag = text;
                            while (!tag.empty() && tag[0] == '#') tag.erase(0, 1);
                            if (tag.empty()) tag = sp.href;
                            if (!tag.empty()) add("# " + tag, [this, tag] { openTag(tag); });
                        }
                    }
                }
            }
        };
        scan(*p);
        if (p->quote) {
            PostPtr q = p->quote;
            if (!q->author.id.empty())
                add("\xF0\x9F\x91\xA4 " + q->author.displayName + " (zitiert)",
                    [this, q, si] { openProfile(si, q->author.id, q->author.displayName); });
            if (!q->id.empty() && !q->author.id.empty())
                add("\xF0\x9F\x92\xAC Zitierten Beitrag \xC3\xB6" "ffnen", [this, q] { openThread(q); });
            scan(*q);
        }
    } else if (p->kind == ItemKind::Account) {
        m->title = p->author.displayName;
        bool isHeader = !views_.empty() && views_.back()->kind == ViewKind::Profile && !views_.back()->list.items.empty() &&
                        views_.back()->list.items[0] == p;
        if (!isHeader) add("\xF0\x9F\x91\xA4 Profil \xC3\xB6" "ffnen", [this, p] { activate(p); });
        Source* src = si >= 0 ? sources_[si].src.get() : nullptr;
        if (src && !p->isSelf && p->platform != Platform::Lemmy) {
            if (p->followRef == "requested")
                add("\xE2\x9E\x96 Anfrage zur\xC3\xBC" "ckziehen", [this, p] { runFollow(p, false); }, canAct);
            else if (p->iFollow)
                add("\xE2\x9E\x96 Entfolgen", [this, p] { runFollow(p, false); }, canAct);
            else
                add("\xE2\x9E\x95 Folgen", [this, p] { runFollow(p, true); }, canAct);
        }
        if (src && src->supportsFollowLists()) {
            std::string ref = p->author.id, name = p->author.displayName;
            add("\xF0\x9F\x91\xA5 Folgt (" + std::to_string(p->following) + ")",
                [this, si, ref, name] { openFollows(si, ref, false, name); });
            add("\xF0\x9F\x91\xA5 Follower (" + std::to_string(p->followers) + ")",
                [this, si, ref, name] { openFollows(si, ref, true, name); });
        }
        if (src && src->composeCaps().post && !p->isSelf && p->platform != Platform::Lemmy) {
            std::string prefill = p->author.handle + " ";
            add("\xE2\x9C\x8F Erw\xC3\xA4hnen", [this, si, prefill] { openCompose(si, nullptr, nullptr, prefill); });
        }
        PostPtr copy = p;
        auto scanBio = [&]() {
            for (const Block& b : copy->body.blocks)
                for (const Span& sp : b.spans)
                    if ((sp.style & StyleTag) && !sp.text.empty() && sp.text[0] == '#') {
                        std::string tag = sp.text.substr(1);
                        add("# " + tag, [this, tag] { openTag(tag); });
                    }
        };
        scanBio();
    } else if (p->kind == ItemKind::Tag || p->kind == ItemKind::Community) {
        m->title = p->kind == ItemKind::Tag ? "#" + p->tagName : "!" + p->tagName;
        bool isHeader = !views_.empty() && !views_.back()->list.items.empty() && views_.back()->list.items[0] == p;
        if (!isHeader) add("\xC3\x96" "ffnen", [this, p] { activate(p); });
        if (p->kind == ItemKind::Community && si >= 0) {
            add(p->iFollow ? "\xE2\x9E\x96 Abo beenden" : "\xE2\x9E\x95 Abonnieren",
                [this, p] { runFollow(p, !p->iFollow); }, canAct);
            if (sources_[si].src->composeCaps().post)
                add("\xE2\x9C\x8F Neuer Beitrag in !" + p->tagName, [this, p, si] { openCompose(si, nullptr, p, ""); });
        }
    } else {
        return;
    }
    if (m->items.empty()) return;
    actions_ = std::move(m);
}

void App::updateActions() {
    ActionMenu& m = *actions_;
    int n = static_cast<int>(m.items.size());
    if (repeat(Btn::Down)) m.sel = (m.sel + 1) % n;
    if (repeat(Btn::Up)) m.sel = (m.sel + n - 1) % n;
    if (pressed(Btn::B) || pressed(Btn::Y)) {
        actions_.reset();
        return;
    }
    if (pressed(Btn::A)) {
        ActionItem item = m.items[m.sel];
        actions_.reset(); // the action may open a view or the viewer
        if (item.run) item.run();
    }
}

void App::drawActions() {
    ActionMenu& m = *actions_;
    fillRect({0, 0, W, H}, {0, 0, 0, 150});
    const int rowH = 32, visible = 10;
    int n = static_cast<int>(m.items.size());
    int rows = std::min(n, visible);
    SDL_Rect box{W / 2 - 220, 0, 440, 52 + rows * rowH};
    box.y = std::max(TOP + 4, (H - box.h) / 2);
    fillRect(box, {30, 30, 40, 255});
    rectOutline(box, {70, 70, 90, 255});
    text_->drawClipped(m.title, box.x + 14, box.y + 10, box.w - 28, 18, FontStyle::Bold, kText);
    int first = std::clamp(m.sel - visible / 2, 0, std::max(0, n - visible));
    for (int i = 0; i < rows; ++i) {
        int idx = first + i;
        SDL_Rect r{box.x + 8, box.y + 42 + i * rowH, box.w - 16, rowH - 2};
        if (idx == m.sel) fillRect(r, {54, 54, 74, 255});
        const ActionItem& it = m.items[idx];
        bool explained = it.label.find('(') != std::string::npos;
        text_->drawClipped(it.label + (it.enabled || explained ? "" : "  (Login n\xC3\xB6tig)"), r.x + 10, r.y + 5, r.w - 20, 17,
                           FontStyle::Regular, it.enabled ? kText : kFaint);
    }
    if (n > visible) {
        int barH = std::max(16, rows * rowH * visible / n);
        int barY = box.y + 42 + (rows * rowH - barH) * first / std::max(1, n - visible);
        fillRect({box.x + box.w - 5, barY, 3, barH}, {255, 255, 255, 90});
    }
}

// =============================================================== keyboard

namespace {
const std::vector<std::vector<std::string>> kKeys = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-"},
    {"q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "\xC3\xBC"},
    {"a", "s", "d", "f", "g", "h", "j", "k", "l", "\xC3\xB6", "\xC3\xA4"},
    {"y", "x", "c", "v", "b", "n", "m", "\xC3\x9F", ".", "_", "@"},
    {"#", "!", "?", ":", "/", "'", "&", "+", ",", "(", ")"},
    {"SHIFT", "SPACE", "DEL", "OK"},
};
std::string upper(const std::string& k) {
    if (k == "\xC3\xBC") return "\xC3\x9C";
    if (k == "\xC3\xB6") return "\xC3\x96";
    if (k == "\xC3\xA4") return "\xC3\x84";
    if (k.size() == 1 && k[0] >= 'a' && k[0] <= 'z') return std::string(1, static_cast<char>(k[0] - 32));
    return k;
}
void popUtf8(std::string& s) {
    if (s.empty()) return;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    s.erase(i);
}
} // namespace

void App::openKeyboard() {
    keyboard_ = std::make_unique<Keyboard>();
    keyboard_->title = "Suchen (Profile, #Hashtags, Beitr\xC3\xA4ge, !Communities)";
    keyboard_->text = lastQuery_;
    keyboard_->done = [this](const std::string& q) { openSearch(q); };
}

void App::updateKeyboard() {
    Keyboard& k = *keyboard_;
    int rows = static_cast<int>(kKeys.size());
    auto rowLen = [&](int r) { return static_cast<int>(kKeys[r].size()); };
    if (repeat(Btn::Right)) k.col = (k.col + 1) % rowLen(k.row);
    if (repeat(Btn::Left)) k.col = (k.col + rowLen(k.row) - 1) % rowLen(k.row);
    auto moveRow = [&](int d) {
        int from = k.row;
        k.row = (k.row + d + rows) % rows;
        // keep the horizontal position between the normal and the special row
        if (rowLen(k.row) != rowLen(from)) {
            double rel = (k.col + 0.5) / rowLen(from);
            k.col = std::clamp(static_cast<int>(rel * rowLen(k.row)), 0, rowLen(k.row) - 1);
        }
    };
    if (repeat(Btn::Down)) moveRow(1);
    if (repeat(Btn::Up)) moveRow(-1);
    auto finish = [&]() {
        std::string q = k.text;
        while (!q.empty() && q.back() == ' ') q.pop_back();
        while (!q.empty() && q.front() == ' ') q.erase(0, 1);
        auto done = k.done;
        keyboard_.reset();
        if (!q.empty() && done) done(q);
    };
    if (pressed(Btn::Select)) {
        keyboard_.reset();
        return;
    }
    if (pressed(Btn::Start)) {
        finish();
        return;
    }
    if (repeat(Btn::B)) {
        if (k.text.empty()) {
            keyboard_.reset();
            return;
        }
        popUtf8(k.text);
    }
    if (pressed(Btn::Y) || pressed(Btn::L1)) k.shift = !k.shift;
    if (repeat(Btn::X)) k.text += ' ';
    if (repeat(Btn::A)) {
        const std::string& key = kKeys[k.row][k.col];
        if (key == "SHIFT") k.shift = !k.shift;
        else if (key == "SPACE") k.text += ' ';
        else if (key == "DEL") popUtf8(k.text);
        else if (key == "OK") {
            finish();
            return;
        } else {
            k.text += k.shift ? upper(key) : key;
            k.shift = false;
        }
        if (k.text.size() > 120) popUtf8(k.text);
    }
}

void App::drawKeyboard() {
    Keyboard& k = *keyboard_;
    fillRect({0, 0, W, H}, {12, 12, 16, 250});
    text_->drawClipped(k.title, 16, 10, W - 32, 15, FontStyle::Bold, kDim);
    SDL_Rect field{16, 34, W - 32, 40};
    fillRect(field, {30, 30, 40, 255});
    rectOutline(field, {90, 90, 120, 255});
    std::string shown = k.text;
    float tw = text_->measure(shown, 20, FontStyle::Regular);
    // keep the end of long input visible
    while (tw > field.w - 30 && !shown.empty()) {
        size_t i = 0;
        nextCodepoint(shown, i);
        shown.erase(0, i);
        tw = text_->measure(shown, 20, FontStyle::Regular);
    }
    float end = text_->draw(shown, field.x + 10, field.y + 6, 20, FontStyle::Regular, kText);
    if ((nowMs_ / 500) % 2 == 0) fillRect({field.x + 11 + static_cast<int>(end), field.y + 8, 2, 24}, kAccent);

    const int top = 88, keyH = 44, gap = 4;
    for (size_t r = 0; r < kKeys.size(); ++r) {
        const auto& row = kKeys[r];
        bool special = r + 1 == kKeys.size();
        int n = static_cast<int>(row.size());
        int y = top + static_cast<int>(r) * (keyH + gap);
        int x = 16;
        int totalW = W - 32;
        for (int c = 0; c < n; ++c) {
            int kw = special ? (c == 1 ? totalW * 2 / 5 : totalW / 5) - gap : (totalW - gap * (n - 1)) / n;
            SDL_Rect key{x, y, kw, keyH};
            bool sel = static_cast<int>(r) == k.row && c == k.col;
            bool active = row[c] == "SHIFT" && k.shift;
            fillRect(key, sel ? SDL_Color{80, 110, 200, 255} : active ? SDL_Color{60, 60, 90, 255} : SDL_Color{36, 36, 48, 255});
            std::string label = row[c];
            if (label == "SHIFT") label = "\xE2\x87\xA7 Gro\xC3\x9F";
            else if (label == "SPACE") label = "Leerzeichen";
            else if (label == "DEL") label = "\xE2\x8C\xAB L\xC3\xB6schen";
            else if (label == "OK") label = "\xF0\x9F\x94\x8D Suchen";
            else if (k.shift) label = upper(label);
            int size = special ? 16 : 20;
            float lw = text_->measure(label, size, FontStyle::Bold);
            text_->draw(label, key.x + (kw - lw) / 2, y + (keyH - text_->lineHeight(size)) / 2, size, FontStyle::Bold,
                        kText);
            x += kw + gap;
        }
    }
    drawHints("A Taste  B L\xC3\xB6schen  X Leerzeichen  Y Gro\xC3\x9F  START Suchen  SELECT Abbrechen");
}

// ============================================================ list rows

std::string App::platformLabel(const Post& p) const {
    std::string name = platformName(p.platform);
    // Accounts/posts from other servers reached through a Mastodon/Pixelfed
    // account (Lemmy users, Threads, Bluesky bridge ...): "via Mastodon".
    if ((p.platform == Platform::Mastodon || p.platform == Platform::Pixelfed) && p.source >= 0 &&
        p.source < static_cast<int>(sources_.size())) {
        std::string host = sources_[p.source].src->label();
        const std::string& h = p.author.handle;
        if (!host.empty() && h.size() > host.size() + 1 &&
            h.compare(h.size() - host.size() - 1, std::string::npos, "@" + host) != 0)
            return "via " + name;
    }
    return name;
}

void App::drawFooter(const Post& p, int x, int y, int w, int size) {
    float cx = static_cast<float>(x);
    auto seg = [&](const std::string& s, SDL_Color c, bool bold = false) {
        cx += text_->draw(s, cx, y, size, bold ? FontStyle::Bold : FontStyle::Regular, c);
        cx += size * 1.2f;
    };
    const SDL_Color likeC{255, 95, 135, 255}, boostC{90, 205, 125, 255}, upC{255, 145, 60, 255}, downC{120, 155, 255, 255};
    if (p.hasScore) {
        SDL_Color c = p.myVote > 0 ? upC : p.myVote < 0 ? downC : kDim;
        std::string arrow = p.myVote < 0 ? "\xE2\x96\xBC " : "\xE2\x96\xB2 ";
        seg(arrow + fmtCount(p.score), c, p.myVote != 0);
        seg("\xF0\x9F\x92\xAC " + fmtCount(p.replies), kDim);
    } else {
        seg("\xE2\x86\xA9 " + fmtCount(p.replies), kDim);
        seg("\xE2\x87\x84 " + fmtCount(p.boosts), p.boosted ? boostC : kDim, p.boosted);
        seg("\xE2\x99\xA5 " + fmtCount(p.likes), p.liked ? likeC : kDim, p.liked);
    }
    std::string pn = platformLabel(p);
    float pw = text_->measure(pn, size, FontStyle::Bold);
    text_->draw(pn, x + w - pw, y, size, FontStyle::Bold, platformColor(p.platform));
}

int App::specialCard(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw) {
    const int small = fs_ - 4;
    const int smallLh = text_->lineHeight(small);
    if (p.kind == ItemKind::Header) {
        int h = text_->lineHeight(fs_) + 8;
        if (draw) {
            text_->draw(p.title, x + 6, y + 6, fs_, FontStyle::Bold, kDim);
            fillRect({x + 6, y + h - 2, w - 12, 1}, {60, 60, 74, 255});
            if (selected) fillRect({x, y + 4, 3, h - 6}, kAccent);
        }
        return h;
    }
    const bool big = mode == CardMode::Detail;
    const int pad = 10, stripe = 4;
    int ix = x + stripe + pad, iw = w - stripe - 2 * pad;
    if (draw) {
        int h = specialCard(p, x, y, w, mode, selected, false);
        if (y > H || y + h < 0) return h;
        fillRect({x, y, w, h}, selected ? kCardSel : kCard);
        fillRect({x, y, stripe, h}, platformColor(p.platform));
        if (selected) {
            SDL_Color c = platformColor(p.platform);
            fillRect({x, y, w, 2}, {c.r, c.g, c.b, 160});
        }
    }
    int cy = y + pad;

    if (p.kind == ItemKind::Tag) {
        if (draw) {
            text_->drawClipped("#" + p.tagName, ix, cy, iw, fs_ + 2, FontStyle::Bold, kAccent);
            std::string info = std::string(platformName(p.platform));
            if (p.postsCount > 0) info += "  \xC2\xB7  " + fmtCount(p.postsCount) + " Beitr\xC3\xA4ge in 7 Tagen";
            text_->draw(info, ix, cy + text_->lineHeight(fs_ + 2), small, FontStyle::Regular, kDim);
        }
        return text_->lineHeight(fs_ + 2) + smallLh + 2 * pad;
    }

    // Account / Community
    if (!p.notifLine.empty()) {
        if (draw) text_->drawClipped(p.notifLine, ix, cy, iw, small + 1, FontStyle::Bold, kAccent);
        cy += text_->lineHeight(small + 1) + 4;
    }
    if (big && !p.bannerUrl.empty()) {
        int bh = 110;
        if (draw) drawImage(images_->get(p.bannerUrl, ImageClass::Preview), {x + stripe, y, w - stripe, bh}, true, false);
        cy = y + bh - 30;
    }
    int av = big ? 64 : 44;
    if (draw) {
        SDL_Rect ar{ix, cy, av, av};
        if (big) fillRect({ar.x - 2, ar.y - 2, av + 4, av + 4}, selected ? kCardSel : kCard);
        if (!p.author.avatarUrl.empty()) drawImage(images_->get(p.author.avatarUrl, ImageClass::Avatar), ar, true, false);
        else fillRect(ar, {50, 50, 62, 255});
    }
    int nx = ix + av + 10;
    int textTop = big && !p.bannerUrl.empty() ? cy + 32 : cy;
    if (draw) {
        int nameSize = big ? fs_ + 2 : fs_;
        text_->drawClipped(p.author.displayName, nx, textTop, ix + iw - nx, nameSize, FontStyle::Bold, kText);
        text_->drawClipped(p.author.handle, nx, textTop + text_->lineHeight(nameSize), ix + iw - nx, small,
                           FontStyle::Regular, kDim);
    }
    cy = std::max(cy + av, textTop + text_->lineHeight(big ? fs_ + 2 : fs_) + smallLh) + 6;

    // Bio / description
    CardCache& cc = cache(p, iw, big ? CardMode::Detail : CardMode::Compact);
    if (!cc.body.lines.empty()) {
        int total = static_cast<int>(cc.body.lines.size());
        int lines = big ? total : std::min(2, total);
        if (draw) drawLayout(renderer_, *text_, cc.body, ix, cy, lines, -10, H + 10);
        cy += cc.body.lines[lines - 1].y + cc.body.lines[lines - 1].height + 6;
    }
    // Counts
    std::string counts;
    if (p.kind == ItemKind::Community) {
        counts = fmtCount(p.followers) + " Abonnenten  \xC2\xB7  " + fmtCount(p.postsCount) + " Beitr\xC3\xA4ge";
    } else if (p.platform == Platform::Lemmy) {
        counts = fmtCount(p.postsCount) + " Beitr\xC3\xA4ge  \xC2\xB7  " + fmtCount(p.following) + " Kommentare";
    } else {
        counts = fmtCount(p.postsCount) + " Beitr\xC3\xA4ge  \xC2\xB7  folgt " + fmtCount(p.following) + "  \xC2\xB7  " +
                 fmtCount(p.followers) + " Follower";
    }
    // Relationship badges
    std::string rel;
    if (p.isSelf) rel = "Das bist du";
    else if (p.kind == ItemKind::Community && p.iFollow) rel = "\xE2\x9C\x93 abonniert";
    else if (p.followRef == "requested") rel = "Anfrage gesendet";
    else if (p.iFollow && p.followedBy) rel = "\xE2\x9C\x93 ihr folgt euch";
    else if (p.iFollow) rel = "\xE2\x9C\x93 du folgst";
    else if (p.followedBy) rel = "folgt dir";
    if (!rel.empty()) {
        if (draw) text_->draw(rel, ix, cy, small, FontStyle::Bold, kAccent);
        cy += smallLh + 2;
    }
    if (draw) {
        text_->drawClipped(counts, ix, cy, iw * 0.8f, small, FontStyle::Regular, kDim);
        std::string pn = platformLabel(p);
        float pw = text_->measure(pn, small, FontStyle::Bold);
        text_->draw(pn, ix + iw - pw, cy, small, FontStyle::Bold, platformColor(p.platform));
    }
    cy += smallLh;
    return cy - y + pad;
}
