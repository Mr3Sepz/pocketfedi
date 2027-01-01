#include "RichTextParse.h"

#include <algorithm>
#include <cctype>
#include <cstring>

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

namespace {

struct NamedEntity {
    const char* name;
    uint32_t cp;
};
const NamedEntity kEntities[] = {
    {"amp", '&'},      {"lt", '<'},       {"gt", '>'},       {"quot", '"'},
    {"apos", '\''},    {"nbsp", 0xA0},    {"hellip", 0x2026}, {"mdash", 0x2014},
    {"ndash", 0x2013}, {"laquo", 0xAB},   {"raquo", 0xBB},   {"bdquo", 0x201E},
    {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
    {"auml", 0xE4},    {"ouml", 0xF6},    {"uuml", 0xFC},    {"Auml", 0xC4},
    {"Ouml", 0xD6},    {"Uuml", 0xDC},    {"szlig", 0xDF},   {"euro", 0x20AC},
    {"copy", 0xA9},    {"reg", 0xAE},     {"trade", 0x2122}, {"middot", 0xB7},
    {"bull", 0x2022},  {"deg", 0xB0},     {"times", 0xD7},   {"shy", 0xAD},
};

} // namespace

std::string decodeEntities(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) {
            out += '&';
            continue;
        }
        std::string ent = s.substr(i + 1, semi - i - 1);
        uint32_t cp = 0;
        if (!ent.empty() && ent[0] == '#') {
            if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                cp = static_cast<uint32_t>(std::strtoul(ent.c_str() + 2, nullptr, 16));
            else
                cp = static_cast<uint32_t>(std::strtoul(ent.c_str() + 1, nullptr, 10));
        } else {
            for (const NamedEntity& e : kEntities)
                if (ent == e.name) cp = e.cp;
        }
        if (cp == 0) {
            out += '&';
            continue;
        }
        if (cp != 0xAD) appendUtf8(out, cp == 0xA0 ? ' ' : cp);
        i = semi;
    }
    return out;
}

// ---------------------------------------------------------------- builder

namespace {

// Collects spans into blocks; merges neighbouring spans with equal style.
class Builder {
public:
    RichText result;
    BlockKind kind = BlockKind::Paragraph;
    int level = 0;
    bool open = false;
    bool collapse = true; // HTML whitespace rules

