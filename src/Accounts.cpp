// Accounts (login), menu, settings and status pages of the phone interface,
// and the messages from the operating system.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <random>

using namespace ui;
using nlohmann::json;

namespace {
constexpr int kLoginLane = 1000; // API thread for logins
const char* kRedirect = "pocketfedi://oauth";

const char* kindName(const std::string& kind) {
    if (kind == "mastodon") return "Mastodon";
    if (kind == "bluesky") return "Bluesky";
    if (kind == "lemmy") return "Lemmy";
    return "Pixelfed";
}
Platform kindPlatform(const std::string& kind) {
    if (kind == "bluesky") return Platform::Bluesky;
    if (kind == "lemmy") return Platform::Lemmy;
    if (kind == "pixelfed") return Platform::Pixelfed;
    return Platform::Mastodon;
}
std::string kindOf(const std::string& section) {
    for (const char* k : {"mastodon", "pixelfed", "bluesky", "lemmy"})
        if (section.compare(0, std::string(k).size(), k) == 0) return k;
    return "";
}
std::string trimmed(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
    return s;
}
std::string randomHex() {
    std::random_device rd;
    char b[36];
    std::snprintf(b, sizeof b, "%08x%08x%08x%08x", rd(), rd(), rd(), rd());
    return b;
}
std::string urlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out += s[i] == '+' ? ' ' : s[i];
    }
    return out;
}
std::string query(const std::string& uri, const std::string& key) {
    size_t q = uri.find('?');
    while (q != std::string::npos) {
        size_t e = uri.find('&', q + 1);
        std::string kv = uri.substr(q + 1, e == std::string::npos ? std::string::npos : e - q - 1);
        if (kv.compare(0, key.size() + 1, key + "=") == 0) return urlDecode(kv.substr(key.size() + 1));
        q = e;
    }
    return "";
}
Row section(const std::string& label) {
    Row r;
    r.type = Row::Section;
    r.label = label;
    return r;
}
Row text(const std::string& label, bool warn = false) {
    Row r;
    r.type = Row::Text;
    r.label = label;
    r.on = warn;
    return r;
}
Row item(Icon icon, const std::string& label, const std::string& sub, std::function<void()> tap, bool chevron = true) {
    Row r;
    r.icon = static_cast<int>(icon);
    r.label = label;
    r.sub = sub;
    r.tap = std::move(tap);
    r.chevron = chevron;
    return r;
}
} // namespace

// =============================================================== sources

void App::reloadSources() {
    ++epoch_;
    mediaCards_.clear();
    std::string keep = filterName();
    sources_.clear();
    warnings_.clear();
    views_.clear();
    viewer_.reset();
    actions_.reset();
    all_.clear();
    pools_.clear();
    deep_.clear();
    dicePools_.clear();
    diceRolling_ = false;
    ++gen_;
    livePages_ = 0;
    feed_ = CardList{};
    feed_.y = feed_.target = static_cast<float>(LIST_TOP);
    cardCache_.clear();
    busyActions_.clear();
    pollPick_.clear();
    pull_ = fling_ = 0;
    seenTime_ = 0;
    savedKey_.clear();
    restorePending_ = userMoved_ = false;
    initialPhase_ = true;
    opt_.configPath = opt_.demo ? opt_.fixturesDir + "/demo.ini" : opt_.userConfigPath;
    startSources();
    loadState();
    lastRefreshMs_ = 0;
    if (!sources_.empty()) refresh();
    dirty_ = true;
}

void App::setDemo(bool on) {
    opt_.demo = on;
    reloadSources();
    if (on) toast("Beispielbeitr\xC3\xA4ge \xC2\xB7 beenden \xC3\xBC" "ber Men\xC3\xBC", 5000);
}

void App::saveUserConfig() {
    std::string err;
    if (!user_.save(opt_.userConfigPath, "; pocketfedi - Konten und Einstellungen (enth\xC3\xA4lt Zugangsdaten, nicht weitergeben)", err)) toast(err, 6000);
}

