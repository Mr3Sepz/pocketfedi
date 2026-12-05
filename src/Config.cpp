#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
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
    data_[section][key] = value;
}

bool Config::hasSection(const std::string& section) const { return data_.count(section) > 0; }
