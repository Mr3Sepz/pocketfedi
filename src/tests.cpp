// Self-tests for the text parsers and the JSON mapping (no SDL needed).
// Run: pocketfedi --test
#include "Http.h"
#include "Images.h"
#include "ImageUtil.h"
#include "MediaList.h"
#include "Model.h"
#include "RichTextParse.h"
#include "Sources.h"
#include "Config.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <utime.h>
#include <fstream>
#include <sstream>

namespace {
int g_fail = 0, g_ok = 0;

void check(bool cond, const std::string& name, const std::string& detail = "") {
    if (cond) {
        ++g_ok;
    } else {
        ++g_fail;
        std::printf("FAIL %s%s%s\n", name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
    }
}

void eq(const std::string& got, const std::string& want, const std::string& name) {
    check(got == want, name, "\n  got:  [" + got + "]\n  want: [" + want + "]");
}

bool hasSpan(const RichText& rt, const std::string& text, uint8_t style) {
    for (const Block& b : rt.blocks)
        for (const Span& s : b.spans)
            if (s.text == text && (s.style & style) == style) return true;
    return false;
}

std::string readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
} // namespace

int runTests(const std::string& fixtures) {
    // --- HTML (Mastodon)
    {
        RichText rt = parseHtml("<p>Hallo <strong>Welt</strong> &amp; mehr</p><p>Zweiter<br>Absatz</p>");
        eq(rt.plain(), "Hallo Welt & mehr\nZweiter\nAbsatz", "html paragraphs/br/entities");
        check(hasSpan(rt, "Welt", StyleBold), "html bold");
    }
    {
        RichText rt = parseHtml(
            "<p><a href=\"https://x.org/abc-def\"><span class=\"invisible\">https://</span>"
            "<span class=\"ellipsis\">x.org/ab</span><span class=\"invisible\">c-def</span></a></p>");
        eq(rt.plain(), "x.org/ab\xE2\x80\xA6", "html mastodon link shortening");
    }
    {
        RichText rt = parseHtml("<p><span class=\"h-card\"><a href=\"u\" class=\"u-url mention\">@<span>ben</span></a></span> hi "
                                "<a href=\"t\" class=\"mention hashtag\">#<span>tag</span></a></p>");
        check(hasSpan(rt, "@ben", StyleMention), "html mention", rt.plain());
        check(hasSpan(rt, "#tag", StyleTag), "html hashtag", rt.plain());
        rt = parseHtml("<p><a href=\"https://misskey.io/tags/%E7%8C%AB\" rel=\"nofollow\">#\xE7\x8C\xAB</a> <a href=\"https://x.org/tags/a\">Seite</a> <a href=\"https://x.org/a\">#1</a></p>");
        check(hasSpan(rt, "#\xE7\x8C\xAB", StyleTag) && hasSpan(rt, "Seite", StyleLink) && hasSpan(rt, "#1", StyleLink), "html hashtag without class", rt.plain());
        check(hashtagOfUrl("https://mastodon.social/tags/%E7%8C%AB") == "\xE7\x8C\xAB" && hashtagOfUrl("https://pixelfed.social/discover/tags/K%C3%B6ln?src=hash") == "K\xC3\xB6ln" && hashtagOfUrl("https://a.b/search?tag=x%") == "x%" &&
                  hashtagOfUrl("https://a.b/c").empty() && hashtagOfUrl("").empty(), "hashtag in an address");
        check(plainSigns("\xE3\x80\x80\xEF\xBC\x83\xE7\x8C\xAB") == " #\xE7\x8C\xAB" && plainSigns("a#b") == "a#b" && plainSigns("").empty() && hashSign("", 3) == 0, "wide signs");
    }
    {
        RichText rt = parseHtml("<ul><li>eins</li><li>zwei</li></ul><blockquote><p>zitat</p></blockquote>");
        eq(rt.plain(), "* \xE2\x80\xA2 eins\n* \xE2\x80\xA2 zwei\n> zitat", "html list + quote");
    }
    {
        RichText rt = parseHtml("<pre><code>a  b\n  c</code></pre>");
        check(rt.blocks.size() == 1 && rt.blocks[0].kind == BlockKind::Code, "html pre block");
        eq(rt.plain(), "a  b\n  c", "html pre keeps whitespace");
    }
    eq(decodeEntities("&#x1F600; &#39;x&#39; &uuml;"), "\xF0\x9F\x98\x80 'x' \xC3\xBC", "entities numeric/named");

    // --- Markdown (Lemmy)
    {
        RichText rt = parseMarkdown("**fett** und *kursiv* und `code` und ~~weg~~");
        check(hasSpan(rt, "fett", StyleBold), "md bold", rt.plain());
        check(hasSpan(rt, "kursiv", StyleItalic), "md italic");
        check(hasSpan(rt, "code", StyleCode), "md code");
        check(hasSpan(rt, "weg", StyleStrike), "md strike");
        eq(rt.plain(), "fett und kursiv und code und weg", "md inline plain");
    }
    {
        RichText rt = parseMarkdown("snake_case_name bleibt");
        eq(rt.plain(), "snake_case_name bleibt", "md underscores in words");
    }
    {
        RichText rt = parseMarkdown("Zeile eins\nZeile zwei\n\nNeuer Absatz");
        eq(rt.plain(), "Zeile eins Zeile zwei\nNeuer Absatz", "md soft breaks");
    }
    {
        RichText rt = parseMarkdown("# Titel\n\n- a\n- b\n\n> zitat\n> weiter\n\n1. x");
        eq(rt.plain(), "# Titel\n* \xE2\x80\xA2 a\n* \xE2\x80\xA2 b\n> zitat weiter\n* 1. x", "md blocks");
    }
    {
        std::vector<Media> imgs;
        RichText rt = parseMarkdown("Bild: ![Katze](https://i.org/k.png \"t\") [Link *x*](https://l.org) https://bare.org/a.", &imgs);
        check(imgs.size() == 1 && imgs[0].fullUrl == "https://i.org/k.png" && imgs[0].alt == "Katze", "md image");
        check(hasSpan(rt, "Link ", StyleLink), "md link label", rt.plain());
        check(hasSpan(rt, "x", StyleLink | StyleItalic), "md link with emphasis");
        check(hasSpan(rt, "bare.org/a", StyleLink), "md bare url", rt.plain());
    }
    {
        RichText rt = parseMarkdown("```\nint x;\n  y();\n```");
        check(rt.blocks.size() == 1 && rt.blocks[0].kind == BlockKind::Code, "md fence");
        eq(rt.plain(), "int x;\n  y();", "md fence content");
    }
    {
        RichText rt = parseMarkdown("::: spoiler Geheim\nInhalt\n:::\nDanach");
        check(rt.blocks.size() == 3 && rt.blocks[1].kind == BlockKind::Spoiler, "md spoiler", rt.plain());
    }
    {
        RichText rt = parseMarkdown("Hi @user@lemmy.world und !memes@lemmy.ml.");
        check(hasSpan(rt, "@user@lemmy.world", StyleMention), "md lemmy user", rt.plain());
        check(hasSpan(rt, "!memes@lemmy.ml", StyleTag), "md lemmy community", rt.plain());
    }

    // --- Bluesky facets (byte offsets with multi-byte characters before them)
    {
        std::string text = "\xC3\xA4\xC3\xB6 @tom.x #tag ende";
        nlohmann::json facets = nlohmann::json::parse(R"([
          {"index":{"byteStart":5,"byteEnd":11},"features":[{"$type":"app.bsky.richtext.facet#mention","did":"d"}]},
          {"index":{"byteStart":12,"byteEnd":16},"features":[{"$type":"app.bsky.richtext.facet#tag","tag":"tag"}]}])");
        RichText rt = parseFacets(text, facets);
        check(hasSpan(rt, "@tom.x", StyleMention), "facet mention", rt.plain());
        check(hasSpan(rt, "#tag", StyleTag), "facet tag");
        eq(rt.plain(), text, "facet text intact");
        RichText broken = parseFacets("abc", nlohmann::json::parse(R"([{"index":{"byteStart":2,"byteEnd":99},"features":[]}])"));
        eq(broken.plain(), "abc", "facet out of range ignored");
        RichText paras = parseFacets("eins\n\nzwei\ndrei", nlohmann::json());
        eq(paras.plain(), "eins\nzwei\ndrei", "facet paragraphs");
        check(paras.blocks.size() == 2, "facet paragraph blocks");
    }

