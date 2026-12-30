// Writing posts and replies, following, own profile, notifications.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>
#include <chrono>
#include <random>
#include <cstdlib>
#include <ctime>

using namespace ui;

namespace {

const char* kVisibilities[] = {"public", "unlisted", "private", "direct"};
const char* kVisibilityNames[] = {"\xC3\xB6" "ffentlich", "nicht gelistet", "nur Follower", "nur Erw\xC3\xA4hnte"};

// Time-ordered 13 character key (an AT Protocol "TID"): record key of the
// post on Bluesky, Idempotency-Key on Mastodon.
std::string makeKey() {
    static const char* a = "234567abcdefghijklmnopqrstuvwxyz";
    static uint64_t last = 0;
    uint64_t us = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                            std::chrono::system_clock::now().time_since_epoch()).count());
    if (us <= last) us = last + 1;
    last = us;
    uint64_t v = ((us & 0x1FFFFFFFFFFFFFULL) << 10) | (static_cast<uint64_t>(std::random_device{}()) & 0x3FF);
    std::string s(13, '2');
    for (int i = 12; i >= 0; --i) {
        s[static_cast<size_t>(i)] = a[v & 31];
        v >>= 5;
    }
    return s;
}

const std::vector<std::vector<std::string>> kComposeKeys = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-"},
    {"q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "\xC3\xBC"},
    {"a", "s", "d", "f", "g", "h", "j", "k", "l", "\xC3\xB6", "\xC3\xA4"},
    {"y", "x", "c", "v", "b", "n", "m", "\xC3\x9F", ".", ",", "@"},
    {"#", "!", "?", ":", "/", "'", "\"", "(", ")", "&", "\xE2\x99\xA5"},
    {"SHIFT", "SPACE", "ENTER", "DEL", "SEND"},
};

std::string upperKey(const std::string& k) {
    if (k == "\xC3\xBC") return "\xC3\x9C";
    if (k == "\xC3\xB6") return "\xC3\x96";
    if (k == "\xC3\xA4") return "\xC3\x84";
    if (k == "-") return "_";
    if (k == ".") return ";";
    if (k == ",") return "*";
    if (k.size() == 1 && k[0] >= 'a' && k[0] <= 'z') return std::string(1, static_cast<char>(k[0] - 32));
    return k;
}

size_t prevCp(const std::string& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}
size_t nextCp(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}
int countCps(const std::string& s) {
    int n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

} // namespace

// ============================================================ compose

