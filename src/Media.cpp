// "Medien im Fediverse": checked accounts of newspapers and broadcasters,
// from the list of Martin Holland. It is loaded only when a button is
// pressed and stays on the device until then.
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "UiConst.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

using namespace ui;

namespace {
constexpr const char* kPage = "https://fingolas.eu/fediverse/overview.html";
constexpr int kLane = 1000;           // its own thread
constexpr size_t kFewest = 20;        // less than that: the page has changed
constexpr std::time_t kPause = 86400; // the list does not change faster than that
std::string low(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

// Following and opening profiles of other servers needs a Mastodon login.
int App::mediaSource() const {
    for (size_t i = 0; i < sources_.size(); ++i)
        if (sources_[i].src->platform() == Platform::Mastodon && sources_[i].src->canAct()) return static_cast<int>(i);
    return -1;
}

void App::readMedia() {
    if (mediaRead_) return;
    mediaRead_ = true;
    std::ifstream f(opt_.baseDir + "/media_list.json", std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    media_ = mediaListFromJson(ss.str(), mediaLoaded_);
}

void App::setMedia(std::vector<MediaEntry> list) {
    media_ = std::move(list);
    mediaLoaded_ = std::time(nullptr);
    mediaRead_ = true;
    const std::string path = opt_.baseDir + "/media_list.json";
    std::ofstream(path + ".tmp", std::ios::binary) << mediaListToJson(media_, mediaLoaded_);
    std::rename((path + ".tmp").c_str(), path.c_str());
}

void App::openMedia() {
    if (mediaSource() < 0) {
        toast("Daf\xC3\xBCr brauchst du ein Mastodon-Konto.");
        return;
    }
    readMedia();
    auto v = std::make_unique<ListView>();
    v->title = "Medien im Fediverse";
    v->loading = false;
    v->list.y = v->list.target = static_cast<float>(LIST_TOP);
    v->media = std::make_unique<MediaBox>();
    if (media_.empty()) {
        v->kind = ViewKind::Page;
        v->page = std::make_unique<Page>();
        v->page->build = [this](std::vector<Row>& rows) {
            auto text = [&](const std::string& t) {
                Row r;
                r.type = Row::Text;
                r.label = t;
                rows.push_back(r);
            };
            auto button = [&](const std::string& t, std::function<void()> fn) {
                Row r;
                r.type = Row::Button;
                r.label = t;
                r.tap = std::move(fn);
                rows.push_back(r);
            };
            text("Offizielle Accounts von Zeitungen, Sendern und Magazinen, denen du \xC3\xBC" "ber Mastodon folgen kannst.");
            text("Die Liste pflegt Martin Holland (heise) auf fingolas.eu. Sie wird einmal geladen und bleibt dann auf deinem Ger\xC3\xA4t. Neu geladen wird sie nur, wenn du selbst darauf tippst.");
            button(mediaLoading_ ? "L\xC3\xA4" "dt \xE2\x80\xA6" : "Liste laden", [this] { loadMedia(); });
            button("Accounts einf\xC3\xBCgen", [this] { pasteMedia(); });
        };
        pushView(std::move(v));
        return;
    }
    v->kind = ViewKind::Follows;
    // The language of the app, if the list has it.
    for (const MediaEntry& e : media_)
        if (languageName(e.language) == "Deutsch") v->media->language = "Deutsch";
    rebuildMedia(pushView(std::move(v)));
}

// The page that is open shows the new list.
void App::showMedia() {
    for (size_t i = 0; i < views_.size(); ++i) {
        if (!views_[i]->media) continue;
        if (i + 1 != views_.size()) { // something else is on top: fresh when opened again
            if (!views_[i]->page) rebuildMedia(views_[i].get());
            return;
        }
        views_.pop_back();
        openMedia();
        return;
    }
}

void App::loadMedia() {
    if (mediaLoading_) return;
    if (!media_.empty() && std::time(nullptr) - mediaLoaded_ < kPause && mediaLoaded_ <= std::time(nullptr)) {
        toast("Die Liste ist erst von heute. Um die Seite zu schonen, geht das einmal am Tag.", 4000);
        return;
    }
    if (mediaTried_ && nowMs_ - mediaTried_ < 60000) {
        toast("Bitte warte eine Minute bis zum n\xC3\xA4" "chsten Versuch.", 3000);
        return;
    }
    mediaTried_ = std::max<uint32_t>(1, nowMs_);
    mediaLoading_ = true;
    dirty_ = true;
    toast("Liste wird geladen \xE2\x80\xA6", 3000);
    const std::string page = user_.get("media", "list_url", kPage);
    jobs_->api(kLane, [this, page] {
        auto list = std::make_shared<std::vector<MediaEntry>>();
        auto error = std::make_shared<std::string>(guardedText([&]() -> std::string {
            auto load = [](const std::string& url, std::string& body) -> std::string {
                HttpRequest q;
                q.url = url;
                q.timeoutSec = 60;
                HttpResponse r = http::perform(q);
                if (r.status == 0) return r.error.empty() ? "keine Verbindung" : r.error;
                if (!r.ok()) return "HTTP " + std::to_string(r.status);
                body = std::move(r.body);
                return "";
            };
            std::string body;
            if (std::string e = load(page, body); !e.empty()) return e;
            *list = parseMediaList(body);
            if (list->size() >= kFewest) return "";
            // The page, then at most three files behind it.
            std::vector<std::string> urls = mediaDataUrls(body, page);
            std::string e;
            for (size_t i = 0; i < urls.size() && i < 3; ++i) {
                std::fprintf(stderr, "media list: %s\n", urls[i].c_str());
                e = load(urls[i], body);
                if (!e.empty()) continue;
                *list = parseMediaList(body);
                if (list->size() >= kFewest) return "";
                for (const std::string& u : mediaDataUrls(body, urls[i])) // a script that names the data file
                    if (std::find(urls.begin(), urls.end(), u) == urls.end()) urls.insert(urls.begin() + static_cast<long>(i) + 1, u);
            }
            return !e.empty() ? e : "Die Seite ist anders aufgebaut als erwartet";
        }));
        jobs_->runOnMain([this, list, error] {
            mediaLoading_ = false;
            dirty_ = true;
            if (!error->empty()) {
                std::fprintf(stderr, "media list: %s\n", error->c_str());
                toast("Liste nicht geladen: " + *error + (media_.empty() ? ". Du kannst die Accounts auch einf\xC3\xBCgen." : ". Die alte Liste bleibt."), 6000);
                return;
            }
            setMedia(std::move(*list));
            toast(std::to_string(media_.size()) + " Medien geladen", 2500);
            showMedia();
        });
    });
}

void App::pasteMedia() {
    form({{"title", "Accounts einf\xC3\xBCgen"},
          {"note", "Zum Beispiel aus der CSV-Datei von fingolas.eu: dort filtern, \xE2\x80\x9E" "CSV for importing\xE2\x80\x9C antippen, die Datei \xC3\xB6" "ffnen, alles kopieren und hier einf\xC3\xBCgen. Ersetzt die bisherige Liste."},
          {"button", "\xC3\x9C" "bernehmen"},
          {"fields", {{{"key", "list"}, {"label", "Accounts"}, {"hint", "@name@server, @name@server"}, {"type", "text"}, {"value", ""}}}}},
         [this](const std::map<std::string, std::string>& v) {
             std::vector<MediaEntry> list = parseMediaList(v.count("list") ? v.at("list") : "");
             if (list.empty()) {
                 toast("Darin habe ich keinen Account gefunden. Sie sehen so aus: @name@server", 4000);
                 return;
             }
             setMedia(std::move(list));
             toast(std::to_string(media_.size()) + (media_.size() == 1 ? " Account" : " Accounts") + " \xC3\xBC" "bernommen", 2500);
             showMedia();
         });
}

void App::searchMedia(ListView* v) {
    uint64_t serial = v->serial;
    form({{"title", "In der Liste suchen"},
          {"note", "Name oder Teil davon. Leer zeigt wieder alle."},
          {"button", "Suchen"},
          {"fields", {{{"key", "q"}, {"label", "Name"}, {"hint", "zum Beispiel Zeitung"}, {"type", "search"}, {"value", v->media->q}}}}},
         [this, v, serial](const std::map<std::string, std::string>& f) {
             if (!viewAlive(v, serial)) return;
             std::string q = f.count("q") ? f.at("q") : "";
             while (!q.empty() && q.back() == ' ') q.pop_back();
             v->media->q = q;
             v->list.sel = 0;
             rebuildMedia(v);
         });
}

void App::chooseMediaLanguage(ListView* v) {
    std::map<std::string, int> count;
    for (const MediaEntry& e : media_) ++count[languageName(e.language)];
    std::vector<std::pair<std::string, int>> langs(count.begin(), count.end());
    std::stable_sort(langs.begin(), langs.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    langs.insert(langs.begin(), {"*", static_cast<int>(media_.size())});
    auto m = std::make_unique<ActionMenu>();
    m->title = "Sprache";
    uint64_t serial = v->serial;
    for (const auto& [lang, n] : langs) {
        const bool on = lang == v->media->language;
        ActionItem it;
        it.label = (on ? "\xE2\x9C\x93 " : "") + std::string(lang == "*" ? "Alle Sprachen" : lang.empty() ? "Ohne Angabe" : lang) + " (" + std::to_string(n) + ")";
        it.run = [this, v, serial, lang = lang] {
            if (!viewAlive(v, serial)) return;
            v->media->language = lang;
            v->list.sel = 0;
            rebuildMedia(v);
        };
        if (on) m->sel = static_cast<int>(m->items.size());
        m->items.push_back(std::move(it));
    }
    actions_ = std::move(m);
}

void App::rebuildMedia(ListView* v) {
    const MediaBox& b = *v->media;
    const int si = mediaSource();
    std::time_t newest = 0;
    for (const MediaEntry& e : media_) newest = std::max(newest, e.last);
    std::vector<const MediaEntry*> show;
    const std::string q = low(b.q);
    for (const MediaEntry& e : media_)
        if ((b.language == "*" || languageName(e.language) == b.language) && (q.empty() || low(e.name + " " + e.handle).find(q) != std::string::npos)) show.push_back(&e);
    // The biggest first; who has not written for three months comes last.
    auto asleep = [&](const MediaEntry* e) { return newest > 0 && e->last < newest - 90 * 86400; };
    std::stable_sort(show.begin(), show.end(), [&](const MediaEntry* x, const MediaEntry* y) {
        if (asleep(x) != asleep(y)) return asleep(y);
        return x->followers > y->followers;
    });
    v->list.items.clear();
    v->list.modes.clear();
    auto add = [&](const PostPtr& p) {
        v->list.items.push_back(p);
        v->list.modes.push_back(CardMode::Feed);
    };
    auto head = [&](const std::string& id, const std::string& title) {
        auto h = std::make_shared<Post>();
        h->kind = ItemKind::Header;
        h->id = id;
        h->title = title;
        add(h);
    };
    head("header:media:list", std::to_string(media_.size()) + " Medien, Stand " + dateText(mediaLoaded_));
    head("header:media:language", "Sprache: " + (b.language == "*" ? std::string("alle") : b.language.empty() ? "ohne Angabe" : b.language));
    head("header:media:search", b.q.empty() ? std::to_string(show.size()) + (show.size() == 1 ? " Account" : " Accounts") : "\xE2\x80\x9E" + b.q + "\xE2\x80\x9C: " + std::to_string(show.size()));
    for (const MediaEntry* e : show) {
        PostPtr& p = mediaCards_[e->handle]; // kept: remembers whom you followed
        if (!p) p = std::make_shared<Post>();
        p->kind = ItemKind::Account;
        p->platform = Platform::Mastodon;
        p->source = si;
        p->listed = e->software.empty() ? "Fediverse" : e->software;
        p->id = p->author.id = p->author.handle = e->handle; // the server looks it up when needed
        p->author.displayName = e->name;
        p->followers = e->followers;
        p->lastActive = e->last;
        add(p);
    }
    cardCache_.clear();
    dirty_ = true;
}

// What a tap on one of the three rows on top does, and its label.
std::pair<std::string, std::function<void()>> App::mediaHeadAction(const std::string& id) {
    ListView* v = views_.empty() ? nullptr : views_.back().get();
    if (!v || !v->media) return {};
    if (id == "header:media:language") return {"\xC3\xA4ndern \xE2\x80\xBA", [this, v] { chooseMediaLanguage(v); }};
    if (id == "header:media:search") return {"suchen \xE2\x80\xBA", [this, v] { searchMedia(v); }};
    if (id != "header:media:list") return {};
    return {mediaLoading_ ? "l\xC3\xA4" "dt \xE2\x80\xA6" : "aktualisieren \xE2\x80\xBA", [this] {
                auto m = std::make_unique<ActionMenu>();
                m->title = "Medienliste von Martin Holland, fingolas.eu";
                m->items.push_back({"Neu von der Webseite laden", [this] { loadMedia(); }, true});
                m->items.push_back({"Accounts einf\xC3\xBCgen", [this] { pasteMedia(); }, true});
                m->items.push_back({"Abbrechen", nullptr, true});
                actions_ = std::move(m);
            }};
}