// ================================================================= pages

void App::openPage(const std::string& title, std::function<void(std::vector<Row>&)> build) {
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Page;
    v->title = title;
    v->loading = false;
    v->page = std::make_unique<Page>();
    v->page->build = std::move(build);
    pushView(std::move(v));
    fling_ = 0;
}

void App::openMenuPage() {
    openPage("Men\xC3\xBC", [this](std::vector<Row>& rows) {
        if (opt_.demo) {
            rows.push_back(text("Du siehst Beispielbeitr\xC3\xA4ge. Es wird nichts gesendet.", true));
            Row r;
            r.type = Row::Button;
            r.label = "Beispiele beenden";
            r.on = true;
            r.tap = [this] { setDemo(false); };
            rows.push_back(r);
        }
        if (!sources_.empty()) {
            rows.push_back(section("MEINE KONTEN"));
            for (size_t i = 0; i < sources_.size(); ++i) {
                const SourceState& s = sources_[i];
                Row r = item(Icon::User, s.src->displayName(),
                             std::string(platformName(s.src->platform())) + (s.error.empty() ? "" : " \xC2\xB7 " + s.error),
                             [this, i] { openSelf(static_cast<int>(i)); });
                r.tint = platformColor(s.src->platform());
                rows.push_back(r);
            }
            rows.push_back(item(Icon::Bookmark, "Gespeicherte Beitr\xC3\xA4ge", "", [this] { openBookmarks(); }));
        }
        rows.push_back(section("APP"));
        if (!opt_.demo) rows.push_back(item(Icon::Users, "Konten verwalten", "Hinzuf\xC3\xBCgen, Feed ausw\xC3\xA4hlen, entfernen", [this] { openAccountsPage(); }));
        rows.push_back(item(Icon::Settings, "Einstellungen", "Schriftgr\xC3\xB6\xC3\x9F" "e, sensible Inhalte, Speicher", [this] { openSettingsPage(); }));
        rows.push_back(item(Icon::Info, "Verbindungsstatus", "", [this] { openStatusPage(); }));
        rows.push_back(item(Icon::Star, "\xC3\x9C" "ber pocketfedi", "Version " + opt_.version, [this] { openAboutPage(); }));
    });
    views_.back()->root = views_.size() == 1;
}

void App::openSelf(int si) {
    if (si < 0 || si >= static_cast<int>(sources_.size())) return;
    if (!sources_[static_cast<size_t>(si)].src->canAct()) {
        toast("Ohne Anmeldung gibt es kein eigenes Profil");
        return;
    }
    auto v = std::make_unique<ListView>();
    v->kind = ViewKind::Profile;
    v->title = "\xF0\x9F\x91\xA4 Mein Profil";
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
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
}

void App::openAccountsPage() {
    openPage("Konten", [this](std::vector<Row>& rows) {
        bool any = false;
        for (const std::string& sec : user_.sections()) {
            std::string kind = kindOf(sec);
            if (kind.empty()) continue;
            any = true;
            bool on = user_.getBool(sec, "enabled", true);
            std::string name = user_.get(sec, "name");
            if (name.empty()) name = user_.get(sec, "handle");
            if (name.empty()) name = user_.get(sec, "username") + "@" + user_.get(sec, "instance");
            Row r = item(Icon::User, name, std::string(kindName(kind)) + (on ? "" : " \xC2\xB7 ausgeblendet"), [this, sec] { openAccountPage(sec); });
            r.tint = on ? platformColor(kindPlatform(kind)) : kFaint;
            rows.push_back(r);
        }
        if (!any) rows.push_back(text("Noch keine Konten eingerichtet."));
        Row b;
        b.type = Row::Button;
        b.label = addingAccount_ ? "Anmeldung l\xC3\xA4uft \xE2\x80\xA6" : "Konto hinzuf\xC3\xBCgen";
        b.on = true;
        b.tap = [this] { openAddAccount(); };
        rows.push_back(b);
        rows.push_back(text("Zugangsdaten bleiben auf diesem Ger\xC3\xA4t und gehen nur an den jeweiligen Server. Du kannst auch mehrere Konten pro Netzwerk nutzen."));
    });
}

