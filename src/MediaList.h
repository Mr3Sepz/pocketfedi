// The list "Media in the Fediverse" by Martin Holland (fingolas.eu): reads
// the web page, the data file behind it, or pasted handles. No network here.
#pragma once

#include <ctime>
#include <string>
#include <vector>

struct MediaEntry {
    std::string handle; // "@user@host"
    std::string name, language, software; // language: "GER", "ENG" ...
    int followers = 0;
    std::time_t last = 0; // latest post
};

// Everything that can be read from a page (table or data inside), a JSON
// file, a CSV or a plain text with handles.
std::vector<MediaEntry> parseMediaList(const std::string& body);

// Where the page loads its table from (data files first, then its own
// scripts), as full addresses.
std::vector<std::string> mediaDataUrls(const std::string& page, const std::string& pageUrl);

// "GER" -> "Deutsch"; unknown codes stay as they are.
std::string languageName(const std::string& code);

// For the copy on the device.
std::string mediaListToJson(const std::vector<MediaEntry>& list, std::time_t loaded);
std::vector<MediaEntry> mediaListFromJson(const std::string& text, std::time_t& loaded);
