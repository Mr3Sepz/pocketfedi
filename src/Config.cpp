#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <fstream>

namespace {
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

bool Config::load(const std::string& path, std::string& error) {
    std::ifstream f(path);
    if (!f) {
        error = "config.ini nicht gefunden: " + path;
        return false;
    }
    std::string line, section;
    int n = 0;
    while (std::getline(f, line)) {
        ++n;
        if (n == 1 && line.size() >= 3 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3); // BOM
        std::string t = trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t[0] == '[') {
            size_t e = t.find(']');
            section = lower(trim(t.substr(1, e == std::string::npos ? std::string::npos : e - 1)));
            if (std::find(order_.begin(), order_.end(), section) == order_.end()) order_.push_back(section);
            data_[section]; // keep empty sections visible
            continue;
        }
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lower(trim(t.substr(0, eq)));
        std::string value = trim(t.substr(eq + 1));
        if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                                  (value.front() == '\'' && value.back() == '\'')))
            value = value.substr(1, value.size() - 2);
        data_[section][key] = value;
    }
    return true;
}

std::string Config::get(const std::string& section, const std::string& key, const std::string& def) const {
    auto s = data_.find(section);
    if (s == data_.end()) return def;
    auto k = s->second.find(key);
    return k == s->second.end() ? def : k->second;
}

bool Config::getBool(const std::string& section, const std::string& key, bool def) const {
    std::string v = lower(get(section, key));
    if (v.empty()) return def;
    return v == "1" || v == "true" || v == "yes" || v == "ja" || v == "on";
}

int Config::getInt(const std::string& section, const std::string& key, int def) const {
    std::string v = get(section, key);
    if (v.empty()) return def;
    return std::atoi(v.c_str());
}

void Config::set(const std::string& section, const std::string& key, const std::string& value) {
    if (!data_.count(section)) order_.push_back(section);
    // One line per value.
    std::string v = value;
    v.erase(std::remove_if(v.begin(), v.end(), [](char c) { return c == '\n' || c == '\r'; }), v.end());
    data_[section][key] = v;
}

void Config::erase(const std::string& section) {
    data_.erase(section);
    order_.erase(std::remove(order_.begin(), order_.end(), section), order_.end());
}

void Config::eraseKey(const std::string& section, const std::string& key) {
    auto s = data_.find(section);
    if (s != data_.end()) s->second.erase(key);
}

bool Config::save(const std::string& path, const std::string& headline, std::string& error) const {
    std::string tmp = path + ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    FILE* f = fd >= 0 ? ::fdopen(fd, "w") : nullptr;
    if (!f) {
        error = "kann nicht schreiben: " + path;
        return false;
    }
    std::fprintf(f, "%s\n", headline.c_str());
    for (const std::string& sec : order_) {
        auto it = data_.find(sec);
        if (it == data_.end()) continue;
        std::fprintf(f, "\n[%s]\n", sec.c_str());
        for (const auto& kv : it->second) {
            // Values with quotes or spaces at the ends stay intact through load().
            bool quote = !kv.second.empty() && (std::isspace(static_cast<unsigned char>(kv.second.front())) ||
                                                std::isspace(static_cast<unsigned char>(kv.second.back())) ||
                                                kv.second.front() == '"' || kv.second.front() == '\'');
            std::fprintf(f, quote ? "%s = \"%s\"\n" : "%s = %s\n", kv.first.c_str(), kv.second.c_str());
        }
    }
    bool ok = std::fflush(f) == 0;
    ok = std::fclose(f) == 0 && ok;
    if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
        error = "kann nicht schreiben: " + path;
        return false;
    }
    return true;
}

bool Config::hasSection(const std::string& section) const { return data_.count(section) > 0; }