void App::openAccountPage(const std::string& sec) {
    openPage("Konto", [this, sec](std::vector<Row>& rows) {
        if (!user_.hasSection(sec)) return;
        const std::string kind = kindOf(sec);
        auto choose = [this, sec](const char* key, std::vector<std::pair<std::string, std::string>> options, const std::string& title) {
            auto m = std::make_unique<ActionMenu>();
            m->title = title;
            for (const auto& o : options) {
                std::string value = o.first, k = key;
                bool on = user_.get(sec, key, options[0].first) == o.first;
                m->items.push_back({(on ? "\xE2\x9C\x93  " : "     ") + o.second, [this, sec, k, value] {
                                        user_.set(sec, k, value);
                                        saveUserConfig();
                                        size_t depth = views_.size();
                                        reloadSources();
                                        (void)depth;
                                        openMenuPage();
                                        openAccountsPage();
                                        openAccountPage(sec);
                                    }, true});
            }
            actions_ = std::move(m);
        };
        auto option = [&](const char* label, const char* key, std::vector<std::pair<std::string, std::string>> options) {
            std::string cur = user_.get(sec, key, options[0].first), shown = cur;
            for (const auto& o : options)
                if (o.first == cur) shown = o.second;
            std::string title = label;
            rows.push_back(item(Icon::Settings, label, shown, [choose, key, options, title] { choose(key, options, title); }));
        };
        std::string name = user_.get(sec, "name");
        if (name.empty()) name = user_.get(sec, "handle");
        if (name.empty()) name = user_.get(sec, "username");
        rows.push_back(section(std::string(kindName(kind)) + " \xC2\xB7 " + name));
        Row t;
        t.type = Row::Toggle;
        t.icon = static_cast<int>(Icon::Home);
        t.label = "Im Feed anzeigen";
        t.on = user_.getBool(sec, "enabled", true);
        t.tap = [this, sec, on = t.on] {
            user_.set(sec, "enabled", on ? "false" : "true");
            saveUserConfig();
            reloadSources();
            openMenuPage();
            openAccountsPage();
            openAccountPage(sec);
        };
        rows.push_back(t);
        if (kind == "mastodon" || kind == "pixelfed")
            option("Feed", "timeline", {{"home", "Startseite (wem du folgst)"}, {"local", "Lokal (dieser Server)"}, {"public", "\xC3\x96" "ffentlich (alle Server)"}});
        if (kind == "bluesky") option("Feed", "feed", {{"timeline", "Following (wem du folgst)"}, {"discover", "Discover"}});
        if (kind == "lemmy") {
            option("Feed", "listing", {{"Subscribed", "Abonnierte Communities"}, {"Local", "Lokal (dieser Server)"}, {"All", "Alle"}});
            option("Sortierung", "sort", {{"New", "Neu"}, {"Active", "Aktiv"}, {"Hot", "Angesagt"}, {"TopDay", "Beste des Tages"}, {"TopWeek", "Beste der Woche"}});
        }
        rows.push_back(item(Icon::Refresh, "Neu anmelden", "Falls der Zugang nicht mehr funktioniert", [this, sec, kind] {
            if (kind == "bluesky") addBluesky(user_.get(sec, "handle"));
            else if (kind == "lemmy") addLemmy(user_.get(sec, "instance"), user_.get(sec, "username"));
            else addMastodon(kindPlatform(kind), user_.get(sec, "instance"));
        }));
        Row d = item(Icon::Trash, "Konto entfernen", "Nur aus dieser App, nicht beim Anbieter", [this, sec, name] {
            confirm(name + " aus pocketfedi entfernen?", "Entfernen", [this, sec] {
                user_.erase(sec);
                saveUserConfig();
                if (sessions_) sessions_->erase(sec);
                reloadSources();
                openMenuPage();
                openAccountsPage();
            });
        }, false);
        d.tint = kError;
        rows.push_back(d);
    });
}

