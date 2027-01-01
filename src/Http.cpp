#include "Http.h"

#include <curl/curl.h>
#ifdef CURL_STATICLIB // our own mbedTLS
#include <mbedtls/build_info.h>
#ifndef MBEDTLS_THREADING_C
#error "mbedTLS needs MBEDTLS_THREADING_C: several threads load at once"
#endif
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace http {

std::atomic<int> active{0};
std::atomic<long long> bytesLoaded{0};
std::atomic<int> apiRequests{0};

namespace {
std::string g_ca, g_fixtures, g_agent;
std::atomic<bool> g_abort{false};
std::mutex g_clockMutex;
std::vector<long> g_offsets;

struct Sink {
    std::string* body;
    size_t max;
    bool tooBig = false;
};

size_t onData(char* ptr, size_t size, size_t n, void* user) {
    Sink* s = static_cast<Sink*>(user);
    size_t len = size * n;
    if (s->body->size() + len > s->max) {
        s->tooBig = true;
        return 0;
    }
    s->body->append(ptr, len);
    bytesLoaded += static_cast<long long>(len);
    return len;
}

size_t onHeader(char* ptr, size_t size, size_t n, void* user) {
    size_t len = size * n;
    HttpResponse* r = static_cast<HttpResponse*>(user);
    if (len > 5 && strncasecmp(ptr, "date:", 5) == 0) {
        std::string v(ptr + 5, len - 5);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
        time_t t = curl_getdate(v.c_str(), nullptr);
        if (t > 0) r->serverDate = t;
    } else if (len > 5 && strncasecmp(ptr, "link:", 5) == 0) {
        r->link.assign(ptr + 5, len - 5);
        while (!r->link.empty() && (r->link.back() == '\r' || r->link.back() == '\n')) r->link.pop_back();
    }
    return len;
}

void noteServerTime(std::time_t server) {
    if (server <= 0) return;
    long off = static_cast<long>(server - std::time(nullptr));
    std::lock_guard<std::mutex> lock(g_clockMutex);
    g_offsets.push_back(off);
    if (g_offsets.size() > 15) g_offsets.erase(g_offsets.begin());
}

HttpResponse demo(const HttpRequest& req) {
    HttpResponse r;
    // demo://host/path?query -> fixtures/host/path(.json)
    std::string rest = req.url.substr(7);
    size_t q = rest.find('?');
    std::string query = q == std::string::npos ? "" : rest.substr(q + 1);
    if (q != std::string::npos) rest = rest.substr(0, q);
    // Pagination requests: no second page in the demo data.
    for (const char* p : {"max_id=", "cursor=", "page_cursor=", "page=2"}) {
        if (query.find(p) != std::string::npos) {
            r.status = 200;
            r.body = rest.find("bluesky") != std::string::npos ? "{\"feed\":[]}"
                     : rest.find("lemmy") != std::string::npos ? "{\"posts\":[]}" : "[]";
            return r;
        }
    }
    std::string path = g_fixtures + "/" + rest;
    bool hasExt = false;
    for (const char* ext : {".json", ".png", ".jpg", ".jpeg", ".gif", ".webp"}) {
        size_t n = std::strlen(ext);
        if (path.size() > n && path.compare(path.size() - n, n, ext) == 0) hasExt = true;
    }
    std::ifstream f;
    // Per-item fixtures: "?post_id=7" -> path_7.json, "?uri=at://.../rkey" -> path_rkey.json
    for (const char* key : {"post_id=", "uri=", "id="}) {
        size_t k = query.find(key);
        if (k == std::string::npos || f.is_open()) continue;
        if (k > 0 && query[k - 1] != '&') continue;
        std::string v = query.substr(k + std::strlen(key));
        v = v.substr(0, v.find('&'));
        size_t enc = v.rfind("%2F"), sl = v.rfind('/');
        if (enc != std::string::npos && (sl == std::string::npos || enc > sl)) v = v.substr(enc + 3);
        else if (sl != std::string::npos) v = v.substr(sl + 1);
        f.open(path + "_" + v + ".json", std::ios::binary);
        if (f) path += "_" + v + ".json";
    }
    if (!f.is_open()) {
        if (!hasExt) path += ".json";
        f.open(path, std::ios::binary);
    }
    if (!f && req.method != "GET") { // likes, boosts, votes: pretend success
        r.status = 200;
        r.body = "{}";
        return r;
    }
    if (!f) {
        r.status = 404;
        r.body = "{\"error\":\"not in demo data\"}";
        return r;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    r.body = ss.str();
    r.status = 200;
    bytesLoaded += static_cast<long long>(r.body.size());
    // Simulate a little latency so loading states are visible.
    std::this_thread::sleep_for(std::chrono::milliseconds(path.find("/img/") != std::string::npos ? 40 : 120));
    return r;
}
} // namespace

void init(const std::string& caFile, const std::string& fixturesDir, const std::string& userAgent) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_abort = false; // Android can start the program twice in one process
    g_ca = caFile;
    g_fixtures = fixturesDir;
    g_agent = userAgent;
}

void abortAll() { g_abort = true; }

void cleanup() { curl_global_cleanup(); }

HttpResponse perform(const HttpRequest& req) {
    struct Guard {
        Guard() { ++active; }
        ~Guard() { --active; }
    } guard;
    if (req.url.compare(0, 7, "demo://") == 0) return demo(req);

    HttpResponse r;
    CURL* c = curl_easy_init();
    if (!c) {
        r.error = "curl_easy_init";
        return r;
    }
    Sink sink{&r.body, req.maxBytes};
    curl_slist* hdrs = nullptr;
    for (const std::string& h : req.headers) hdrs = curl_slist_append(hdrs, h.c_str());
    curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, req.timeoutSec);
    curl_easy_setopt(c, CURLOPT_USERAGENT, g_agent.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, onHeader);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &r);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, ""); // whatever this curl supports
    if (!g_ca.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, g_ca.c_str());
    if (hdrs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    if (req.method == "POST") {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    } else if (req.method != "GET") {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, req.method.c_str());
        if (!req.body.empty()) {
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
            curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
        }
    }
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION,
                     +[](void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int { return g_abort ? 1 : 0; });
    CURLcode rc = CURLE_OK;
    for (int attempt = 0;; ++attempt) {
        rc = curl_easy_perform(c);
        // Connection lost: try again. What is sent only if nothing of it has
        // left yet, so that no post is made twice.
        const bool get = req.method == "GET";
        const bool lost = rc == CURLE_SSL_CONNECT_ERROR || (get && !sink.tooBig && (rc == CURLE_RECV_ERROR || rc == CURLE_SEND_ERROR || rc == CURLE_GOT_NOTHING || rc == CURLE_PARTIAL_FILE));
        if (!lost || attempt >= 2) break;
        const size_t host = req.url.find("://");
        std::fprintf(stderr, "again: %s, %s\n", curl_easy_strerror(rc), host == std::string::npos ? "" : req.url.substr(host + 3, req.url.find('/', host + 3) - host - 3).c_str());
        for (int i = 0; i < (attempt ? 12 : 3) && !g_abort; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (g_abort) break;
        r = HttpResponse();
    }
    if (rc != CURLE_OK) {
        r.error = sink.tooBig ? "Datei zu groß" : curl_easy_strerror(rc);
        if (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE)
            r.error = "Verschlüsselte Verbindung abgelehnt - stimmen Datum und Uhrzeit des Geräts?";
        else if (rc == CURLE_COULDNT_RESOLVE_HOST) r.error = "Server nicht gefunden (Internetverbindung? Adresse?)";
        else if (rc == CURLE_COULDNT_CONNECT) r.error = "Server nicht erreichbar";
        else if (rc == CURLE_SSL_CONNECT_ERROR) r.error = "Sichere Verbindung fehlgeschlagen";
        else if (rc == CURLE_RECV_ERROR || rc == CURLE_SEND_ERROR || rc == CURLE_GOT_NOTHING || rc == CURLE_PARTIAL_FILE) r.error = "Verbindung unterbrochen";
        else if (rc == CURLE_OPERATION_TIMEDOUT) r.error = "Zeitüberschreitung - Server antwortet nicht";
    } else {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    }
    noteServerTime(r.serverDate);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    return r;
}

