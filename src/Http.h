// HTTP(S) via libcurl, plus a demo transport that serves files from
// fixtures/ for "demo://host/path" URLs (offline tests, demo mode).
#pragma once

#include <atomic>
#include <ctime>
#include <string>
#include <vector>

struct HttpResponse {
    long status = 0;   // 0 = transport error
    std::string body;
    std::string error; // curl error text
    std::time_t serverDate = 0; // "Date:" header, for clock skew
    std::string link;           // "Link:" header (Mastodon paging)
    bool ok() const { return status >= 200 && status < 300; }
};

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::vector<std::string> headers; // "Name: value"
    std::string body;
    long timeoutSec = 20;
    size_t maxBytes = 32u << 20;
};

namespace http {

// Call once at start. caFile: PEM bundle (cacert.pem); fixturesDir for demo://.
void init(const std::string& caFile, const std::string& fixturesDir, const std::string& userAgent);
void cleanup();
// Ends running transfers quickly (at exit).
void abortAll();

HttpResponse perform(const HttpRequest& req);
HttpResponse get(const std::string& url, const std::vector<std::string>& headers = {});
HttpResponse postJson(const std::string& url, const std::string& json, const std::vector<std::string>& headers = {});

// POST/PUT/DELETE with a JSON body.
HttpResponse sendJson(const std::string& method, const std::string& url, const std::string& json,
                      const std::vector<std::string>& headers = {});
// Multipart form: text fields plus one file.
HttpResponse postFile(const std::string& url, const std::vector<std::pair<std::string, std::string>>& fields,
                      const std::string& fileField, const std::string& fileName, const std::string& mime,
                      const std::string& bytes, const std::vector<std::string>& headers = {});

std::string urlEncode(const std::string& s);

// Seconds the device clock is behind the servers (median of seen Date headers).
long clockOffset();

// Number of requests in flight / done (status line).
extern std::atomic<int> active;
extern std::atomic<long long> bytesLoaded;
extern std::atomic<int> apiRequests; // API calls (not images) since start

} // namespace http