void App::openSettingsPage() {
    openPage("Einstellungen", [this](std::vector<Row>& rows) {
        rows.push_back(section("ANZEIGE"));
        Row f;
        f.type = Row::Stepper;
        f.label = "Schriftgr\xC3\xB6\xC3\x9F" "e";
        f.value = std::to_string(savedFs_);
        f.minus = [this] { setFontSize(savedFs_ - 1); };
        f.plus = [this] { setFontSize(savedFs_ + 1); };
        rows.push_back(f);
        Row au;
        au.type = Row::Toggle;
        au.label = "Automatisch scrollen";
        au.sub = "Langsam von selbst. Ber\xC3\xBChren h\xC3\xA4lt kurz an, der Knopf unten rechts ganz.";
        au.on = autoScroll_;
        au.tap = [this] {
            autoScroll_ = !autoScroll_;
            autoPaused_ = false;
            autoHoldUntil_ = nowMs_ + 2500;
            saveSettings();
        };
        rows.push_back(au);
        if (autoScroll_) {
            Row sp;
            sp.type = Row::Stepper;
            sp.label = "Tempo beim Scrollen";
            sp.value = std::to_string(autoSpeed_);
            auto set = [this](int n) {
                autoSpeed_ = std::clamp(n, 1, 10);
                saveSettings();
            };
            sp.minus = [this, set] { set(autoSpeed_ - 1); };
            sp.plus = [this, set] { set(autoSpeed_ + 1); };
            rows.push_back(sp);
        }
        Row o = item(Icon::Sort, "Reihenfolge im Feed", orderLabel(), [this] { openOrderMenu(); });
        rows.push_back(o);
        Row s;
        s.type = Row::Toggle;
        s.label = "Sensible Bilder sofort zeigen";
        s.sub = "Sonst erst nach dem Antippen";
        s.on = showSensitive_;
        s.tap = [this] {
            showSensitive_ = !showSensitive_;
            cardCache_.clear();
            saveSettings();
        };
        rows.push_back(s);
        rows.push_back(section("SPEICHER"));
        rows.push_back(item(Icon::Trash, "Gespeicherte Bilder l\xC3\xB6schen", "Bilder werden bis 200 MB zwischengespeichert, damit sie nicht erneut laden", [this] {
            images_->clearDisk();
            toast("Zwischenspeicher geleert");
        }, false));
        if (!recent_.empty())
            rows.push_back(item(Icon::Search, "Suchverlauf l\xC3\xB6schen", "", [this] {
                recent_.clear();
                lastQuery_.clear();
                saveSettings();
                toast("Suchverlauf gel\xC3\xB6scht");
            }, false));
    });
}

void App::openStatusPage() {
    openPage("Verbindungsstatus", [this](std::vector<Row>& rows) {
        if (sources_.empty()) rows.push_back(text("Keine Konten aktiv."));
        for (size_t i = 0; i < sources_.size(); ++i) {
            const SourceState& s = sources_[i];
            std::string st = s.loading ? "l\xC3\xA4" "dt \xE2\x80\xA6" : s.error.empty() ? "in Ordnung" : s.error;
            st += "\n" + std::to_string(s.count) + " Beitr\xC3\xA4ge im Feed";
            if (s.lastOk) st += " \xC2\xB7 zuletzt geladen: " + timeAgo(s.lastOk);
            Row r = item(s.error.empty() ? Icon::Check : Icon::Info, std::string(platformName(s.src->platform())) + " \xC2\xB7 " + s.src->displayName(), st,
                         nullptr, false);
            r.tint = s.error.empty() ? platformColor(s.src->platform()) : kError;
            rows.push_back(r);
        }
        if (std::string note = coverageNote(); !note.empty()) rows.push_back(text(note));
        Row b;
        b.type = Row::Button;
        b.label = "Neu laden";
        b.on = true;
        b.tap = [this] { refresh(); };
        rows.push_back(b);
        char buf[240];
        std::snprintf(buf, sizeof buf, "Anfragen an die Server seit dem Start: %d\nGeladen: %.1f MB\nUhr des Ger\xC3\xA4ts weicht %ld s ab",
                      http::apiRequests.load(), http::bytesLoaded / 1048576.0, http::clockOffset());
        rows.push_back(text(buf));
    });
}