    void endBlock() {
        if (open) {
            Block& b = result.blocks.back();
            // Trim trailing spaces / newlines.
            while (!b.spans.empty()) {
                std::string& t = b.spans.back().text;
                while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
                if (t.empty()) b.spans.pop_back();
                else break;
            }
            if (b.spans.empty()) result.blocks.pop_back();
        }
        open = false;
    }
    void startBlock(BlockKind k, int lvl) {
        endBlock();
        kind = k;
        level = lvl;
    }
    void ensure() {
        if (open) return;
        Block b;
        b.kind = kind;
        b.level = level;
        result.blocks.push_back(std::move(b));
        open = true;
    }
    bool atBlockStart() const {
        if (!open) return true;
        const Block& b = result.blocks.back();
        if (b.spans.empty()) return true;
        const std::string& t = b.spans.back().text;
        return t.empty() || t.back() == '\n';
    }
    bool endsWithSpace() const {
        if (!open) return true;
        const Block& b = result.blocks.back();
        if (b.spans.empty()) return true;
        const std::string& t = b.spans.back().text;
        return t.empty() || t.back() == ' ' || t.back() == '\n';
    }
    void text(const std::string& t, uint8_t style, const std::string& href) {
        if (t.empty()) return;
        std::string s;
        if (collapse) {
            s.reserve(t.size());
            for (char c : t) {
                bool ws = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                if (ws) {
                    if ((s.empty() && endsWithSpace()) || (!s.empty() && s.back() == ' ')) continue;
                    s += ' ';
                } else {
                    s += c;
                }
            }
            if (s.empty()) return;
        } else {
            s = t;
        }
        ensure();
        Block& b = result.blocks.back();
        if (!b.spans.empty() && b.spans.back().style == style && b.spans.back().href == href) {
            b.spans.back().text += s;
        } else {
            b.spans.push_back({s, style, href});
        }
    }
    void lineBreak() {
        ensure();
        Block& b = result.blocks.back();
        // Drop the space before the break.
        if (!b.spans.empty() && !b.spans.back().text.empty() && b.spans.back().text.back() == ' ')
            b.spans.back().text.pop_back();
        if (!b.spans.empty() && b.spans.back().style == StyleNone) b.spans.back().text += '\n';
        else b.spans.push_back({"\n", StyleNone, ""});
    }
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string attr(const std::string& tag, const char* name) {
    std::string low = lower(tag);
    std::string key = std::string(name) + "=";
    size_t p = 0;
    while ((p = low.find(key, p)) != std::string::npos) {
        if (p > 0 && !std::isspace(static_cast<unsigned char>(low[p - 1]))) {
            p += key.size();
            continue;
        }
        size_t v = p + key.size();
        if (v >= tag.size()) return "";
        char q = tag[v];
        if (q == '"' || q == '\'') {
            size_t e = tag.find(q, v + 1);
            if (e == std::string::npos) return "";
            return decodeEntities(tag.substr(v + 1, e - v - 1));
        }
        size_t e = v;
        while (e < tag.size() && !std::isspace(static_cast<unsigned char>(tag[e])) && tag[e] != '>') ++e;
        return decodeEntities(tag.substr(v, e - v));
    }
    return "";
}

bool hasClass(const std::string& tag, const char* cls) {
    std::string c = " " + attr(tag, "class") + " ";
    return c.find(std::string(" ") + cls + " ") != std::string::npos;
}

} // namespace

// ------------------------------------------------------------------- HTML

size_t hashSign(const std::string& s, size_t pos) {
    if (pos < s.size() && s[pos] == '#') return 1;
    return s.compare(std::min(pos, s.size()), 3, "\xEF\xBC\x83") == 0 ? 3 : 0;
}
size_t wideSpace(const std::string& s, size_t pos) { return s.compare(std::min(pos, s.size()), 3, "\xE3\x80\x80") == 0 ? 3 : 0; }

std::string plainSigns(std::string s) {
    for (size_t p = s.find("\xE3\x80\x80"); p != std::string::npos; p = s.find("\xE3\x80\x80", p)) s.replace(p, 3, " ");
    const size_t a = std::min(s.find_first_not_of(" \t\n\r"), s.size());
    for (auto [wide, plain] : {std::pair<const char*, const char*>{"\xEF\xBC\x83", "#"}, {"\xEF\xBC\xA0", "@"}, {"\xEF\xBC\x81", "!"}})
        if (s.compare(a, 3, wide) == 0) s.replace(a, 3, plain);
    return s;
}

std::string hashtagOfUrl(const std::string& url) {
    if (url.compare(0, 4, "http") != 0) return "";
    size_t a = std::string::npos;
    for (const char* key : {"/tags/", "/tag/", "/hashtag/", "?tag=", "&tag="}) {
        const size_t p = url.find(key);
        if (p == std::string::npos) continue;
        a = p + std::string(key).size();
        break;
    }
    if (a == std::string::npos) return "";
    const std::string name = url.substr(a, url.find_first_of("/?#&", a) - a);
    std::string out;
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '%' && i + 2 < name.size() && hex(name[i + 1]) >= 0 && hex(name[i + 2]) >= 0) {
            out += static_cast<char>(hex(name[i + 1]) * 16 + hex(name[i + 2]));
            i += 2;
        } else {
            out += name[i];
        }
    }
    return out;
}

