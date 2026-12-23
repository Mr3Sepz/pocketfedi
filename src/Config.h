// config.ini: simple INI file ([section] key=value, ; or # comments).
#pragma once

#include <map>
#include <string>
#include <vector>

class Config {
public:
    bool load(const std::string& path, std::string& error);
    std::string get(const std::string& section, const std::string& key, const std::string& def = "") const;
    bool getBool(const std::string& section, const std::string& key, bool def) const;
    int getInt(const std::string& section, const std::string& key, int def) const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    void erase(const std::string& section);
    void eraseKey(const std::string& section, const std::string& key);
    // Writes all sections (atomically, readable only by the owner).
    bool save(const std::string& path, const std::string& headline, std::string& error) const;
    bool hasSection(const std::string& section) const;
    // Section names in file order (lower case).
    const std::vector<std::string>& sections() const { return order_; }

private:
    std::map<std::string, std::map<std::string, std::string>> data_;
    std::vector<std::string> order_;
};