void App::openAboutPage() {
    openPage("\xC3\x9C" "ber pocketfedi", [this](std::vector<Row>& rows) {
        rows.push_back(text("pocketfedi " + opt_.version + "\nMastodon, Bluesky, Lemmy und Pixelfed in einem Feed, f\xC3\xBCr Android und Handhelds."));
        rows.push_back(item(Icon::Globe, "Projektseite und Updates", "github.com/Mr3Sepz/pocketfedi",
                            [] { platform::openUrl("https://github.com/Mr3Sepz/pocketfedi/releases"); }));
        rows.push_back(text("Freie Software unter der GNU GPL 3. Enth\xC3\xA4lt SDL, libcurl, mbedTLS, libwebp, nlohmann/json, stb sowie die Schriften Inter, "
                            "DejaVu, WenQuanYi Zen Hei und Noto Color Emoji. Die Lizenztexte stehen in NOTICE.md auf der Projektseite."));
    });
}

// ================================================================ logins

void App::form(json spec, std::function<void(const std::map<std::string, std::string>&)> done) {
    std::string id = "f" + std::to_string(++formCount_);
    spec["do"] = "form";
    spec["id"] = id;
    forms_.clear();
    forms_[id] = std::move(done);
    platform::call(spec);
}

void App::openAddAccount() {
    auto m = std::make_unique<ActionMenu>();
    m->title = "Welches Netzwerk?";
    m->items.push_back({"Mastodon", [this] { addMastodon(Platform::Mastodon, ""); }, true});
    m->items.push_back({"Bluesky", [this] { addBluesky(""); }, true});
    m->items.push_back({"Lemmy", [this] { addLemmy("", ""); }, true});
    m->items.push_back({"Pixelfed", [this] { addMastodon(Platform::Pixelfed, ""); }, true});
    actions_ = std::move(m);
}

void App::addMastodon(Platform kind, const std::string& instance) {
    const bool pixelfed = kind == Platform::Pixelfed;
    const std::string name = platformName(kind);
    form({{"title", "Mit " + name + " anmelden"},
          {"note", "Gib deinen Server ein. Danach \xC3\xB6" "ffnet sich dort die Anmeldeseite im Browser. pocketfedi sieht dein Passwort nicht."},
          {"button", "Weiter zur Anmeldung"},
          {"fields", {{{"key", "instance"}, {"label", "Server"}, {"type", "url"}, {"value", instance}, {"hint", pixelfed ? "z. B. pixelfed.social" : "z. B. mastodon.social"}},
                      {{"key", "token"}, {"label", "Zugriffstoken (optional, statt Browser)"}, {"type", "password"}, {"value", ""}}}}},
         [this, pixelfed](const std::map<std::string, std::string>& v) {
             std::string base = cleanInstance(v.count("instance") ? v.at("instance") : "");
             std::string token = trimmed(v.count("token") ? v.at("token") : "");
             if (base.empty()) {
                 toast("Bitte einen Server angeben, zum Beispiel mastodon.social", 5000);
                 return;
             }
             std::string kindStr = pixelfed ? "pixelfed" : "mastodon";
             if (!token.empty()) {
                 verifyAccount(kindStr, {{"instance", base}, {"token", token}});
                 return;
             }
             addingAccount_ = true;
             toast("Verbinde mit " + base.substr(base.find("://") + 3) + " \xE2\x80\xA6", 8000);
             jobs_->api(kLoginLane, [this, base, pixelfed, kindStr] {
                 auto app = std::make_shared<OAuthApp>();
                 app->pixelfed = pixelfed;
                 std::string err = guardedText([&] { return oauthRegister(base, kRedirect, *app); });
                 jobs_->runOnMain([this, app, err, kindStr] {
                     addingAccount_ = false;
                     if (!err.empty()) {
                         toast("Server antwortet nicht wie erwartet: " + err, 7000);
                         return;
                     }
                     // Remembered on disk: Android may end the app while the
                     // browser is in front.
                     Config p;
                     std::string state = randomHex(), ignored;
                     p.set("oauth", "kind", kindStr);
                     p.set("oauth", "base", app->base);
                     p.set("oauth", "id", app->clientId);
                     p.set("oauth", "secret", app->clientSecret);
                     p.set("oauth", "state", state);
                     p.save(opt_.baseDir + "/oauth.ini", "; laufende Anmeldung", ignored);
                     toast("Weiter im Browser \xE2\x80\xA6");
                     platform::openUrl(oauthAuthorizeUrl(*app, state));
                 });
             });
         });
}