void App::openCompose(int source, const PostPtr& replyTo, const PostPtr& community, const std::string& prefill) {
    if (source < 0 || source >= static_cast<int>(sources_.size())) return;
    Source& src = *sources_[source].src;
    ComposeCaps caps = src.composeCaps();
    if ((replyTo && !caps.reply) || (!replyTo && !caps.post)) {
        toast(replyTo ? "Antworten braucht ein Login/Token mit Schreibrecht"
                      : "Neue Beitr\xC3\xA4ge sind mit diesem Konto nicht m\xC3\xB6glich");
        return;
    }
    auto c = std::make_unique<ComposeView>();
    c->source = source;
    c->caps = caps;
    c->req.replyTo = replyTo;
    c->req.community = community;
    c->needsTitle = community != nullptr;
    c->editingTitle = c->needsTitle;
    std::string account = src.displayName();
    if (replyTo) c->header = "\xE2\x86\xA9 Antwort an " + replyTo->author.displayName + "  \xC2\xB7  " + account;
    else if (community) c->header = "\xE2\x9C\x8F Neuer Beitrag in !" + community->tagName;
    else c->header = "\xE2\x9C\x8F Neuer Beitrag  \xC2\xB7  " + std::string(platformName(src.platform())) + " " + account;
    c->draftKey = src.section + "|" + (replyTo ? replyTo->key() : community ? community->key() : "new");
    auto d = drafts_.find(c->draftKey);
    c->text = d != drafts_.end() ? d->second : prefill;
    c->cursor = c->text.size();
    if (draftTitles_.count(c->draftKey)) c->title = draftTitles_[c->draftKey];
    // A reply is never more public than the post it answers.
    if (replyTo)
        for (int i = 0; i < 4; ++i)
            if (replyTo->visibility == kVisibilities[i]) c->visibility = i;
    if (platform::native()) {
        PendingPost pp;
        pp.req = c->req;
        pp.source = source;
        pp.epoch = epoch_;
        nlohmann::json m = {{"do", "compose"}, {"key", c->draftKey}, {"text", c->text}, {"max", caps.maxChars}, {"images", caps.maxImages},
                            {"needsImage", caps.needsImage && !replyTo}, {"titleField", c->needsTitle}, {"cw", caps.contentWarning},
                            {"nsfw", community != nullptr}, {"account", std::string(platformName(src.platform())) + " \xC2\xB7 " + account}};
        m["header"] = replyTo ? "Antwort an " + replyTo->author.displayName : community ? "Neuer Beitrag in !" + community->tagName : "Neuer Beitrag";
        m["quote"] = replyTo ? (replyTo->title.empty() ? replyTo->body.plain() : replyTo->title) : "";
        if (replyTo) m["cwText"] = replyTo->contentWarning;
        if (caps.visibility) {
            m["visibilities"] = nlohmann::json::array();
            for (int i = 0; i < (src.platform() == Platform::Pixelfed ? 3 : 4); ++i)
                m["visibilities"].push_back({{"value", kVisibilities[i]}, {"label", kVisibilityNames[i]}});
            m["visibility"] = kVisibilities[c->visibility];
        }
        pendingPosts_[c->draftKey] = pp;
        platform::call(m);
        return;
    }
    compose_ = std::move(c);
}

void App::openNewPostPicker() {
    auto m = std::make_unique<ActionMenu>();
    m->title = "Neuer Beitrag mit \xE2\x80\xA6";
    for (size_t i = 0; i < sources_.size(); ++i) {
        Source& s = *sources_[i].src;
        ComposeCaps caps = s.composeCaps();
        if (s.platform() == Platform::Lemmy) {
            // Lemmy posts belong to a community: choose it first.
            if (touch && caps.post) {
                int li = static_cast<int>(i);
                m->items.push_back({"Lemmy  " + s.displayName() + " (Community w\xC3\xA4hlen)", [this, li] { openSubscriptions(li); }, true});
            }
            continue;
        }
        int si = static_cast<int>(i);
        std::string label = std::string(platformName(s.platform())) + "  " + s.displayName();
        bool can = caps.post && (!caps.needsImage || platform::native());
        if (caps.needsImage) label += platform::native() ? "  (mit Foto)" : "  (nur mit Foto m\xC3\xB6glich)";
        m->items.push_back({label, [this, si] { openCompose(si, nullptr, nullptr, ""); }, can});
    }
    if (m->items.empty()) {
        toast("Kein Konto zum Posten eingerichtet");
        return;
    }
    if (m->items.size() == 1 && m->items[0].enabled) {
        m->items[0].run();
        return;
    }
    actions_ = std::move(m);
}