RichText parseHtml(const std::string& html, std::vector<std::string>* images) {
    Builder b;
    struct Open {
        std::string name;
        uint8_t style = 0;
        std::string href;
        bool invisible = false;
        bool ellipsis = false;
    };
    std::vector<Open> stack;
    int quote = 0, list = 0;
    std::vector<int> olCounter; // -1 = unordered
    int invisible = 0;
    bool pre = false;

    auto curStyle = [&]() {
        uint8_t s = 0;
        for (const Open& o : stack) s |= o.style;
        return s;
    };
    auto curHref = [&]() {
        for (auto it = stack.rbegin(); it != stack.rend(); ++it)
            if (!it->href.empty()) return it->href;
        return std::string();
    };
    auto paraKind = [&]() { return quote > 0 ? BlockKind::Quote : BlockKind::Paragraph; };

    size_t i = 0;
    while (i < html.size()) {
        if (html[i] != '<') {
            size_t e = html.find('<', i);
            if (e == std::string::npos) e = html.size();
            if (invisible == 0) {
                std::string t = decodeEntities(html.substr(i, e - i));
                if (pre) {
                    b.collapse = false;
                    b.text(t, curStyle(), curHref());
                    b.collapse = true;
                } else {
                    b.text(t, curStyle(), curHref());
                }
            }
            i = e;
            continue;
        }
        if (html.compare(i, 4, "<!--") == 0) {
            size_t e = html.find("-->", i);
            i = e == std::string::npos ? html.size() : e + 3;
            continue;
        }
        size_t e = html.find('>', i);
        if (e == std::string::npos) break;
        std::string tag = html.substr(i + 1, e - i - 1);
        i = e + 1;
        bool closing = !tag.empty() && tag[0] == '/';
        if (closing) tag.erase(0, 1);
        size_t ne = 0;
        while (ne < tag.size() && !std::isspace(static_cast<unsigned char>(tag[ne])) && tag[ne] != '/') ++ne;
        std::string name = lower(tag.substr(0, ne));

        if (name == "br") {
            if (invisible == 0) b.lineBreak();
            continue;
        }
        if (name == "img") {
            std::string src = attr(tag, "src");
            if (images && !src.empty()) images->push_back(src);
            else {
                std::string alt = attr(tag, "alt");
                if (!alt.empty()) b.text(alt, curStyle(), curHref());
            }
            continue;
        }
        if (name == "p" || name == "div") {
            b.startBlock(paraKind(), quote);
            continue;
        }
        if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') {
            if (closing) b.startBlock(paraKind(), quote);
            else b.startBlock(BlockKind::Heading, name[1] - '0');
            continue;
        }
        if (name == "blockquote") {
            quote = std::max(0, quote + (closing ? -1 : 1));
            b.startBlock(paraKind(), quote);
            continue;
        }
        if (name == "ul" || name == "ol") {
            if (closing) {
                list = std::max(0, list - 1);
                if (!olCounter.empty()) olCounter.pop_back();
            } else {
                ++list;
                olCounter.push_back(name == "ol" ? 1 : -1);
            }
            b.startBlock(paraKind(), quote);
            continue;
        }
        if (name == "li") {
            if (closing) {
                b.startBlock(paraKind(), quote);
                continue;
            }
            b.startBlock(BlockKind::ListItem, std::max(0, list - 1));
            std::string bullet = "\xE2\x80\xA2 "; // •
            if (!olCounter.empty() && olCounter.back() > 0) bullet = std::to_string(olCounter.back()++) + ". ";
            b.text(bullet, StyleNone, "");
            continue;
        }
        if (name == "pre") {
            pre = !closing;
            b.startBlock(closing ? paraKind() : BlockKind::Code, quote);
            continue;
        }

        if (closing) {
            // Pop up to the matching element.
            for (size_t k = stack.size(); k-- > 0;) {
                if (stack[k].name == name) {
                    for (size_t j = stack.size(); j-- > k;) {
                        if (stack[j].invisible) --invisible;
                        if (stack[j].ellipsis && invisible == 0) b.text("\xE2\x80\xA6", curStyle(), curHref());
                        stack.pop_back();
                    }
                    break;
                }
            }
            continue;
        }
        bool selfClosing = !tag.empty() && tag.back() == '/';
        Open o;
        o.name = name;
        if (name == "a") {
            o.href = attr(tag, "href");
            if (hasClass(tag, "mention") && hasClass(tag, "hashtag")) o.style = StyleTag;
            else if (hasClass(tag, "mention") || hasClass(tag, "u-url")) o.style = StyleMention;
            else if (hasClass(tag, "hashtag")) o.style = StyleTag;
            else o.style = StyleLink;
            // Misskey and others do not mark their hashtags: "#word" that
            // leads to the page of a hashtag.
            if (o.style == StyleLink && !hashtagOfUrl(o.href).empty()) {
                std::string label;
                bool in = false;
                const size_t end = std::min(html.find("</a", i), html.size());
                for (size_t k = i; k < end && label.size() < 3; ++k) {
                    if (html[k] == '<') in = true;
                    else if (html[k] == '>') in = false;
                    else if (!in && !std::isspace(static_cast<unsigned char>(html[k]))) label += html[k];
                }
                if (hashSign(label, 0)) o.style = StyleTag;
            }
        } else if (name == "strong" || name == "b") {
            o.style = StyleBold;
        } else if (name == "em" || name == "i") {
            o.style = StyleItalic;
        } else if (name == "code") {
            o.style = StyleCode;
        } else if (name == "del" || name == "s") {
            o.style = StyleStrike;
        } else if (name == "span") {
            o.invisible = hasClass(tag, "invisible");
            o.ellipsis = hasClass(tag, "ellipsis");
        }
        if (selfClosing) continue;
        if (o.invisible) ++invisible;
        stack.push_back(std::move(o));
    }
    b.endBlock();
    return b.result;
}