void App::oauthReturn(const std::string& uri) {
    Config p;
    std::string err;
    std::string path = opt_.baseDir + "/oauth.ini";
    if (!p.load(path, err) || p.get("oauth", "state").empty()) return;
    if (query(uri, "state") != p.get("oauth", "state")) {
        toast("Diese Anmeldung passt nicht zur letzten Anfrage. Bitte neu starten.", 6000);
        return;
    }
    std::remove(path.c_str());
    std::string code = query(uri, "code");
    if (code.empty()) {
        toast("Anmeldung abgebrochen", 4000);
        return;
    }
    auto app = std::make_shared<OAuthApp>();
    app->base = p.get("oauth", "base");
    app->clientId = p.get("oauth", "id");
    app->clientSecret = p.get("oauth", "secret");
    app->redirect = kRedirect;
    std::string kind = p.get("oauth", "kind");
    app->pixelfed = kind == "pixelfed";
    addingAccount_ = true;
    toast("Anmeldung wird abgeschlossen \xE2\x80\xA6", 8000);
    jobs_->api(kLoginLane, [this, app, code, kind] {
        auto token = std::make_shared<std::string>();
        std::string err = guardedText([&] { return oauthToken(*app, code, *token); });
        jobs_->runOnMain([this, app, token, err, kind] {
            addingAccount_ = false;
            if (!err.empty()) {
                toast("Anmeldung fehlgeschlagen: " + err, 7000);
                return;
            }
            verifyAccount(kind, {{"instance", app->base}, {"token", *token}});
        });
    });
}

void App::addBluesky(const std::string& handle) {
    form({{"title", "Mit Bluesky anmelden"},
          {"note", "Nimm ein App-Passwort, nicht dein normales Passwort. Du erstellst es bei Bluesky unter Einstellungen \xE2\x86\x92 Datenschutz und Sicherheit \xE2\x86\x92 App-Passw\xC3\xB6rter."},
          {"button", "Anmelden"},
          {"links", {{{"label", "App-Passwort erstellen"}, {"url", "https://bsky.app/settings/app-passwords"}}}},
          {"fields", {{{"key", "handle"}, {"label", "Handle"}, {"type", "url"}, {"value", handle}, {"hint", "name.bsky.social"}},
                      {{"key", "app_password"}, {"label", "App-Passwort"}, {"type", "password"}, {"value", ""}, {"hint", "xxxx-xxxx-xxxx-xxxx"}},
                      {{"key", "service"}, {"label", "Server (nur bei eigenem Server \xC3\xA4ndern)"}, {"type", "url"}, {"value", "bsky.social"}}}}},
         [this](const std::map<std::string, std::string>& v) {
             auto get = [&](const char* k) { return trimmed(v.count(k) ? v.at(k) : ""); };
             std::string h = get("handle");
             while (!h.empty() && h[0] == '@') h.erase(0, 1);
             if (!h.empty() && h.find('.') == std::string::npos && h.find('@') == std::string::npos) h += ".bsky.social";
             std::string service = cleanInstance(get("service"));
             if (service.empty()) service = "https://bsky.social";
             if (h.empty() || get("app_password").empty()) {
                 toast("Bitte Handle und App-Passwort eingeben", 5000);
                 return;
             }
             verifyAccount("bluesky", {{"handle", h}, {"app_password", get("app_password")}, {"service", service}});
         });
}