void App::updateCompose() {
    ComposeView& c = *compose_;
    if (c.sending) return;
    if (c.confirm) {
        if (pressed(Btn::A)) sendCompose();
        else if (pressed(Btn::B)) c.confirm = false;
        return;
    }
    std::string& field = c.editingTitle ? c.title : c.text;
    int rows = static_cast<int>(kComposeKeys.size());
    auto rowLen = [&](int r) { return static_cast<int>(kComposeKeys[r].size()); };
    if (repeat(Btn::Right)) c.col = (c.col + 1) % rowLen(c.row);
    if (repeat(Btn::Left)) c.col = (c.col + rowLen(c.row) - 1) % rowLen(c.row);
    auto moveRow = [&](int d) {
        int from = c.row;
        c.row = (c.row + d + rows) % rows;
        if (rowLen(c.row) != rowLen(from)) {
            double rel = (c.col + 0.5) / rowLen(from);
            c.col = std::clamp(static_cast<int>(rel * rowLen(c.row)), 0, rowLen(c.row) - 1);
        }
    };
    if (repeat(Btn::Down)) moveRow(1);
    if (repeat(Btn::Up)) moveRow(-1);
    if (repeat(Btn::L1)) c.cursor = prevCp(field, c.cursor);
    if (repeat(Btn::R1)) c.cursor = nextCp(field, c.cursor);
    bool mastodonLike = sources_[c.source].src->platform() == Platform::Mastodon ||
                        sources_[c.source].src->platform() == Platform::Pixelfed;
    if (pressed(Btn::R2) && mastodonLike) c.visibility = (c.visibility + 1) % 4;
    if (pressed(Btn::Y)) c.shift = !c.shift;
    auto insert = [&](const std::string& t) {
        field.insert(c.cursor, t);
        c.cursor += t.size();
    };
    auto backspace = [&]() {
        if (c.cursor == 0) return;
        size_t p = prevCp(field, c.cursor);
        field.erase(p, c.cursor - p);
        c.cursor = p;
    };
    auto next = [&]() {
        if (c.editingTitle) {
            if (c.title.empty()) {
                toast("Bitte zuerst einen Titel eingeben");
                return;
            }
            c.editingTitle = false;
            c.cursor = c.text.size();
            return;
        }
        if (c.text.empty() && !c.needsTitle) {
            toast("Noch kein Text");
            return;
        }
        if (countCps(c.text) > c.caps.maxChars) {
            toast("Zu lang: h\xC3\xB6" "chstens " + std::to_string(c.caps.maxChars) + " Zeichen");
            return;
        }
        c.confirm = true;
    };
    if (repeat(Btn::X)) insert(" ");
    if (repeat(Btn::B)) backspace();
    if (pressed(Btn::Start)) {
        next();
        return;
    }
    if (pressed(Btn::Select)) {
        // Keep the draft; it comes back when the same reply is opened again.
        if (!c.text.empty()) drafts_[c.draftKey] = c.text;
        else drafts_.erase(c.draftKey);
        draftTitles_[c.draftKey] = c.title;
        compose_.reset();
        toast("Entwurf behalten", 1500);
        return;
    }
    if (repeat(Btn::A)) {
        const std::string& key = kComposeKeys[c.row][c.col];
        if (key == "SHIFT") c.shift = !c.shift;
        else if (key == "SPACE") insert(" ");
        else if (key == "ENTER") {
            if (c.editingTitle) next();
            else insert("\n");
        } else if (key == "DEL") backspace();
        else if (key == "SEND") next();
        else {
            insert(c.shift ? upperKey(key) : key);
            c.shift = false;
        }
    }
}

void App::sendCompose() {
    ComposeView& c = *compose_;
    c.sending = true;
    Compose req = c.req;
    req.text = c.text;
    req.title = c.title;
    req.visibility = kVisibilities[c.visibility];
    publish(std::move(req), c.source, c.draftKey);
}

