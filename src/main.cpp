// pocketfedi - Mastodon, Pixelfed, Bluesky and Lemmy in one feed, for
// 640x480 Linux handhelds (Anbernic RG35XX SP & co).
#include "App.h"
#include "Config.h"
#include "Http.h"
#include "Platform.h"

#include <SDL.h>

#include <cstdio>
#include <cstring>
#include <string>

int runTests(const std::string& fixtures); // tests.cpp

namespace {
void usage() {
    std::puts(
        "pocketfedi [options]\n"
        "  --config FILE     config.ini (default: <base>/config.ini)\n"
        "  --base DIR        folder with fonts/ and cacert.pem (default: program folder)\n"
        "  --demo            offline demo data from <base>/fixtures\n"
        "  --fullscreen      fullscreen window (handheld)\n"
        "  --headless        no window (SDL dummy driver), for tests\n"
        "  --script STEPS    scripted input, e.g. \"idle,shot:feed,down*2,a,idle,shot:thread\"\n"
        "  --shots DIR       folder for screenshots of the script\n"
        "  --frames N        quit after N frames\n"
        "  --font-size N     font size for this run (tests; not saved)\n"
        "  --test            run parser self-tests and exit\n"
        "  --fetch URL       download URL once (network/TLS check) and exit");
}
} // namespace

int main(int argc, char** argv) {
    AppOptions opt;
#ifdef __ANDROID__
    opt.touch = true;
#endif
    bool demo = false, test = false;
    std::string fetchUrl;
    char* basePath = SDL_GetBasePath();
    opt.baseDir = basePath ? basePath : "./";
    SDL_free(basePath);
    while (!opt.baseDir.empty() && opt.baseDir.back() == '/') opt.baseDir.pop_back();
    if (opt.baseDir.empty()) opt.baseDir = ".";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--config") opt.configPath = next();
        else if (a == "--base") opt.baseDir = next();
        else if (a == "--demo") demo = true;
        else if (a == "--fullscreen") opt.fullscreen = true;
        else if (a == "--headless") opt.headless = true;
        else if (a == "--script") opt.script = next();
        else if (a == "--shots") opt.shotDir = next();
        else if (a == "--frames") opt.frames = std::atoi(next().c_str());
        else if (a == "--font-size") opt.fontSize = std::atoi(next().c_str());
        else if (a == "--with-state") opt.withState = true;
        else if (a == "--touch") opt.touch = true;
        else if (a == "--fake-system") platform::setFake(true);
        else if (a == "--size") {
            std::string v = next();
            std::sscanf(v.c_str(), "%dx%d@%f", &opt.winW, &opt.winH, &opt.density);
        } else if (a == "--hits") opt.hitsFile = next();
        else if (a == "--test") test = true;
        else if (a == "--fetch") fetchUrl = next();
        else if (a == "--help" || a == "-h") {
            usage();
            return 0;
        } else {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            usage();
            return 2;
        }
    }
    opt.fixturesDir = opt.baseDir + "/fixtures";
    if (test) return runTests(opt.fixturesDir);
    if (!fetchUrl.empty()) {
        http::init(opt.baseDir + "/cacert.pem", opt.fixturesDir, "pocketfedi/0.1");
        HttpResponse r = http::get(fetchUrl);
        std::printf("status %ld, %zu bytes%s%s\n", r.status, r.body.size(), r.error.empty() ? "" : ", error: ",
                    r.error.c_str());
        std::printf("%.300s\n", r.body.c_str());
        http::cleanup();
        return r.ok() ? 0 : 1;
    }
    if (opt.configPath.empty()) opt.configPath = opt.baseDir + "/config.ini";
    if (!demo) {
        Config c;
        std::string err;
        if (c.load(opt.configPath, err) && c.getBool("general", "demo", false)) demo = true;
    }
    opt.userConfigPath = opt.configPath;
    opt.demo = demo;
#ifdef POCKETFEDI_VERSION
    opt.version = POCKETFEDI_VERSION;
#endif
    if (demo) opt.configPath = opt.fixturesDir + "/demo.ini";
    App app(opt);
    return app.run();
}