    // --- time
    check(parseIsoTime("1970-01-02T00:00:00Z") == 86400, "iso utc");
    check(parseIsoTime("2024-03-01T12:00:00.123456+02:00") == parseIsoTime("2024-03-01T10:00:00Z"), "iso offset");
    check(parseIsoTime("2024-03-01T10:00:00.5") == parseIsoTime("2024-03-01T10:00:00Z"), "iso no zone = utc");

    // --- Mastodon mapping incl. boost
    {
        std::string home = readFile(fixtures + "/mastodon/api/v1/timelines/home.json");
        nlohmann::json j = nlohmann::json::parse(home, nullptr, false);
        check(j.is_array() && !j.empty(), "fixture mastodon home");
        int boosts = 0, media = 0;
        for (auto& s : j) {
            PostPtr p = mastodonStatus(s.dump(), Platform::Mastodon);
            check(p != nullptr, "mastodon status parsed");
            if (!p) continue;
            if (!p->boostedBy.empty()) ++boosts;
            media += static_cast<int>(p->media.size());
            check(!p->author.handle.empty() && p->createdAt > 0, "mastodon author/time " + p->id);
        }
        check(boosts == 1, "mastodon boost detected");
        check(media >= 6, "mastodon media count");
    }

    // --- image decoding
    for (const char* name : {"meme1.jpg", "comic_tall.png", "bounce.gif", "sticker.png", "meme_webp.webp"}) {
        std::string bytes = readFile(fixtures + "/img/" + name);
        DecodedImage img = decodeImage(bytes, 608, 4096, 24u << 20);
#ifndef POCKETFEDI_WEBP
        if (std::string(name).find("webp") != std::string::npos) continue;
#endif
        check(img.ok(), std::string("decode ") + name, img.error);
        if (std::string(name) == "bounce.gif") check(img.frames.size() > 10, "gif animated");
        if (std::string(name) == "comic_tall.png") check(img.frames[0].w == 608 || img.frames[0].h == 4096, "tall fit");
    }
    {
        Rgba src;
        src.w = src.h = 4;
        src.px.assign(64, 255);
        Rgba d = resize(src, 2, 2);
        check(d.w == 2 && d.px[0] == 255 && d.px[3] == 255, "resize box");
    }