void App::publish(Compose req, int si, const std::string& draftKey) {
    if (si < 0 || si >= static_cast<int>(sources_.size())) return;
    // One key per draft and text: a retry after a timeout does not post twice.
    std::string sendId = draftKey + "|" + req.title + "|" + req.text + "|" + std::to_string(req.media.size());
    std::string& key = sendKeys_[sendId];
    if (key.empty()) key = makeKey();
    req.idempotency = key;
    if (!busyActions_.insert("send|" + draftKey).second) return;
    if (touch) toast(req.media.empty() ? "Sende \xE2\x80\xA6" : "Lade Bilder hoch \xE2\x80\xA6", 60000);
    auto src = sources_[static_cast<size_t>(si)].src;
    jobs_->api(si, [this, ep = epoch_, src, req, si, draftKey, sendId]() {
        auto created = std::make_shared<PostPtr>();
        std::string err = guardedText([&] { return src->publish(req, *created); });
        jobs_->runOnMain([this, ep, err, created, req, si, draftKey, sendId]() {
            busyActions_.erase("send|" + draftKey);
            if (!err.empty()) {
                if (compose_) {
                    compose_->sending = false;
                    compose_->confirm = false;
                }
                toast("Nicht gesendet: " + err, 8000);
                if (platform::native() && ep == epoch_) {
                    // The input screen kept the draft (text and pictures).
                    PostPtr r = req.replyTo, c = req.community;
                    auto m = std::make_unique<ActionMenu>();
                    m->title = "Nicht gesendet: " + err;
                    m->items.push_back({"Entwurf \xC3\xB6" "ffnen und erneut versuchen", [this, si, r, c] { openCompose(si, r, c, ""); }, true});
                    m->items.push_back({"Sp\xC3\xA4ter (Entwurf bleibt gespeichert)", nullptr, true});
                    actions_ = std::move(m);
                }
                return;
            }
            drafts_.erase(draftKey);
            draftTitles_.erase(draftKey);
            sendKeys_.erase(sendId);
            pendingPosts_.erase(draftKey);
            if (platform::native()) platform::call({{"do", "composeSent"}, {"key", draftKey}});
            compose_.reset();
            toast("\xE2\x9C\x93 Gesendet", 2500);
            if (ep == epoch_ && *created) insertCreated(*created, req.replyTo, req.community, si);
        });
    });
}

void App::insertCreated(const PostPtr& created, const PostPtr& replyTo, const PostPtr& community, int source) {
    stamp(created, source);
    if (replyTo) {
        replyTo->replies += 1;
        // Show the reply below its target in an open thread.
        for (auto& v : views_) {
            if (v->kind != ViewKind::Thread) continue;
            CardList& l = v->list;
            for (size_t i = 0; i < l.items.size(); ++i) {
                if (l.items[i] != replyTo && l.items[i]->key() != replyTo->key()) continue;
                created->depth = (v->post == l.items[i]) ? 1 : l.items[i]->depth + 1;
                l.items.insert(l.items.begin() + static_cast<long>(i) + 1, created);
                l.modes.insert(l.modes.begin() + static_cast<long>(i) + 1, CardMode::Detail);
                break;
            }
        }
    } else if (community) {
        for (auto& v : views_)
            if (v->kind == ViewKind::Community) {
                v->all.push_back(created);
                rebuildView(v.get());
            }
    } else {
        created->sortTime = std::time(nullptr) + 1;
        all_.insert(all_.begin(), created);
        pinned_ = created->key();
        rebuildVisible();
        if (views_.empty()) {
            feed_.sel = 0;
            feed_.y = feed_.target = LIST_TOP;
        }
    }
    cardCache_.clear();
}

