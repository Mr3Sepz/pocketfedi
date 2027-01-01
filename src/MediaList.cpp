#include "MediaList.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>

using nlohmann::json;

namespace {
std::string low(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// Text of a table cell: without tags, entities resolved.
std::string plainText(const std::string& s) {
    std::string out;
    bool tag = false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (tag) {
            tag = s[i] != '>';
        } else if (s[i] == '<' && i + 1 < s.size() && (std::isalpha(static_cast<unsigned char>(s[i + 1])) || s[i + 1] == '/' || s[i + 1] == '!')) {
            tag = true;
        } else if (s[i] == '&') {
            static const std::pair<const char*, const char*> ents[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&#x27;", "'"}, {"&nbsp;", " "}, {"&#64;", "@"}};
            bool hit = false;
            for (const auto& e : ents)
                if (s.compare(i, std::strlen(e.first), e.first) == 0) {
                    out += e.second;
                    i += std::strlen(e.first) - 1;
                    hit = true;
                    break;
                }
            if (!hit) out += s[i];
        } else {
            out += space(s[i]) ? ' ' : s[i];
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
    return out;
}

bool userChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'; }

// The first "@user@host.tld" (or "user@host.tld") from pos on; pos moves on.
std::string handleIn(const std::string& s, size_t& pos) {
    for (size_t at = s.find('@', pos); at != std::string::npos; at = s.find('@', at + 1)) {
        size_t a = at, b = at + 1;
        while (a > pos && userChar(s[a - 1])) --a;
        while (b < s.size() && userChar(s[b])) ++b;
        std::string user = s.substr(a, at - a), host = s.substr(at + 1, b - at - 1);
        while (!host.empty() && (host.back() == '.' || host.back() == '-')) host.pop_back();
        const size_t dot = host.rfind('.');
        if (user.empty() || dot == std::string::npos || dot == 0 || host.size() - dot < 3 || host.find("..") != std::string::npos) continue;
        pos = b;
        return "@" + user + "@" + host;
    }
    pos = s.size();
    return "";
}
std::string handleOf(const std::string& cell) {
    size_t pos = 0;
    std::string h = handleIn(cell, pos);
    return pos == cell.size() || h.empty() ? h : ""; // nothing may follow: "Bio with @a@b.c in it" is no handle
}

int count(const std::string& s) { // "95.964", "6034756"
    long long n = 0;
    bool any = false;
    for (char c : s) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            n = std::min(n * 10 + (c - '0'), 2000000000LL);
            any = true;
        } else if (c != '.' && c != ',' && c != '\'' && !space(c)) {
            break;
        }
    }
    return any ? static_cast<int>(n) : 0;
}

std::time_t day(int y, int m, int d) {
    if (y < 2000 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    std::tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = 12;
    return timegm(&t);
}
std::time_t date(const std::string& s) { // "2026-12-16T...", "16th Dec 2026", "16.12.2026"
    int a = 0, b = 0, c = 0;
    if (std::sscanf(s.c_str(), "%4d-%2d-%2d", &a, &b, &c) == 3) return day(a, b, c);
    if (std::sscanf(s.c_str(), "%2d.%2d.%4d", &a, &b, &c) == 3) return day(c, b, a);
    char m[16] = "";
    if (std::sscanf(s.c_str(), "%2d%*[a-z.] %15[A-Za-z]%*[. ]%4d", &a, m, &c) == 3 || std::sscanf(s.c_str(), "%2d %15[A-Za-z]%*[. ]%4d", &a, m, &c) == 3) {
        static const char* names[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
        for (int i = 0; i < 12; ++i)
            if (low(m).compare(0, 3, names[i]) == 0) return day(c, i + 1, a);
    }
    return 0;
}

enum Field { None, Handle, Name, Language, Followers, Last, Software, Url };
Field fieldOf(const std::string& title) {
    const std::string t = low(plainText(title));
    if (t == "for import" || t == "handle" || t == "account" || t == "acct" || t == "address") return Handle;
    if (t == "name" || t == "display name" || t == "title" || t == "medium") return Name;
    if (t == "language" || t == "lang" || t == "lg." || t == "sprache") return Language;
    if (t == "followers" || t == "follower" || t == "followers_count") return Followers;
    if (t == "last status" || t == "last post" || t == "last_status_at") return Last;
    if (t == "software" || t == "platform") return Software;
    if (t == "url" || t == "link") return Url;
    return None;
}

void put(MediaEntry& e, Field f, const std::string& raw) {
    const std::string v = plainText(raw);
    if (v.empty()) return;
    switch (f) {
    case Handle:
        if (std::string h = handleOf(v); !h.empty()) e.handle = h;
        break;
    case Name: e.name = v; break;
    case Language: e.language = v; break;
    case Followers: e.followers = count(v); break;
    case Last: e.last = date(v); break;
    case Software: e.software = v; break;
    case Url:
    case None: break;
    }
}

std::string cell(const json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    if (v.is_number()) return std::to_string(static_cast<long long>(v.get<double>()));
    if (v.is_object()) // DataTables: {"display": ..., "_": ...}
        for (const char* k : {"display", "_", "value", "text"})
            if (v.contains(k)) return cell(v[k]);
    return "";
}

MediaEntry fromRow(const json& row, const std::vector<std::string>& titles) {
    MediaEntry e;
    if (row.is_object()) {
        for (const auto& [k, v] : row.items()) put(e, fieldOf(k), cell(v));
    } else if (row.is_array()) {
        for (size_t i = 0; i < row.size(); ++i) put(e, i < titles.size() ? fieldOf(titles[i]) : None, cell(row[i]));
        if (e.handle.empty())
            for (const auto& v : row)
                if (e.handle.empty()) put(e, Handle, cell(v));
    }
    return e;
}

void fromJson(const json& j, std::vector<std::string> titles, std::vector<MediaEntry>& out, int depth = 0) {
    if (j.is_array()) {
        for (size_t i = 0; i < j.size(); ++i) {
            // The first row may hold the titles.
            if (i == 0 && j[i].is_array()) {
                std::vector<std::string> t;
                int known = 0;
                for (const auto& v : j[i]) {
                    t.push_back(cell(v));
                    known += fieldOf(t.back()) != None;
                }
                if (known >= 2) {
                    titles = t;
                    continue;
                }
            }
            MediaEntry e = fromRow(j[i], titles);
            if (!e.handle.empty()) out.push_back(e);
        }
    }
    if (!out.empty() || depth > 3 || !j.is_structured()) return;
    for (const auto& v : j)
        if (v.is_structured() && out.empty()) fromJson(v, titles, out, depth + 1);
}

// [ ... ] starting at pos, brackets in strings do not count.
std::string bracketed(const std::string& s, size_t pos) {
    int depth = 0;
    char quote = 0;
    for (size_t i = pos; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"') quote = c;
        else if (c == '[' || c == '{') ++depth;
        else if ((c == ']' || c == '}') && --depth == 0) return s.substr(pos, i - pos + 1);
    }
    return "";
}

// Case-insensitive search in tags: l is the lower case copy of the page.
std::vector<std::string> cells(const std::string& s, const std::string& l, size_t a, size_t b, const std::string& tag) {
    std::vector<std::string> out;
    const std::string open = "<" + tag, close = "</" + tag;
    for (size_t p = l.find(open, a); p < b; p = l.find(open, p + 1)) {
        const char next = l[p + open.size()];
        if (next != '>' && !space(next)) continue; // <thead>
        size_t from = l.find('>', p);
        if (from >= b) break;
        size_t to = std::min({l.find(close, from), l.find("<td", from), l.find("</tr", from), b});
        out.push_back(s.substr(from + 1, to - from - 1));
    }
    return out;
}

void fromTable(const std::string& s, std::vector<std::string>& titles, std::vector<MediaEntry>& out) {
    const std::string l = low(s);
    for (size_t p = l.find("<tr"); p != std::string::npos;) {
        const size_t next = l.find("<tr", p + 3), end = std::min(next, l.size());
        std::vector<std::string> th = cells(s, l, p, end, "th"), td = cells(s, l, p, end, "td");
        if (td.empty() && th.size() > 1) {
            titles = th;
        } else if (!td.empty()) {
            td.insert(td.begin(), th.begin(), th.end());
            MediaEntry e = fromRow(json(td), titles);
            if (!e.handle.empty()) out.push_back(e);
        }
        p = next;
    }
}

std::string absolute(std::string u, const std::string& page) {
    for (size_t p; (p = u.find("&amp;")) != std::string::npos;) u.replace(p, 5, "&");
    if (u.compare(0, 8, "https://") == 0 || u.compare(0, 7, "http://") == 0) return u;
    const size_t scheme = page.find("://");
    if (scheme == std::string::npos) return "";
    if (u.compare(0, 2, "//") == 0) return page.substr(0, scheme + 1) + u;
    if (u.find("://") != std::string::npos || u.compare(0, 5, "data:") == 0) return "";
    const size_t root = page.find('/', scheme + 3);
    if (!u.empty() && u[0] == '/') return page.substr(0, root) + u;
    if (u.compare(0, 2, "./") == 0) u.erase(0, 2);
    return (root == std::string::npos ? page + "/" : page.substr(0, page.rfind('/') + 1)) + u;
}
} // namespace

std::vector<MediaEntry> parseMediaList(const std::string& body) {
    std::vector<MediaEntry> out;
    std::vector<std::string> titles;
    json j = json::parse(body, nullptr, false);
    if (!j.is_discarded()) {
        fromJson(j, titles, out);
    } else {
        fromTable(body, titles, out);
        // A list inside a script: the array around the first row.
        for (const char* key : {"\"For Import\"", "\"Handle\"", "\"handle\""}) {
            if (out.size() >= 20) break;
            const size_t k = body.find(key);
            size_t a = k == std::string::npos ? k : body.rfind('[', k);
            if (a == std::string::npos) continue;
            json in = json::parse(bracketed(body, a), nullptr, false);
            if (in.is_discarded()) continue;
            std::vector<MediaEntry> more;
            fromJson(in, titles, more);
            if (more.size() > out.size()) out = std::move(more);
        }
        if (out.empty() && body.find('<') == std::string::npos) { // CSV or pasted text
            for (size_t pos = 0; pos < body.size();) {
                MediaEntry e;
                e.handle = handleIn(body, pos);
                if (!e.handle.empty()) out.push_back(e);
            }
        }
    }
    std::set<std::string> seen;
    std::vector<MediaEntry> unique;
    for (MediaEntry& e : out) {
        if (!seen.insert(low(e.handle)).second) continue;
        if (e.name.empty()) e.name = e.handle.substr(1, e.handle.find('@', 1) - 1);
        unique.push_back(std::move(e));
    }
    return unique;
}

std::vector<std::string> mediaDataUrls(const std::string& pageIn, const std::string& pageUrl) {
    // Without what is commented out.
    std::string page = pageIn;
    for (auto [a, b] : {std::pair<const char*, const char*>{"<!--", "-->"}, {"/*", "*/"}})
        for (size_t p = page.find(a); p != std::string::npos; p = page.find(a, p)) {
            size_t e = page.find(b, p);
            if (e == std::string::npos) break;
            page.erase(p, e + std::strlen(b) - p);
        }
    std::string code;
    for (size_t p = 0; p < page.size();) {
        size_t e = std::min(page.find('\n', p), page.size());
        size_t f = page.find_first_not_of(" \t", p);
        if (f == std::string::npos || f >= e || page.compare(f, 2, "//") != 0) code += page.substr(p, e - p) + "\n";
        p = e + 1;
    }
    std::vector<std::string> data, scripts;
    auto add = [&](std::vector<std::string>& to, const std::string& u) {
        const std::string l = low(u);
        if (u.empty() || u.size() > 500 || l.find("i18n") != std::string::npos || l.find("//cdn") != std::string::npos || l.find("manifest") != std::string::npos) return;
        const std::string full = absolute(u, pageUrl);
        if (!full.empty() && std::find(to.begin(), to.end(), full) == to.end()) to.push_back(full);
    };
    // The string that starts at the next quote, if only these characters are in between.
    auto quoted = [&](size_t p, const char* between) {
        while (p < code.size() && (space(code[p]) || std::strchr(between, code[p]))) ++p;
        if (p >= code.size() || !std::strchr("\"'`", code[p])) return std::string();
        const size_t e = code.find(code[p], p + 1);
        return e == std::string::npos ? std::string() : code.substr(p + 1, e - p - 1);
    };
    for (const char* key : {"ajax", "fetch", "getJSON"})
        for (size_t p = code.find(key); p != std::string::npos; p = code.find(key, p + 1)) {
            const size_t after = p + std::strlen(key) + (code[p + std::strlen(key)] == '"' || code[p + std::strlen(key)] == '\'' ? 1 : 0);
            std::string u = quoted(after, ":(");
            if (u.empty() || u == "url") { // ajax: { url: "..." }
                const size_t k = code.find("url", after);
                if (k != std::string::npos && k - after < 60) u = quoted(k + 3 + (k + 3 < code.size() && std::strchr("\"'", code[k + 3]) ? 1 : 0), ":");
            }
            if (u.find('/') != std::string::npos || u.find('.') != std::string::npos) add(data, u);
        }
    for (size_t p = code.find(".json"); p != std::string::npos; p = code.find(".json", p + 1)) {
        const size_t a = code.find_last_of("\"'`", p), e = code.find_first_of("\"'`", p);
        if (a != std::string::npos && e != std::string::npos) add(data, code.substr(a + 1, e - a - 1));
    }
    const std::string l = low(code), host = pageUrl.substr(0, pageUrl.find('/', pageUrl.find("://") + 3));
    for (size_t p = l.find("<script"); p != std::string::npos; p = l.find("<script", p + 1)) {
        const size_t e = l.find('>', p), s = l.find("src=", p);
        if (s < e) add(scripts, quoted(s + 4, ""));
    }
    for (const std::string& s : scripts)
        if (s.compare(0, host.size() + 1, host + "/") == 0 && low(s).find("jquery") == std::string::npos && low(s).find("datatables") == std::string::npos && low(s).find("matomo") == std::string::npos)
            data.push_back(s);
    return data;
}

std::string languageName(const std::string& code) {
    static const std::map<std::string, const char*> names = {
        {"GER", "Deutsch"}, {"DEU", "Deutsch"}, {"DE", "Deutsch"}, {"ENG", "Englisch"}, {"EN", "Englisch"}, {"FRE", "Franz\xC3\xB6sisch"}, {"FRA", "Franz\xC3\xB6sisch"}, {"FR", "Franz\xC3\xB6sisch"},
        {"SPA", "Spanisch"}, {"ES", "Spanisch"}, {"ITA", "Italienisch"}, {"IT", "Italienisch"}, {"DUT", "Niederl\xC3\xA4ndisch"}, {"NLD", "Niederl\xC3\xA4ndisch"}, {"NL", "Niederl\xC3\xA4ndisch"}, {"POR", "Portugiesisch"}, {"PT", "Portugiesisch"},
        {"POL", "Polnisch"}, {"CZE", "Tschechisch"}, {"CES", "Tschechisch"}, {"DAN", "D\xC3\xA4nisch"}, {"SWE", "Schwedisch"}, {"NOR", "Norwegisch"}, {"FIN", "Finnisch"}, {"ICE", "Isl\xC3\xA4ndisch"}, {"ISL", "Isl\xC3\xA4ndisch"},
        {"CAT", "Katalanisch"}, {"BAQ", "Baskisch"}, {"EUS", "Baskisch"}, {"GLG", "Galicisch"}, {"TUR", "T\xC3\xBCrkisch"}, {"RUS", "Russisch"}, {"UKR", "Ukrainisch"}, {"JPN", "Japanisch"}, {"CHI", "Chinesisch"}, {"ZHO", "Chinesisch"}, {"KOR", "Koreanisch"},
        {"ARA", "Arabisch"}, {"HEB", "Hebr\xC3\xA4isch"}, {"PER", "Persisch"}, {"FAS", "Persisch"}, {"GRE", "Griechisch"}, {"ELL", "Griechisch"}, {"HUN", "Ungarisch"}, {"RUM", "Rum\xC3\xA4nisch"}, {"RON", "Rum\xC3\xA4nisch"}, {"SLV", "Slowenisch"},
        {"HRV", "Kroatisch"}, {"SRP", "Serbisch"}, {"BUL", "Bulgarisch"}, {"EST", "Estnisch"}, {"LAV", "Lettisch"}, {"LIT", "Litauisch"}, {"LTZ", "Luxemburgisch"}, {"WEL", "Walisisch"}, {"CYM", "Walisisch"}, {"GLE", "Irisch"}, {"EPO", "Esperanto"}};
    std::string c = code;
    for (char& x : c) x = static_cast<char>(std::toupper(static_cast<unsigned char>(x)));
    auto it = names.find(c);
    return it != names.end() ? it->second : code;
}

std::string mediaListToJson(const std::vector<MediaEntry>& list, std::time_t loaded) {
    json rows = json::array();
    for (const MediaEntry& e : list)
        rows.push_back({{"handle", e.handle}, {"name", e.name}, {"language", e.language}, {"software", e.software}, {"followers", e.followers}, {"last", static_cast<long long>(e.last)}});
    return json({{"loaded", static_cast<long long>(loaded)}, {"data", rows}}).dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<MediaEntry> mediaListFromJson(const std::string& text, std::time_t& loaded) {
    std::vector<MediaEntry> out;
    loaded = 0;
    json j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) return out;
    if (j.contains("loaded") && j["loaded"].is_number()) loaded = j["loaded"].get<long long>();
    auto text_ = [](const json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
    auto num = [](const json& o, const char* k) { return o.contains(k) && o[k].is_number() ? o[k].get<long long>() : 0LL; };
    for (const auto& o : j["data"]) {
        if (!o.is_object() || text_(o, "handle").empty()) continue;
        MediaEntry e;
        e.handle = text_(o, "handle");
        e.name = text_(o, "name");
        e.language = text_(o, "language");
        e.software = text_(o, "software");
        e.followers = static_cast<int>(num(o, "followers"));
        e.last = static_cast<std::time_t>(num(o, "last"));
        out.push_back(std::move(e));
    }
    return out;
}