void App::addLemmy(const std::string& instance, const std::string& user) {
    form({{"title", "Mit Lemmy anmelden"},
          {"note", "Server und Zugangsdaten deines Lemmy-Kontos. Den Zwei-Faktor-Code brauchst du nur, wenn du ihn bei Lemmy eingeschaltet hast."},
          {"button", "Anmelden"},
          {"fields", {{{"key", "instance"}, {"label", "Server"}, {"type", "url"}, {"value", instance}, {"hint", "z. B. feddit.org"}},
                      {{"key", "username"}, {"label", "Benutzername oder E-Mail"}, {"type", "url"}, {"value", user}},
                      {{"key", "password"}, {"label", "Passwort"}, {"type", "password"}, {"value", ""}},
                      {{"key", "totp"}, {"label", "Zwei-Faktor-Code (optional)"}, {"type", "number"}, {"value", ""}}}}},
         [this](const std::map<std::string, std::string>& v) {
             auto get = [&](const char* k) { return v.count(k) ? v.at(k) : std::string(); };
             std::string base = cleanInstance(get("instance")), u = trimmed(get("username"));
             while (!u.empty() && u[0] == '@') u.erase(0, 1);
             // "me@feddit.org" with the server's own name is the user name.
             std::string host = base.substr(base.find("://") == std::string::npos ? 0 : base.find("://") + 3);
             if (u.size() > host.size() + 1 && !host.empty() && u.compare(u.size() - host.size() - 1, std::string::npos, "@" + host) == 0)
                 u = u.substr(0, u.size() - host.size() - 1);
             if (base.empty() || u.empty() || get("password").empty()) {
                 toast("Bitte Server, Benutzername und Passwort eingeben", 5000);
                 return;
             }
             verifyAccount("lemmy", {{"instance", base}, {"username", u}, {"password", get("password")}, {"totp", trimmed(get("totp"))}});
         });
}

// Logs in with the new data; the account is only saved if that works.
void App::verifyAccount(const std::string& kind, std::map<std::string, std::string> values) {
    if (opt_.demo) return;
    // Same account again (new login)? Then its section is kept.
    std::string sec;
    int n = 1;
    for (const std::string& s : user_.sections()) {
        if (kindOf(s) != kind) continue;
        ++n;
        bool same = kind == "bluesky" ? user_.get(s, "handle") == values["handle"]
                    : kind == "lemmy" ? user_.get(s, "instance") == values["instance"] && user_.get(s, "username") == values["username"]
                                      : false; // Mastodon: compared below, when the name is known
        if (same) sec = s;
    }
    if (sec.empty()) {
        sec = kind;
        for (int k = 2; user_.hasSection(sec); ++k) sec = kind + " " + std::to_string(k);
    }
    (void)n;
    addingAccount_ = true;
    toast("Melde an \xE2\x80\xA6", 15000);
    auto store = sessions_;
    jobs_->api(kLoginLane, [this, kind, values, sec, store]() mutable {
        Config c;
        for (const auto& v : values) c.set(sec, v.first, v.second);
        std::vector<std::string> warnings;
        // A fresh session under a temporary name, so that a failed attempt
        // does not disturb the existing one.
        std::string tmp = kind + " neu";
        Config t;
        for (const auto& v : values) t.set(tmp, v.first, v.second);
        store->erase(tmp);
        auto list = createSources(t, warnings, store);
        std::string err = list.empty() ? "Angaben unvollst\xC3\xA4ndig" : "", name;
        if (err.empty()) {
            std::string e2 = guardedText([&] {
                std::string e;
                std::string ref = list[0]->selfRef(e);
                return ref.empty() ? (e.empty() ? std::string("keine Antwort") : e) : std::string();
            });
            err = e2;
            name = list[0]->accountName();
        }
        auto session = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
        for (const char* k : {"self_id", "access", "refresh", "did", "pds", "user", "jwt"})
            if (!store->get(tmp, k).empty()) session->push_back({k, store->get(tmp, k)});
        store->erase(tmp);
        jobs_->runOnMain([this, kind, values, sec, err, name, session]() mutable {
            addingAccount_ = false;
            dirty_ = true;
            if (!err.empty()) {
                toast(err.compare(0, 9, "Anmeldung") == 0 ? err : "Anmeldung: " + err, 8000);
                return;
            }
            std::string target = sec;
            if (!name.empty()) values["name"] = name;
            if (kind == "mastodon" || kind == "pixelfed")
                for (const std::string& s : user_.sections())
                    if (kindOf(s) == kind && user_.get(s, "instance") == values["instance"] && !name.empty() && user_.get(s, "name") == name) target = s;
            // The one-time code is not kept; the session is.
            values.erase("totp");
            sessions_->erase(target);
            sessions_->put(target, *session);
            for (const auto& v : values) user_.set(target, v.first, v.second);
            user_.set(target, "enabled", "true");
            saveUserConfig();
            reloadSources();
            toast("\xE2\x9C\x93 Angemeldet: " + (name.empty() ? std::string(kindName(kind)) : name), 4000);
        });
    });
}