HttpResponse get(const std::string& url, const std::vector<std::string>& headers) {
    ++apiRequests;
    HttpRequest req;
    req.url = url;
    req.headers = headers;
    req.headers.push_back("Accept: application/json");
    return perform(req);
}

HttpResponse postJson(const std::string& url, const std::string& json, const std::vector<std::string>& headers) {
    return sendJson("POST", url, json, headers);
}

HttpResponse postFile(const std::string& url, const std::vector<std::pair<std::string, std::string>>& fields,
                      const std::string& fileField, const std::string& fileName, const std::string& mime,
                      const std::string& bytes, const std::vector<std::string>& headers) {
    ++apiRequests;
    static std::atomic<unsigned> n{0};
    std::string b = "----pocketfedi" + std::to_string(std::time(nullptr)) + "x" + std::to_string(++n);
    HttpRequest req;
    req.method = "POST";
    req.url = url;
    req.timeoutSec = 120;
    for (const auto& f : fields)
        req.body += "--" + b + "\r\nContent-Disposition: form-data; name=\"" + f.first + "\"\r\n\r\n" + f.second + "\r\n";
    req.body += "--" + b + "\r\nContent-Disposition: form-data; name=\"" + fileField + "\"; filename=\"" + fileName +
                "\"\r\nContent-Type: " + mime + "\r\n\r\n";
    req.body += bytes;
    req.body += "\r\n--" + b + "--\r\n";
    req.headers = headers;
    req.headers.push_back("Content-Type: multipart/form-data; boundary=" + b);
    req.headers.push_back("Accept: application/json");
    return perform(req);
}

HttpResponse sendJson(const std::string& method, const std::string& url, const std::string& json,
                      const std::vector<std::string>& headers) {
    ++apiRequests;
    HttpRequest req;
    req.method = method;
    req.url = url;
    req.body = json;
    req.headers = headers;
    req.headers.push_back("Content-Type: application/json");
    req.headers.push_back("Accept: application/json");
    return perform(req);
}

std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

long clockOffset() {
    std::lock_guard<std::mutex> lock(g_clockMutex);
    if (g_offsets.empty()) return 0;
    std::vector<long> v = g_offsets;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

} // namespace http