// --------------------------------------------------------------- Markdown

namespace {

bool isWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80); }

// Finds the end of a URL in "(url "title")" starting after '('.
size_t matchParen(const std::string& s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')' && --depth == 0) return i;
    }
    return std::string::npos;
}

std::string cleanUrl(std::string u) {
    // Strip <...> and an optional "title".
    while (!u.empty() && u.front() == ' ') u.erase(0, 1);
    size_t sp = u.find(' ');
    if (sp != std::string::npos) u = u.substr(0, sp);
    if (u.size() >= 2 && u.front() == '<' && u.back() == '>') u = u.substr(1, u.size() - 2);
    return u;
}

class InlineMd {
public:
    InlineMd(Builder& b, std::vector<Media>* images) : b_(b), images_(images) {}

    void run(const std::string& s, uint8_t base = 0) {
        size_t i = 0;
        std::string buf;
        auto flush = [&]() {
            if (!buf.empty()) b_.text(decodeEntities(buf), style_ | base, "");
            buf.clear();
        };
        while (i < s.size()) {
            char c = s[i];
            if (c == '\\' && i + 1 < s.size() && std::ispunct(static_cast<unsigned char>(s[i + 1]))) {
                buf += s[i + 1];
                i += 2;
                continue;
            }
            if (c == '\n') { // hard break (marked by the line joiner)
                flush();
                b_.lineBreak();
                ++i;
                continue;
            }
            if (c == '`') {
                size_t e = s.find('`', i + 1);
                if (e != std::string::npos) {
                    flush();
                    b_.collapse = false;
                    b_.text(s.substr(i + 1, e - i - 1), style_ | base | StyleCode, "");
                    b_.collapse = true;
                    i = e + 1;
                    continue;
                }
            }
            if (c == '!' && i + 1 < s.size() && s[i + 1] == '[') {
                size_t close = s.find(']', i + 2);
                if (close != std::string::npos && close + 1 < s.size() && s[close + 1] == '(') {
                    size_t end = matchParen(s, close + 1);
                    if (end != std::string::npos) {
                        flush();
                        Media m;
                        m.alt = s.substr(i + 2, close - i - 2);
                        m.fullUrl = m.previewUrl = cleanUrl(s.substr(close + 2, end - close - 2));
                        if (images_) images_->push_back(m);
                        else b_.text("[Bild: " + m.alt + "]", StyleItalic, "");
                        i = end + 1;
                        continue;
                    }
                }
            }
            if (c == '[') {
                size_t close = findClose(s, i);
                if (close != std::string::npos && close + 1 < s.size() && s[close + 1] == '(') {
                    size_t end = matchParen(s, close + 1);
                    if (end != std::string::npos) {
                        flush();
                        std::string href = cleanUrl(s.substr(close + 2, end - close - 2));
                        std::string label = s.substr(i + 1, close - i - 1);
                        hrefs_.push_back(href);
                        uint8_t saved = style_;
                        style_ |= StyleLink;
                        runLink(label, base, href);
                        style_ = saved;
                        hrefs_.pop_back();
                        i = end + 1;
                        continue;
                    }
                }
            }
            if (c == '<' && (s.compare(i + 1, 7, "http://") == 0 || s.compare(i + 1, 8, "https://") == 0)) {
                size_t e = s.find('>', i);
                if (e != std::string::npos) {
                    flush();
                    std::string u = s.substr(i + 1, e - i - 1);
                    b_.text(shortUrl(u), style_ | base | StyleLink, u);
                    i = e + 1;
                    continue;
                }
            }
            if ((s.compare(i, 7, "http://") == 0 || s.compare(i, 8, "https://") == 0) &&
                (i == 0 || !isWordChar(s[i - 1]))) {
                size_t e = i;
                while (e < s.size() && !std::isspace(static_cast<unsigned char>(s[e])) && s[e] != '<') ++e;
                while (e > i && std::strchr(".,;:!?*_", s[e - 1])) --e;
                std::string u = s.substr(i, e - i);
                if (!u.empty() && u.back() == ')' && std::count(u.begin(), u.end(), '(') <
                                                         std::count(u.begin(), u.end(), ')')) {
                    u.pop_back();
                    --e;
                }
                flush();
                b_.text(shortUrl(u), style_ | base | StyleLink, u);
                i = e;
                continue;
            }
            // @user@instance and !community@instance
            if ((c == '@' || c == '!') && (i == 0 || std::isspace(static_cast<unsigned char>(s[i - 1]))) &&
                i + 1 < s.size() && isWordChar(s[i + 1])) {
                size_t e = i + 1;
                while (e < s.size() && (isWordChar(s[e]) || s[e] == '_' || s[e] == '.' || s[e] == '@' || s[e] == '-')) ++e;
                while (e > i + 1 && s[e - 1] == '.') --e;
                std::string m = s.substr(i, e - i);
                if (m.find('@', 1) != std::string::npos) {
                    flush();
                    b_.text(m, style_ | base | (c == '@' ? StyleMention : StyleTag), "");
                    i = e;
                    continue;
                }
            }
            if (c == '*' || c == '_' || c == '~') {
                size_t run = 1;
                while (i + run < s.size() && s[i + run] == c) ++run;
                if (c == '~' && run == 2) {
                    flush();
                    style_ ^= StyleStrike;
                    i += 2;
                    continue;
                }
                if (c == '~') { // ~sub~
                    i += run;
                    continue;
                }
                // '_' only counts at word boundaries (snake_case stays).
                bool leftWord = i > 0 && isWordChar(s[i - 1]);
                bool rightWord = i + run < s.size() && isWordChar(s[i + run]);
                if (c == '_' && leftWord && rightWord) {
                    buf.append(run, c);
                    i += run;
                    continue;
                }
                bool opening = i + run < s.size() && !std::isspace(static_cast<unsigned char>(s[i + run]));
                bool closingOk = i > 0 && !std::isspace(static_cast<unsigned char>(s[i - 1]));
                uint8_t flag = run >= 3 ? (StyleBold | StyleItalic) : run == 2 ? StyleBold : StyleItalic;
                bool active = (style_ & flag) == flag;
                if ((active && closingOk) || (!active && opening && hasCloser(s, i + run, c, run))) {
                    flush();
                    style_ ^= flag;
                    i += run;
                    continue;
                }
                buf.append(run, c);
                i += run;
                continue;
            }
            if (c == '^') { // ^superscript^: just drop the markers
                ++i;
                continue;
            }
            buf += c;
            ++i;
        }
        flush();
        style_ = 0;
    }