// ================================================== messages from the system

void App::pollPlatform() {
    json ev;
    while (platform::poll(ev)) {
        dirty_ = true;
        if (!ev.is_object()) continue;
        std::string what = ev.value("ev", "");
        if (what == "insets") {
            SAFE_TOP = ev.value("top", 0);
            SAFE_BOTTOM = ev.value("bottom", 0);
            relayout();
        } else if (what == "form") {
            auto it = forms_.find(ev.value("id", ""));
            if (it == forms_.end()) continue;
            auto fn = it->second;
            forms_.erase(it);
            if (!ev.value("ok", false)) continue;
            std::map<std::string, std::string> values;
            if (ev.contains("values") && ev["values"].is_object())
                for (auto& kv : ev["values"].items())
                    if (kv.value().is_string()) values[kv.key()] = kv.value().get<std::string>();
            fn(values);
        } else if (what == "compose") {
            auto it = pendingPosts_.find(ev.value("key", ""));
            if (it == pendingPosts_.end() || it->second.epoch != epoch_) {
                toast("Nicht gesendet - bitte noch einmal \xC3\xB6" "ffnen, der Entwurf ist gespeichert", 6000);
                continue;
            }
            Compose req = it->second.req;
            const json v = ev.contains("values") && ev["values"].is_object() ? ev["values"] : json::object();
            req.text = v.value("text", "");
            req.title = v.value("title", "");
            req.contentWarning = v.value("cw", "");
            req.visibility = v.value("visibility", req.visibility);
            req.sensitive = v.value("sensitive", "") == "1";
            if (ev.contains("media") && ev["media"].is_array())
                for (const json& m : ev["media"]) {
                    Attachment a;
                    a.path = m.value("path", "");
                    a.alt = m.value("alt", "");
                    a.width = m.value("w", 0);
                    a.height = m.value("h", 0);
                    if (!a.path.empty()) req.media.push_back(a);
                }
            publish(std::move(req), it->second.source, it->first);
        } else if (what == "oauth") {
            oauthReturn(ev.value("uri", ""));
        } else if (what == "toast") {
            toast(ev.value("text", ""), 4000);
        } else if (what == "resume") {
            // Back after a while: look for new posts (the position stays).
            if (!sources_.empty() && views_.empty() && lastRefreshMs_ != 0 && nowMs_ - lastRefreshMs_ > 10 * 60 * 1000) refresh();
        }
    }
}