    // --- image disk cache
    {
        std::string dir = "/tmp/pocketfedi-cachetest";
        std::string cmd = "rm -rf " + dir + " && mkdir -p " + dir;
        if (std::system(cmd.c_str()) == 0) {
            std::string a = diskcache::pathFor(dir, "https://x/a.png"), b = diskcache::pathFor(dir, "https://x/b.png");
            check(a != b && a == diskcache::pathFor(dir, "https://x/a.png"), "cache path stable");
            diskcache::write(a, std::string(3000, 'a'));
            diskcache::write(b, std::string(3000, 'b'));
            // make a older than b
            struct utimbuf old {1577836800, 1577836800}; // 2020-01-01
            check(utime(a.c_str(), &old) == 0, "cache touch");
            std::string got;
            check(diskcache::read(b, got) && got.size() == 3000 && got[0] == 'b', "cache read");
            size_t total = 0;
            int files = 0;
            diskcache::trim(dir, 4000, &total, &files);
            std::string tmp;
            check(files == 2 && total == 3000, "cache trim keeps newest", std::to_string(total));
            check(!diskcache::read(a, tmp) && diskcache::read(b, tmp), "cache trim removed oldest");
            std::system(("rm -rf " + dir).c_str());
        }
    }
    // --- several accounts per platform
    {
        Config c;
        std::string err;
        std::ofstream("/tmp/pocketfedi-multi.ini") << "[mastodon]\ninstance=https://a.social\ntoken=x\n"
                                                      "[Mastodon 2]\nname=Zweit\ninstance=https://b.social\n"
                                                      "[mastodonfoo]\ninstance=https://c\n[lemmy:alt]\nenabled=false\n";
        c.load("/tmp/pocketfedi-multi.ini", err);
        std::vector<std::string> warn;
        auto srcs = createSources(c, warn);
        check(srcs.size() == 2, "multi accounts: two mastodon sources", std::to_string(srcs.size()));
        if (srcs.size() == 2) check(srcs[1]->name == "Zweit" && srcs[1]->section == "mastodon 2", "multi account name");
    }