    static std::string shortUrl(const std::string& u) {
        std::string s = u;
        if (s.compare(0, 8, "https://") == 0) s.erase(0, 8);
        else if (s.compare(0, 7, "http://") == 0) s.erase(0, 7);
        if (s.compare(0, 4, "www.") == 0) s.erase(0, 4);
        if (s.size() > 40) s = s.substr(0, 38) + "\xE2\x80\xA6";
        return s;
    }

private:
    static size_t findClose(const std::string& s, size_t open) {
        int depth = 0;
        for (size_t i = open; i < s.size(); ++i) {
            if (s[i] == '[') ++depth;
            else if (s[i] == ']' && --depth == 0) return i;
        }
        return std::string::npos;
    }
    static bool hasCloser(const std::string& s, size_t from, char c, size_t run) {
        std::string marker(run, c);
        size_t p = s.find(marker, from);
        return p != std::string::npos && p > from;
    }
    void runLink(const std::string& label, uint8_t base, const std::string& href) {
        // Labels may contain emphasis; links inside links are not allowed.
        Builder& b = b_;
        size_t before = b.result.blocks.empty() ? 0 : b.result.blocks.back().spans.size();
        bool wasOpen = b.open;
        InlineMd inner(b_, images_);
        inner.style_ = style_;
        inner.run(label, base);
        if (!b.result.blocks.empty()) {
            auto& spans = b.result.blocks.back().spans;
            for (size_t k = wasOpen ? before : 0; k < spans.size(); ++k) {
                spans[k].style |= StyleLink;
                spans[k].href = href;
            }
        }
    }

