// Profiles, hashtags, communities, search, the action menu (Y) and the
// on-screen keyboard.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "RichTextParse.h"
#include "UiConst.h"

#include <algorithm>
#include <optional>
#include <set>

using namespace ui;

// ================================================================== helpers

ListView* App::pushView(std::unique_ptr<ListView> v) {
    v->serial = ++viewSerial_;
    ListView* raw = v.get();
    views_.push_back(std::move(v));
    applyChromeSoon();
    return raw;
}

bool App::viewAlive(const ListView* v, uint64_t serial) const {
    for (const auto& x : views_)
        if (x.get() == v && x->serial == serial) return true;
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
        if (!v->rank.empty() && a->kind == ItemKind::Post && b->kind == ItemKind::Post) {
            auto x = v->rank.find(a.get()), y = v->rank.find(b.get());
            if (x != v->rank.end() && y != v->rank.end()) return x->second < y->second;
        }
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
    if (v->box) {
        loadSearch(v, more);
        return;
    }
    for (size_t i = 0; i < v->pagers.size(); ++i) {
        Pager& pg = v->pagers[i];
        if (pg.loading || pg.end || !pg.error.empty() || v->insidePaused) continue;
        if (more && pg.requested && nowMs_ - pg.lastMs < 3000) continue; // same throttle as the feed
        if (more && !pg.requested) continue;
        if (!more && pg.requested) continue;
        if (pg.source < 0 || pg.source >= static_cast<int>(sources_.size())) continue;
        pg.loading = true;
        pg.requested = true;
        pg.lastMs = nowMs_;
        v->loading = true;
        auto src = sources_[pg.source].src;
        auto fetch = pg.fetch;
        auto cursor = pg.cursor;
        int si = pg.source;
        jobs_->api(si, [this, ep = epoch_, serial = v->serial, v, i, src, fetch, cursor, si]() {
            auto res = std::make_shared<FetchResult>(guarded<FetchResult>([&] { return fetch(*src, *cursor); }));
            jobs_->runOnMain([this, ep, serial, v, i, res, si]() {
                if (ep != epoch_) return;
                if (!viewAlive(v, serial)) return;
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
                if (v->inside && !pg.end && pg.error.empty() && pg.cursor->scanned > 0) {
                    // Reads on by itself until a screenful is found, at most
                    // 1000 posts at a time.
                    if (v->all.size() < 8 && ++v->insideSteps < 5) {
                        rebuildView(v);
                        pg.lastMs = nowMs_ - 4000;
                        loadView(v, true);
                        return;
                    }
                    v->insidePaused = true;
                }
                rebuildView(v);
                insideFooter(v);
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
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openTag(const std::string& tagIn) {
    std::string tag = tagIn;
    while (size_t n = hashSign(tag, 0)) tag.erase(0, n);
    if (tag.empty()) return;
    if (touch) {
        openTagSearch(tag);
        return;
    }
    auto v = newView(ViewKind::Tag, "#" + tag);
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (!sources_[i].src->supportsTags()) continue;
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [tag](Source& s, PageCursor& c) {
            const bool first = !c.started;
            FetchResult r = s.tag(tag, c);
            if (first && s.canFollowTags())
                if (PostPtr h = s.tagInfo(tag)) r.posts.insert(r.posts.begin(), h);
            return r;
        };
        v->pagers.push_back(pg);
    }
    if (v->pagers.empty()) {
        toast("Keine Quelle mit Hashtags eingerichtet");
        return;
    }
    ListView* raw = pushView(std::move(v));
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
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openSearch(const std::string& typed) {
    const std::string q = plainSigns(typed);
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
    ListView* raw = pushView(std::move(v));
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
    case ItemKind::Tag:
        if (ListView* v = touch ? searchView() : nullptr; v && v->box->what == Find::Tags && v->box->q == p->tagName) break; // is open already
        openTag(p->tagName);
        break;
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
    auto src = sources_[si].src;
    if (!src->canAct()) {
        toast(p->platform == Platform::Mastodon || p->platform == Platform::Pixelfed
                  ? "Daf\xC3\xBCr fehlt ein Token mit Schreibrecht (config.ini)"
                  : "Daf\xC3\xBCr fehlt ein Login (config.ini)");
        return;
    }
    std::string busy = p->key() + "#" + std::to_string(static_cast<int>(a == Action::Downvote ? Action::Upvote : a));
    if (!busyActions_.insert(busy).second) return; // still running
    Post copy = *p;
    PostPtr target = p;
    // Show the result right away; an error puts the old state back.
    {
        Post now = *p;
        if (a == Action::Like && p->platform != Platform::Lemmy) {
            if (now.liked != on) now.likes += on ? 1 : -1;
            now.liked = on;
        } else if (a == Action::Boost) {
            if (now.boosted != on) now.boosts += on ? 1 : -1;
            now.boosted = on;
        } else if (a == Action::Bookmark) {
            now.bookmarked = on;
        } else {
            int vote = !on ? 0 : a == Action::Downvote ? -1 : 1;
            now.score += vote - now.myVote;
            now.myVote = vote;
        }
        applyState(now, p);
    }
    jobs_->api(si, [this, ep = epoch_, src, copy, target, a, on, busy]() mutable {
        auto before = std::make_shared<Post>(copy);
        std::string err = guardedText([&] { return src->act(copy, a, on); });
        auto result = std::make_shared<Post>(copy);
        jobs_->runOnMain([this, ep, err, result, target, a, on, busy, before]() {
            busyActions_.erase(busy);
            if (ep != epoch_) return;
            if (!err.empty()) {
                applyState(*before, target);
                toast(err, 5000);
                return;
            }
            applyState(*result, target);
            if (a == Action::Bookmark) toast(on ? "Gespeichert" : "Nicht mehr gespeichert", 1500);
        });
    });
}

// The same post can exist as separate objects (feed, profile, hashtag,
// search): update every copy.
void App::applyState(const Post& r, const PostPtr& target) {
    std::string key = target->key();
    auto apply = [&](const PostPtr& x) {
        if (!x || x->key() != key) return;
        x->liked = r.liked;
        x->boosted = r.boosted;
        x->bookmarked = r.bookmarked;
        x->likes = r.likes;
        x->boosts = r.boosts;
        x->score = r.score;
        x->myVote = r.myVote;
        x->likeRef = r.likeRef;
        x->boostRef = r.boostRef;
        x->poll = r.poll;
    };
    apply(target);
    auto applyAll = [&](const std::vector<PostPtr>& list) {
        for (const PostPtr& x : list) {
            apply(x);
            if (x->quote) apply(x->quote);
        }
    };
    applyAll(all_);
    for (const auto& pool : pools_) applyAll(pool.second.all);
    for (const auto& v : views_) {
        for (const PostPtr& x : v->list.items) {
            apply(x);
            if (x->quote) apply(x->quote);
        }
        for (const PostPtr& x : v->all) apply(x);
    }
    cardCache_.clear();
}

void App::openActions(const PostPtr& p) {
    auto m = std::make_unique<ActionMenu>();
    int si = sourceFor(*p);
    bool canAct = si >= 0 && sources_[si].src->canAct();
    std::set<std::string> seen;
    auto add = [&](const std::string& label, std::function<void()> fn, bool enabled = true, std::optional<Icon> icon = std::nullopt) {
        if (!seen.insert(label).second) return;
        m->items.push_back({label, std::move(fn), enabled, icon ? static_cast<int>(*icon) : -1});
    };

    if (p->kind == ItemKind::Post) {
        m->title = p->author.displayName;
        // On the phone these have their own buttons below the post.
        if (!touch) switch (p->platform) {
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
        if (!touch && si >= 0 && sources_[si].src->composeCaps().reply) {
            add("\xE2\x86\xA9 Antworten", [this, p] { replyTo(p); });
        }
        if (!touch) add(p->bookmarked ? "\xE2\x98\x85 Nicht mehr speichern" : "\xE2\x98\x86 Speichern",
            [this, p] { runAction(p, Action::Bookmark, !p->bookmarked); }, canAct);
        if (!touch && p->poll && !p->poll->voted && !p->poll->expired && !p->poll->multiple && canAct)
            for (size_t i = 0; i < p->poll->options.size(); ++i)
                add("\xF0\x9F\x93\x8A Stimme: " + p->poll->options[i].title, [this, p, i] { runVote(p, {static_cast<int>(i)}); });
        if (touch && !p->url.empty()) {
            std::string url = p->url;
            add("Link teilen", [url] { platform::share(url); }, true, Icon::Share);
            add("Im Browser \xC3\xB6" "ffnen", [url] { platform::openUrl(url); }, true, Icon::Globe);
        }
        if (touch && !p->body.empty())
            add("Text kopieren", [this, p] {
                std::string t = p->title.empty() ? p->body.plain() : p->title + "\n\n" + p->body.plain();
                SDL_SetClipboardText(t.c_str());
                toast("Text kopiert", 1500);
            }, true, Icon::Edit);
        if (p->isSelf && canAct)
            add("L\xC3\xB6schen \xE2\x80\xA6", [this, p] {
                confirm("Diesen Beitrag wirklich l\xC3\xB6schen? Das l\xC3\xA4sst sich nicht r\xC3\xBC" "ckg\xC3\xA4ngig machen.", "L\xC3\xB6schen",
                        [this, p] { runDelete(p); });
            }, true, Icon::Trash);
        bool inOwnThread = !views_.empty() && views_.back()->kind == ViewKind::Thread && views_.back()->post == p;
        if (!inOwnThread)
            add("\xF0\x9F\x92\xAC Thread \xC3\xB6" "ffnen", [this, p] { openThread(p); });
        if (!p->media.empty()) add("\xF0\x9F\x96\xBC Bilder ansehen", [this, p] { openViewer(p, 0); });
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
                            while (size_t n = hashSign(tag, 0)) tag.erase(0, n);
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
        std::shared_ptr<Source> src = si >= 0 ? sources_[si].src : nullptr;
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
        if (p->kind == ItemKind::Tag && si >= 0 && sources_[si].src->canFollowTags() && p->followRef.empty())
            add(p->iFollow ? "\xE2\x9E\x96 Entfolgen" : "\xE2\x9E\x95 Folgen", [this, p] { runFollow(p, !p->iFollow); }, canAct);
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