    // --- accounts
    eq(cleanInstance(" https://Mastodon.Social/@me "), "https://mastodon.social", "instance from a profile link");
    eq(cleanInstance("@me@feddit.org"), "https://feddit.org", "instance from a handle");
    eq(cleanInstance("http://10.0.2.2:8123"), "http://10.0.2.2:8123", "instance with port");
    eq(cleanInstance("quatsch"), "", "no instance");
    {
        std::string path = "/tmp/pocketfedi-test.ini", err;
        Config c;
        c.set("mastodon", "token", "a=b;c#d ");
        c.set("lemmy", "password", "\"quoted\" pass");
        c.set("lemmy", "name", "x\n[evil]\nk=v");
        check(c.save(path, "; test", err), "config save", err);
        Config d;
        d.load(path, err);
        eq(d.get("mastodon", "token"), "a=b;c#d ", "config keeps special characters and spaces");
        eq(d.get("lemmy", "password"), "\"quoted\" pass", "config keeps quotes");
        check(!d.hasSection("evil") && d.sections().size() == 2, "config: no injected sections");
        std::remove(path.c_str());
    }
    {
        PostPtr p = mastodonStatus("{\"id\":\"1\",\"content\":\"<p>Hi :cat: da <a href='https://x/@ben' class='u-url mention'>@ben</a></p>\",\"visibility\":\"private\","
                                   "\"account\":{\"id\":\"9\",\"acct\":\"a\",\"display_name\":\"Anna :cat:\",\"emojis\":[{\"shortcode\":\"cat\",\"url\":\"https://x/c.png\"}]},"
                                   "\"mentions\":[{\"id\":\"5\",\"acct\":\"ben\",\"url\":\"https://x/@ben\"}],\"emojis\":[{\"shortcode\":\"cat\",\"url\":\"https://x/c.png\"}],"
                                   "\"poll\":{\"id\":\"3\",\"votes_count\":4,\"options\":[{\"title\":\"A\",\"votes_count\":1},{\"title\":\"B\",\"votes_count\":3}],\"own_votes\":[1],\"voted\":true}}",
                                   Platform::Mastodon);
        check(p && hasSpan(p->body, ":cat:", StyleEmoji), "custom emoji span");
        eq(p->author.displayName, "Anna", "custom emoji removed from the name");
        eq(p->visibility, "private", "visibility");
        check(p->mentions.size() == 1 && p->mentions[0].first == "5", "mentions");
        bool direct = false;
        for (const Block& b : p->body.blocks)
            for (const Span& sp : b.spans) direct |= sp.href == "id:5";
        check(direct, "mention opens the profile directly");
        check(p->poll && p->poll->options.size() == 2 && p->poll->options[1].mine && p->poll->voted, "poll");
    }

#ifdef POCKETFEDI_AVIF
    // --- list of media accounts
    {
        const std::string url = "https://fingolas.eu/fediverse/overview.html";
        auto l = parseMediaList("{\"data\":[{\"Nr.\":1,\"Name\":\"National Geographic\",\"Handle\":\"NationalGeographic@flipboard.com\",\"Followers\":6034756,\"Last Status\":\"2026-12-16T00:00:00.000Z\",\"Software\":\"Flipboard\",\"For Import\":\"@NationalGeographic@flipboard.com\",\"Bio\":\"a@b.example\"},"
                                "{\"Name\":\"\",\"For Import\":\"@tagesschau@ard.social\",\"Language\":\"GER\",\"Followers\":95964},{\"Name\":\"kein Account\"},{\"For Import\":\"@Tagesschau@ard.social\"}]}");
        check(l.size() == 2 && l[0].name == "National Geographic" && l[0].followers == 6034756 && l[0].software == "Flipboard" && l[0].last == 1797422400, "media json", std::to_string(l.size()) + " " + (l.empty() ? "" : std::to_string(l[0].last)));
        check(l.size() == 2 && l[1].handle == "@tagesschau@ard.social" && l[1].name == "tagesschau" && languageName(l[1].language) == "Deutsch", "media json defaults");
        l = parseMediaList("<TABLE><thead><tr><th>Handle</th><th>Country</th><th>Language </th><th>Followers</th><th>Last Status</th><th>Software</th><th>URL</th></tr></thead><tbody>"
                           "<tr class=x><td><a href=\"https://ard.social/@tagesschau\">@tagesschau@ard.social</a></td><td>DE</td><td>GER</td><td>95.964</td><td>16th Dec 2026</td><td>Mastodon</td><td>https://ard.social/@tagesschau</td></tr>"
                           "<tr><td>@ct_Magazin@social.heise.de<td><td>GER<td>15.014<td>1st Mar 2024<td>Mastodon<td></tr></table>");
        check(l.size() == 2 && l[0].followers == 95964 && l[0].last == 1797422400 && l[0].language == "GER" && l[1].handle == "@ct_Magazin@social.heise.de" && l[1].followers == 15014, "media html table", std::to_string(l.size()));
        l = parseMediaList("<html><script>var rows = [{\"Handle\": \"@a@b.example\", \"Bio\": \"]}\\\" x\", \"Followers\": 3}, {\"Handle\": \"@c@d.example\"}]; los(rows);</script></html>");
        check(l.size() == 2 && l[0].followers == 3, "media rows in a script", std::to_string(l.size()));
        l = parseMediaList("[[\"Handle\",\"Language\",\"Followers\"],[\"@a@b.example\",\"ENG\",12],[\"@c@d.example\",\"GER\",7]]");
        check(l.size() == 2 && l[1].language == "GER" && l[1].followers == 7, "media rows with titles", std::to_string(l.size()));
        l = parseMediaList("\"Handle\"\n\"@tazgetroete@mastodon.social\"\n\"@heiseonline@social.heise.de\"\nkeins@ @ a@b");
        check(l.size() == 2 && l[1].handle == "@heiseonline@social.heise.de", "media csv", std::to_string(l.size()));
        check(parseMediaList("").empty() && parseMediaList("{}").empty() && parseMediaList("<html>[\"Handle\"").empty() && parseMediaList("[[[[[[1]]]]]]").empty(), "media nothing");
        std::time_t loaded = 0;
        auto again = mediaListFromJson(mediaListToJson({{"@a@b.example", "A \xC3\xA4 \xFF", "GER", "Ghost", 5, 99}}, 1234), loaded);
        check(again.size() == 1 && loaded == 1234 && again[0].followers == 5 && again[0].last == 99 && again[0].software == "Ghost", "media copy");
        auto u = mediaDataUrls("<script src=\"https://code.jquery.com/jquery.js\"></script>$('#e').DataTable({\n // ajax: 'alt.json',\n ajax: 'https://script.google.com/macros/s/AK-x_1/exec',\n language: {url: '//cdn.datatables.net/i18n/de-DE.json'}})", url);
        check(u.size() == 1 && u[0] == "https://script.google.com/macros/s/AK-x_1/exec", "media address: plain", u.empty() ? "-" : u[0]);
        u = mediaDataUrls("<script src='js/app.js?v=2'></script> x = {\"ajax\": {\n \"url\": \"/data/list.php?a=1&amp;b=2\" }}; fetch(`./echo.json`)", url);
        check(u.size() == 3 && u[0] == "https://fingolas.eu/data/list.php?a=1&b=2" && u[1] == "https://fingolas.eu/fediverse/echo.json" && u[2] == "https://fingolas.eu/fediverse/js/app.js?v=2", "media addresses: object, fetch, script", std::to_string(u.size()));
    }