    Builder& b_;
    std::vector<Media>* images_;
    uint8_t style_ = 0;
    std::vector<std::string> hrefs_;
};

std::string trimLeft(const std::string& s, size_t* count = nullptr) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (count) *count = i;
    return s.substr(i);
}

bool isListMarker(const std::string& t, size_t* markerLen, std::string* bullet) {
    if (t.size() >= 2 && (t[0] == '-' || t[0] == '*' || t[0] == '+') && t[1] == ' ') {
        *markerLen = 2;
        *bullet = "\xE2\x80\xA2 ";
        return true;
    }
    size_t d = 0;
    while (d < t.size() && d < 3 && std::isdigit(static_cast<unsigned char>(t[d]))) ++d;
    if (d > 0 && d + 1 < t.size() && (t[d] == '.' || t[d] == ')') && t[d + 1] == ' ') {
        *markerLen = d + 2;
        *bullet = t.substr(0, d) + ". ";
        return true;
    }
    return false;
}

bool isRule(const std::string& t) {
    if (t.size() < 3) return false;
    char c = t[0];
    if (c != '-' && c != '*' && c != '_') return false;
    int n = 0;
    for (char x : t) {
        if (x == c) ++n;
        else if (x != ' ') return false;
    }
    return n >= 3;
}

} // namespace

