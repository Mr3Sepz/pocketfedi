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

// Appends a UTF-8 encoded code point.
void appendUtf8(std::string& out, uint32_t cp);
