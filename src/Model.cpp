#include "Model.h"

#include <cctype>
#include <cstdlib>

const char* platformName(Platform p) {
    switch (p) {
    case Platform::Mastodon: return "Mastodon";
    case Platform::Bluesky: return "Bluesky";
    case Platform::Lemmy: return "Lemmy";
    case Platform::Pixelfed: return "Pixelfed";
    }
    return "?";
}

bool RichText::empty() const {
    for (const Block& b : blocks)
        for (const Span& s : b.spans)
            if (!s.text.empty()) return false;
    return true;
}

std::string RichText::plain() const {
    std::string out;
    for (const Block& b : blocks) {
        if (!out.empty()) out += "\n";
        if (b.kind == BlockKind::Quote) out += "> ";
        if (b.kind == BlockKind::ListItem) out += "* ";
        if (b.kind == BlockKind::Heading) out += "# ";
        for (const Span& s : b.spans) out += s.text;
    }
    return out;
}

std::string Post::key() const {
    std::string k = std::string(platformName(platform)) + ":" + id;
    if (!notifId.empty()) k += "#n" + notifId;
    return k;
}

namespace {
// Howard Hinnant's days_from_civil: no timegm() needed (not portable).
long long daysFromCivil(long long y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}
int num(const std::string& s, size_t pos, size_t len) {
    if (pos + len > s.size()) return -1;
    int v = 0;
    for (size_t i = pos; i < pos + len; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}
} // namespace

std::time_t parseIsoTime(const std::string& s) {
    // YYYY-MM-DDTHH:MM:SS
    int y = num(s, 0, 4), mo = num(s, 5, 2), d = num(s, 8, 2);
    int h = num(s, 11, 2), mi = num(s, 14, 2), se = num(s, 17, 2);
    if (y < 0 || mo < 1 || d < 1 || h < 0 || mi < 0 || se < 0) return 0;
    size_t i = 19;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    long long offset = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        int oh = num(s, i + 1, 2);
        int om = num(s, i + 4, 2);
        if (om < 0) om = num(s, i + 3, 2); // +0200
        if (oh >= 0 && om >= 0) offset = (oh * 3600 + om * 60) * (s[i] == '+' ? 1 : -1);
    }
    long long t = daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400LL +
                  h * 3600 + mi * 60 + se - offset;
    return static_cast<std::time_t>(t);
}