RichText parseMarkdown(const std::string& mdIn, std::vector<Media>* images) {
    Builder b;
    InlineMd inl(b, images);

    // Split into lines (normalise CRLF).
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char c : mdIn) {
            if (c == '\r') continue;
            if (c == '\n') {
                lines.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        lines.push_back(cur);
    }

    std::string para; // accumulated paragraph text
    BlockKind paraKind = BlockKind::Paragraph;
    int paraLevel = 0;
    bool inSpoiler = false;

    auto flushPara = [&]() {
        if (para.empty()) return;
        b.startBlock(inSpoiler ? BlockKind::Spoiler : paraKind, paraLevel);
        inl.run(para);
        b.endBlock();
        para.clear();
    };
    auto addLine = [&](const std::string& text, BlockKind kind, int level) {
        if (!para.empty() && (kind != paraKind || level != paraLevel)) flushPara();
        paraKind = kind;
        paraLevel = level;
        if (para.empty()) {
            para = text;
            return;
        }
        // Hard break: two trailing spaces or a backslash.
        bool hard = para.size() >= 2 && para.compare(para.size() - 2, 2, "  ") == 0;
        bool backslash = !para.empty() && para.back() == '\\';
        while (!para.empty() && para.back() == ' ') para.pop_back();
        if (backslash) para.pop_back();
        para += (hard || backslash) ? "\n" : " ";
        para += text;
    };

    for (size_t li = 0; li < lines.size(); ++li) {
        size_t indent = 0;
        std::string t = trimLeft(lines[li], &indent);

        // Fenced code block
        if (t.compare(0, 3, "```") == 0 || t.compare(0, 3, "~~~") == 0) {
            flushPara();
            std::string fence = t.substr(0, 3);
            std::string code;
            for (++li; li < lines.size(); ++li) {
                if (trimLeft(lines[li]).compare(0, 3, fence) == 0) break;
                if (!code.empty()) code += '\n';
                code += lines[li];
            }
            b.startBlock(BlockKind::Code, 0);
            b.collapse = false;
            b.text(code.empty() ? " " : code, StyleCode, "");
            b.collapse = true;
            b.endBlock();
            continue;
        }
        // Lemmy spoiler: "::: spoiler Title" ... ":::"
        if (t.compare(0, 3, ":::") == 0) {
            flushPara();
            std::string rest = trimLeft(t.substr(3));
            if (rest.compare(0, 7, "spoiler") == 0) {
                inSpoiler = true;
                std::string title = trimLeft(rest.substr(7));
                b.startBlock(BlockKind::Heading, 9); // level 9 = spoiler title
                b.text("Spoiler" + (title.empty() ? std::string() : ": " + title), StyleBold, "");
                b.endBlock();
            } else {
                inSpoiler = false;
            }
            continue;
        }
        if (t.empty()) {
            flushPara();
            continue;
        }
        if (isRule(t)) {
            flushPara();
            continue;
        }
        // Headings
        if (t[0] == '#') {
            size_t h = 0;
            while (h < t.size() && t[h] == '#') ++h;
            if (h <= 6 && (h == t.size() || t[h] == ' ')) {
                flushPara();
                std::string text = trimLeft(t.substr(h));
                while (!text.empty() && (text.back() == '#' || text.back() == ' ')) text.pop_back();
                b.startBlock(BlockKind::Heading, static_cast<int>(h));
                inl.run(text);
                b.endBlock();
                continue;
            }
        }
        // Quotes ("> > text")
        if (t[0] == '>') {
            int level = 0;
            size_t p = 0;
            while (p < t.size() && (t[p] == '>' || t[p] == ' ')) {
                if (t[p] == '>') ++level;
                ++p;
            }
            std::string text = t.substr(p);
            if (text.empty()) {
                flushPara();
                continue;
            }
            addLine(text, BlockKind::Quote, level);
            continue;
        }
        // Lists
        size_t ml = 0;
        std::string bullet;
        if (isListMarker(t, &ml, &bullet)) {
            flushPara();
            paraKind = BlockKind::ListItem;
            paraLevel = static_cast<int>(indent / 2);
            para = bullet + t.substr(ml);
            continue;
        }
        // Table rows: keep each row on its own line.
        if (t[0] == '|') {
            if (t.find_first_not_of("|-: ") == std::string::npos) continue; // separator
            std::string row;
            size_t start = 1;
            while (start < t.size()) {
                size_t bar = t.find('|', start);
                if (bar == std::string::npos) bar = t.size();
                std::string cell = trimLeft(t.substr(start, bar - start));
                while (!cell.empty() && cell.back() == ' ') cell.pop_back();
                if (!cell.empty()) row += (row.empty() ? "" : "  \xC2\xB7  ") + cell;
                start = bar + 1;
            }
            if (!para.empty()) para += '\n';
            paraKind = BlockKind::Paragraph;
            para += row;
            continue;
        }
        // List continuation lines stay in the list item.
        if (paraKind == BlockKind::ListItem && !para.empty() && indent >= 2) {
            para += " " + t;
            continue;
        }
        addLine(paraKind == BlockKind::ListItem ? t : lines[li].substr(std::min(indent, lines[li].size())),
                BlockKind::Paragraph, 0);
    }
    flushPara();
    b.endBlock();
    return b.result;
}

