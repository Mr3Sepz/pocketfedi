// config.ini: simple INI file ([section] key=value, ; or # comments).
#pragma once

#include <map>
#include <string>

class Config {
public:
    bool load(const std::string& path, std::string& error);
    std::string get(const std::string& section, const std::string& key, const std::string& def = "") const;
    bool getBool(const std::string& section, const std::string& key, bool def) const;
    int getInt(const std::string& section, const std::string& key, int def) const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    bool hasSection(const std::string& section) const;

private:
    std::map<std::string, std::map<std::string, std::string>> data_;
};