void App::drawCompose() {
    ComposeView& c = *compose_;
    fillRect({0, 0, W, H}, {12, 12, 16, 252});
    text_->drawClipped(c.header, 12, 6, W - 24, 15, FontStyle::Bold, kText);
    int y = 28;
    if (c.req.replyTo) {
        std::string excerpt = c.req.replyTo->title.empty() ? c.req.replyTo->body.plain() : c.req.replyTo->title;
        Layout el = layoutPlain(*text_, excerpt, W - 36, 13, FontStyle::Italic, kDim);
        fillRect({12, y, 3, std::min(el.height, 2 * text_->lineHeight(13))}, {80, 80, 100, 255});
        drawLayout(renderer_, *text_, el, 22, y, 2);
        y += std::min(el.height, 2 * text_->lineHeight(13)) + 6;
    }
    bool mastodonLike = sources_[c.source].src->platform() == Platform::Mastodon ||
                        sources_[c.source].src->platform() == Platform::Pixelfed;
    // Fields
    auto field = [&](const std::string& label, const std::string& value, bool active, int fy, int fh, int size) {
        SDL_Rect box{12, fy, W - 24, fh};
        fillRect(box, {26, 26, 34, 255});
        rectOutline(box, active ? SDL_Color{110, 140, 230, 255} : SDL_Color{60, 60, 74, 255});
        std::string shown = value;
        if (active) shown.insert(std::min(c.cursor, shown.size()), "\xE2\x96\x8F"); // ▏ caret
        if (shown.empty()) shown = label;
        Layout l = layoutPlain(*text_, shown, box.w - 16, size, FontStyle::Regular, value.empty() && !active ? kFaint : kText);
        // keep the caret line visible: scroll to the bottom when too long
        int off = std::max(0, l.height - (fh - 8));
        SDL_Rect clip{box.x + 1, box.y + 1, box.w - 2, box.h - 2};
        SDL_RenderSetClipRect(renderer_, &clip);
        drawLayout(renderer_, *text_, l, box.x + 8, box.y + 4 - off, -1, box.y, box.y + box.h);
        SDL_RenderSetClipRect(renderer_, nullptr);
    };
    int textTop = y;
    if (c.needsTitle) {
        field("Titel", c.title, c.editingTitle, y, 30, 15);
        textTop = y + 34;
    }
    int textH = 196 - textTop;
    field(c.needsTitle ? "Text (optional)" : "Text", c.text, !c.editingTitle, textTop, std::max(60, textH), 16);
    int n = countCps(c.text);
    std::string counter = std::to_string(n) + "/" + std::to_string(c.caps.maxChars);
    float cw = text_->measure(counter, 12, FontStyle::Bold);
    text_->draw(counter, W - 16 - cw, 198, 12, FontStyle::Bold, n > c.caps.maxChars ? kError : kDim);
    if (mastodonLike)
        text_->draw("Sichtbarkeit: " + std::string(kVisibilityNames[c.visibility]) + "  (R2)", 14, 198, 12,
                    FontStyle::Regular, kDim);

    // Keys
    const int top = 216, keyH = 34, gap = 3;
    for (size_t r = 0; r < kComposeKeys.size(); ++r) {
        const auto& row = kComposeKeys[r];
        bool special = r + 1 == kComposeKeys.size();
        int keys = static_cast<int>(row.size());
        int ky = top + static_cast<int>(r) * (keyH + gap);
        int x = 12, totalW = W - 24;
        for (int k = 0; k < keys; ++k) {
            int kw = special ? (k == 1 ? totalW * 3 / 10 : totalW * 7 / 40) - gap : (totalW - gap * (keys - 1)) / keys;
            SDL_Rect key{x, ky, kw, keyH};
            bool sel = static_cast<int>(r) == c.row && k == c.col;
            bool active = row[k] == "SHIFT" && c.shift;
            fillRect(key, sel ? SDL_Color{80, 110, 200, 255} : active ? SDL_Color{60, 60, 90, 255} : SDL_Color{36, 36, 48, 255});
            std::string label = row[k];
            if (label == "SHIFT") label = "\xE2\x87\xA7";
            else if (label == "SPACE") label = "Leer";
            else if (label == "ENTER") label = c.editingTitle ? "Weiter" : "\xE2\x8F\x8E Zeile";
            else if (label == "DEL") label = "\xE2\x8C\xAB";
            else if (label == "SEND") label = c.editingTitle ? "Weiter" : "Senden";
            else if (c.shift) label = upperKey(label);
            int size = special ? 15 : 18;
            float lw = text_->measure(label, size, FontStyle::Bold);
            text_->draw(label, key.x + (kw - lw) / 2, ky + (keyH - text_->lineHeight(size)) / 2, size, FontStyle::Bold, kText);
            x += kw + gap;
        }
    }
    drawHints("A Taste  B L\xC3\xB6schen  X Leer  Y Gro\xC3\x9F  L1/R1 Cursor  START Senden  SELECT Abbrechen");

    if (c.confirm || c.sending) {
        fillRect({0, 0, W, H}, {0, 0, 0, 170});
        SDL_Rect box{40, 90, W - 80, 290};
        fillRect(box, {30, 30, 40, 255});
        rectOutline(box, {90, 90, 120, 255});
        Source& src = *sources_[c.source].src;
        std::string q = c.sending ? "Sende \xE2\x80\xA6" : "Wirklich senden?";
        text_->draw(q, box.x + 16, box.y + 12, 20, FontStyle::Bold, kText);
        std::string who = std::string(platformName(src.platform())) + " \xC2\xB7 " + src.displayName();
        if (mastodonLike) who += " \xC2\xB7 " + std::string(kVisibilityNames[c.visibility]);
        text_->drawClipped(who, box.x + 16, box.y + 44, box.w - 32, 14, FontStyle::Regular, kDim);
        std::string preview = c.needsTitle ? c.title + "\n\n" + c.text : c.text;
        Layout pl = layoutPlain(*text_, preview, box.w - 32, 15, FontStyle::Regular, kText);
        SDL_Rect clip{box.x + 1, box.y + 70, box.w - 2, 170};
        SDL_RenderSetClipRect(renderer_, &clip);
        drawLayout(renderer_, *text_, pl, box.x + 16, box.y + 72, -1, box.y + 70, box.y + 240);
        SDL_RenderSetClipRect(renderer_, nullptr);
        if (!c.sending)
            text_->draw("A Senden    B Zur\xC3\xBC" "ck zum Text", box.x + 16, box.y + box.h - 30, 16, FontStyle::Bold, kAccent);
    }
}