// ----------------------------------------------------------------- Facets

RichText parseFacets(const std::string& text, const nlohmann::json& facets) {
    struct F {
        size_t start, end;
        uint8_t style;
        std::string href;
    };
    std::vector<F> list;
    if (facets.is_array()) {
        for (const auto& f : facets) {
            if (!f.contains("index") || !f.contains("features")) continue;
            const auto& idx = f["index"];
            long long s = idx.value("byteStart", -1LL), e = idx.value("byteEnd", -1LL);
            if (s < 0 || e <= s || static_cast<size_t>(e) > text.size()) continue;
            for (const auto& feat : f["features"]) {
                std::string type = feat.value("$type", "");
                F x{static_cast<size_t>(s), static_cast<size_t>(e), StyleLink, ""};
                if (type == "app.bsky.richtext.facet#mention") {
                    x.style = StyleMention;
                    x.href = feat.value("did", "");
                } else if (type == "app.bsky.richtext.facet#link") {
                    x.style = StyleLink;
                    x.href = feat.value("uri", "");
                } else if (type == "app.bsky.richtext.facet#tag") {
                    x.style = StyleTag;
                    x.href = feat.value("tag", "");
                } else {
                    continue;
                }
                list.push_back(x);
                break;
            }
        }
    }
    std::sort(list.begin(), list.end(), [](const F& a, const F& b) { return a.start < b.start; });

    Builder b;
    b.collapse = false;
    size_t pos = 0;
    auto plainText = [&](size_t from, size_t to) {
        if (to <= from) return;
        std::string chunk = text.substr(from, to - from);
        // Paragraphs: blank lines start a new block, single newlines are breaks.
        size_t p = 0;
        while (p < chunk.size()) {
            size_t nl = chunk.find("\n\n", p);
            if (nl == std::string::npos) {
                b.text(chunk.substr(p), StyleNone, "");
                break;
            }
            b.text(chunk.substr(p, nl - p), StyleNone, "");
            b.startBlock(BlockKind::Paragraph, 0);
            p = nl;
            while (p < chunk.size() && chunk[p] == '\n') ++p;
        }
    };
    for (const F& f : list) {
        if (f.start < pos) continue; // overlapping facet
        // Facet boundaries must sit on UTF-8 code point starts.
        if (f.start < text.size() && (static_cast<unsigned char>(text[f.start]) & 0xC0) == 0x80) continue;
        plainText(pos, f.start);
        b.text(text.substr(f.start, f.end - f.start), f.style, f.href);
        pos = f.end;
    }
    plainText(pos, text.size());
    b.endBlock();
    return b.result;
}
