// Self-tests for the text parsers and the JSON mapping (no SDL needed).
// Run: pocketfedi --test
#include "Http.h"
#include "ImageUtil.h"
#include "Model.h"
#include "RichTextParse.h"
#include "Sources.h"

#include <nlohmann/json.hpp>

#include <cstdio>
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

    std::printf("%d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