// ================================================== profile, follows, notifications

void App::openOwnProfile() {
    auto m = std::make_unique<ActionMenu>();
    m->title = "Mein Profil";
    for (size_t i = 0; i < sources_.size(); ++i) {
        Source& s = *sources_[i].src;
        int si = static_cast<int>(i);
        m->items.push_back({std::string(platformName(s.platform())) + "  " + s.displayName(), [this, si] {
                                auto v = std::make_unique<ListView>();
                                v->kind = ViewKind::Profile;
                                v->title = "\xF0\x9F\x91\xA4 Mein Profil";
                                v->list.y = v->list.target = LIST_TOP;
                                Pager pg;
                                pg.source = si;
                                pg.fetch = [](Source& src, PageCursor& c) {
                                    std::string err;
                                    std::string ref = src.selfRef(err);
                                    if (ref.empty()) {
                                        FetchResult r;
                                        r.error = err;
                                        r.end = true;
                                        return r;
                                    }
                                    return src.profile(ref, c);
                                };
                                v->pagers.push_back(pg);
                                ListView* raw = pushView(std::move(v));
                                loadView(raw, false);
                            }});
    }
    if (m->items.empty()) return;
    if (m->items.size() == 1) {
        m->items[0].run();
        return;
    }
    actions_ = std::move(m);
}