    // --- AVIF: colours of the four quarters (red, green / blue, yellow)
    {
        auto quarter = [](const Rgba& r, int qx, int qy) {
            const uint8_t* p = &r.px[(static_cast<size_t>(r.h * (1 + 2 * qy) / 4) * r.w + r.w * (1 + 2 * qx) / 4) * 4];
            return p[0] > 150 ? (p[1] > 150 ? 'Y' : 'R') : p[1] > 150 ? 'G' : p[2] > 150 ? 'B' : '?';
        };
        auto look = [&](const Rgba& r) {
            return std::string{quarter(r, 0, 0), quarter(r, 1, 0), quarter(r, 0, 1), quarter(r, 1, 1)};
        };
        DecodedImage a = decodeImage(readFile(fixtures + "/avif/bild.avif"), 4000, 4000, 1 << 24);
        check(a.ok() && a.sourceW == 160 && a.sourceH == 96, "avif decode", a.error);
        if (a.ok()) eq(look(a.frames[0]), "RGBY", "avif colours");
        a = decodeImage(readFile(fixtures + "/avif/gedreht.avif"), 48, 4000, 1 << 24);
        check(a.ok() && a.sourceW == 96 && a.sourceH == 160 && a.frames[0].w == 48 && a.frames[0].h == 80, "avif rotated and scaled", a.error);
        if (a.ok()) eq(look(a.frames[0]), "GYRB", "avif rotation direction");
        a = decodeImage(readFile(fixtures + "/avif/spiegel10bit.avif"), 4000, 4000, 1 << 24);
        check(a.ok(), "avif 10 bit", a.error);
        if (a.ok()) eq(look(a.frames[0]), "GRYB", "avif mirrored");
        a = decodeImage(readFile(fixtures + "/avif/animation.avif"), 4000, 4000, 1 << 24);
        check(a.frames.size() == 3 && a.delaysMs.size() == 3 && a.delaysMs[0] == 200, "avif animation", a.error);
        if (a.frames.size() == 3) eq(look(a.frames[2]), "BYRG", "avif third frame");
        std::string broken = readFile(fixtures + "/avif/bild.avif");
        broken.resize(broken.size() / 2);
        check(!decodeImage(broken, 4000, 4000, 1 << 24).ok(), "avif cut off: error, no crash");
    }
#endif

    std::printf("%d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
