// Converts the three platform text formats into RichText.
#pragma once

#include "Model.h"

#include <nlohmann/json.hpp>

// Mastodon: status.content is sanitised HTML (<p>, <br>, <a>, <span>,
// sometimes <blockquote>, <ul>/<ol>/<li>, <strong>, <em>, <code>, <pre>).
// Image URLs found in <img> tags are appended to `images` if given.
RichText parseHtml(const std::string& html, std::vector<std::string>* images = nullptr);

// Lemmy: CommonMark-ish Markdown plus Lemmy's ::: spoiler blocks.
// Inline images ![alt](url) go into `images` (and are removed from the text).
RichText parseMarkdown(const std::string& md, std::vector<Media>* images = nullptr);

// Bluesky: plain text plus "facets" (byte ranges with mention/link/tag).
RichText parseFacets(const std::string& text, const nlohmann::json& facets);

// Decodes HTML entities (&amp; &lt; &#39; &#x1F600; ...).
std::string decodeEntities(const std::string& s);

// Hashtags. Japanese keyboards type a wide sign and a wide space:
// length of a # at this place (1 or 3 bytes), 0 = none.
size_t hashSign(const std::string& s, size_t pos);
size_t wideSpace(const std::string& s, size_t pos);
// What somebody typed: wide spaces become normal ones, as do #, @ and ! at the start.
std::string plainSigns(std::string s);
// ".../tags/%E7%8C%AB" -> the name; "" if the address is not one of a hashtag.
std::string hashtagOfUrl(const std::string& url);

// Appends a UTF-8 encoded code point.
void appendUtf8(std::string& out, uint32_t cp);