void App::openNotifications() {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Notifications;
    v->title = "\xF0\x9F\x94\x94 Benachrichtigungen";
    v->list.y = v->list.target = LIST_TOP;
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (!sources_[i].src->canAct()) continue;
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [](Source& s, PageCursor& c) { return s.notifications(c); };
        v->pagers.push_back(pg);
    }
    if (v->pagers.empty()) {
        toast("Benachrichtigungen brauchen ein Login/Token");
        return;
    }
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openBookmarks() {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Bookmarks;
    v->title = "Gespeicherte Beitr\xC3\xA4ge";
    v->list.y = v->list.target = LIST_TOP;
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (!sources_[i].src->canAct()) continue;
        Pager pg;
        pg.source = static_cast<int>(i);
        pg.fetch = [](Source& s, PageCursor& c) { return s.bookmarks(c); };
        v->pagers.push_back(pg);
    }
    if (v->pagers.empty()) {
        toast("Daf\xC3\xBCr brauchst du ein angemeldetes Konto");
        return;
    }
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::openSubscriptions(int source) {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Follows;
    v->title = "Community w\xC3\xA4hlen";
    v->list.y = v->list.target = LIST_TOP;
    Pager pg;
    pg.source = source;
    pg.fetch = [](Source& s, PageCursor& c) { return s.communities(c); };
    v->pagers.push_back(pg);
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

// Reply with everyone who takes part (Mastodon needs the names in the text).
void App::replyTo(const PostPtr& p) {
    int si = sourceFor(*p);
    if (si < 0) return;
    std::string prefill;
    if (p->platform == Platform::Mastodon || p->platform == Platform::Pixelfed) {
        std::set<std::string> have;
        auto add = [&](const std::string& h) {
            if (!h.empty() && have.insert(h).second) prefill += h + " ";
        };
        if (!p->isSelf) add(p->author.handle);
        for (const auto& m : p->mentions) add(m.second);
    }
    openCompose(si, p, nullptr, prefill);
}

void App::runVote(const PostPtr& p, std::vector<int> choices) {
    int si = sourceFor(*p);
    if (si < 0 || choices.empty() || !p->poll) return;
    if (!busyActions_.insert("vote|" + p->key()).second) return;
    auto src = sources_[static_cast<size_t>(si)].src;
    Post copy = *p;
    PostPtr target = p;
    jobs_->api(si, [this, ep = epoch_, src, copy, target, choices]() mutable {
        std::string err = guardedText([&] { return src->votePoll(copy, choices); });
        auto result = std::make_shared<Post>(copy);
        jobs_->runOnMain([this, ep, err, result, target] {
            busyActions_.erase("vote|" + target->key());
            if (ep != epoch_) return;
            if (!err.empty()) {
                toast(err, 5000);
                return;
            }
            Post now = *target;
            now.poll = result->poll;
            applyState(now, target);
            pollPick_.erase(target->key());
            toast("\xE2\x9C\x93 Abgestimmt", 2000);
        });
    });
}

void App::removePost(const std::string& key) {
    auto gone = [&](const PostPtr& x) { return x && x->key() == key; };
    all_.erase(std::remove_if(all_.begin(), all_.end(), gone), all_.end());
    for (auto& pool : pools_) {
        auto& list = pool.second.all;
        list.erase(std::remove_if(list.begin(), list.end(), gone), list.end());
    }
    rebuildVisible();
    for (size_t vi = views_.size(); vi-- > 0;) {
        ListView& v = *views_[vi];
        if (v.kind == ViewKind::Thread && gone(v.post)) {
            views_.erase(views_.begin() + static_cast<long>(vi));
            continue;
        }
        v.all.erase(std::remove_if(v.all.begin(), v.all.end(), gone), v.all.end());
        CardList& l = v.list;
        for (size_t i = l.items.size(); i-- > 0;)
            if (gone(l.items[i])) {
                l.items.erase(l.items.begin() + static_cast<long>(i));
                l.modes.erase(l.modes.begin() + static_cast<long>(i));
                if (l.sel > static_cast<int>(i)) --l.sel;
            }
        l.sel = std::clamp(l.sel, 0, std::max(0, static_cast<int>(l.items.size()) - 1));
    }
    cardCache_.clear();
}

void App::runDelete(const PostPtr& p) {
    int si = sourceFor(*p);
    if (si < 0) return;
    if (!busyActions_.insert("delete|" + p->key()).second) return;
    auto src = sources_[static_cast<size_t>(si)].src;
    Post copy = *p;
    std::string key = p->key();
    jobs_->api(si, [this, ep = epoch_, src, copy, key] {
        std::string err = guardedText([&] { return src->remove(copy); });
        jobs_->runOnMain([this, ep, err, key] {
            busyActions_.erase("delete|" + key);
            if (ep != epoch_) return;
            if (!err.empty()) {
                toast("Nicht gel\xC3\xB6scht: " + err, 6000);
                return;
            }
            removePost(key);
            toast("Gel\xC3\xB6scht", 2000);
        });
    });
}

void App::openFollows(int source, const std::string& ref, bool followers, const std::string& title) {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Follows;
    v->title = (followers ? "Follower von " : "Folgt: ") + title;
    v->list.y = v->list.target = LIST_TOP;
    Pager pg;
    pg.source = source;
    pg.fetch = [ref, followers](Source& s, PageCursor& c) { return s.follows(ref, followers, c); };
    v->pagers.push_back(pg);
    ListView* raw = pushView(std::move(v));
    loadView(raw, false);
}

void App::tagFollowed(const Post& tag, bool on) {
    const int si = tag.source;
    const std::string name = "#" + tag.tagName;
    if (tag.platform != Platform::Bluesky) {
        toast(on ? "\xE2\x9C\x93 Du folgst " + name + ". Neue Beitr\xC3\xA4ge damit kommen ab jetzt in deinen Feed." : name + " entfolgt", on ? 4500 : 2000);
        return;
    }
    for (auto& pool : pools_) pool.second.complete = false; // load again when chosen
    if (on) {
        std::time_t since = 0;
        for (const PostPtr& p : all_)
            if (p->source == si) since = p->sortTime; // newest first
        if (ranged()) since = periodStart();
        else if (!since) since = std::time(nullptr) - 7 * 86400;
        loadLocalTags(static_cast<size_t>(si), since, 0);
        toast("\xE2\x9C\x93 Du folgst " + name + ". Bluesky selbst kennt das nicht, pocketfedi mischt die Beitr\xC3\xA4ge in deinen Feed.", 6000);
        return;
    }
    auto low = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto gone = [&](const PostPtr& p) { return p->source == si && !p->viaTag.empty() && low(p->viaTag) == low(tag.tagName); };
    all_.erase(std::remove_if(all_.begin(), all_.end(), gone), all_.end());
    for (auto& pool : pools_) {
        auto& list = pool.second.all;
        list.erase(std::remove_if(list.begin(), list.end(), gone), list.end());
    }
    rebuildVisible();
    toast(name + " entfolgt", 2000);
}

void App::runFollow(const PostPtr& account, bool on) {
    int si = sourceFor(*account);
    if (si < 0) return;
    auto src = sources_[si].src;
    if (!src->canAct()) {
        toast("Folgen braucht ein Login/Token mit Schreibrecht");
        return;
    }
    Post copy = *account;
    jobs_->api(si, [this, ep = epoch_, src, copy, account, on]() mutable {
        std::string err = guardedText([&] { return src->follow(copy, on); });
        auto result = std::make_shared<Post>(copy);
        jobs_->runOnMain([this, ep, err, result, account, on]() {
            if (ep != epoch_) return;
            if (!err.empty()) {
                toast(err, 5000);
                return;
            }
            std::string key = account->key();
            auto apply = [&](const PostPtr& x) {
                if (!x || x->key() != key) return;
                if (x->kind == ItemKind::Tag && x->source != account->source) return; // each account follows for itself
                x->iFollow = result->iFollow;
                x->followRef = result->followRef;
            };
            apply(account);
            for (const auto& v : views_)
                for (const PostPtr& x : v->list.items) apply(x);
            cardCache_.clear();
            bool community = account->kind == ItemKind::Community;
            if (account->kind == ItemKind::Tag) {
                tagFollowed(*account, on);
                return;
            }
            if (result->followRef == "requested") toast("Anfrage gesendet", 2000);
            else if (community) toast(on ? "\xE2\x9C\x93 Abonniert" : "Abo beendet", 2000);
            else toast(on ? "\xE2\x9C\x93 Du folgst jetzt" : "Entfolgt", 2000);
        });
    });
}
