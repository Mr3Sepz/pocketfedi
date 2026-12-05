#include "App.h"

#include "Http.h"
#include "UiConst.h"

#include <stb/stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>

using namespace ui;

App::App(AppOptions opt) : opt_(std::move(opt)) {}

App::~App() {
    if (jobs_) jobs_->stop();
    images_.reset();
    text_.reset();
    for (SDL_GameController* c : pads_) SDL_GameControllerClose(c);
    if (screen_) SDL_DestroyTexture(screen_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
    http::cleanup();
}

// =================================================================== setup

bool App::initSdl() {
    if (opt_.headless) SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    Uint32 wflags = SDL_WINDOW_SHOWN;
    if (opt_.fullscreen) wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    window_ = SDL_CreateWindow("pocketfedi", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, wflags);
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return false;
    }
    Uint32 rflags = opt_.headless ? (SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE)
                                  : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    renderer_ = SDL_CreateRenderer(window_, -1, rflags);
    if (!renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_TARGETTEXTURE);
    if (!renderer_) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return false;
    }
    SDL_RendererInfo info;
    SDL_GetRendererInfo(renderer_, &info);
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(renderer_, &ow, &oh);
    std::fprintf(stderr, "renderer: %s, output %dx%d, max texture %dx%d\n", info.name, ow, oh,
                 info.max_texture_width, info.max_texture_height);
    screen_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, W, H);
    if (!screen_) {
        std::fprintf(stderr, "render target: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        if (SDL_IsGameController(i))
            if (SDL_GameController* c = SDL_GameControllerOpen(i)) pads_.push_back(c);
    SDL_ShowCursor(SDL_DISABLE);
    return true;
}

void App::startSources() {
    std::string err;
    if (!cfg_.load(opt_.configPath, err)) {
        warnings_.push_back(err);
        return;
    }
    // Display settings: config.ini (in demo mode the user's, not demo.ini),
    // then settings.ini, which the menu writes.
    Config display = cfg_;
    if (!opt_.userConfigPath.empty() && opt_.userConfigPath != opt_.configPath) {
        Config user;
        std::string ignored;
        if (user.load(opt_.userConfigPath, ignored)) display = user;
    }
    fs_ = std::clamp(display.getInt("general", "font_size", 19), 12, 26);
    showSensitive_ = display.getBool("general", "show_sensitive", false);
    Config saved;
    std::string ignored;
    if (saved.load(opt_.baseDir + "/settings.ini", ignored)) {
        fs_ = std::clamp(saved.getInt("display", "font_size", fs_), 12, 26);
        showSensitive_ = saved.getBool("display", "show_sensitive", showSensitive_);
        volume_ = std::clamp(saved.getInt("display", "volume", volume_), 0, 130);
    }
    savedFs_ = fs_;
    if (opt_.fontSize > 0) fs_ = std::clamp(opt_.fontSize, 12, 26);
    VideoPlayer::configure(display.getBool("video", "fast", true), display.getBool("video", "cpu_boost", true));
    auto list = createSources(cfg_, warnings_);
    for (auto& s : list) {
        SourceState st;
        st.src = std::move(s);
        sources_.push_back(std::move(st));
    }
    for (const std::string& w : warnings_) std::fprintf(stderr, "config: %s\n", w.c_str());
    for (const SourceState& s : sources_)
        std::fprintf(stderr, "Quelle: %s %s [%s]\n", platformName(s.src->platform()), s.src->displayName().c_str(),
                     s.src->section.c_str());
    buildFilters();
    if (sources_.empty()) std::fprintf(stderr, "Keine Quellen: [mastodon]/[bluesky]/[lemmy] in config.ini pr\xC3\xBC" "fen\n");
}

// =============================================================== feed data

void App::refresh() {
    // At most one full reload every 10 seconds (SELECT can be pressed fast).
    if (lastRefreshMs_ != 0 && nowMs_ - lastRefreshMs_ < 10000) {
        toast("Bitte kurz warten \xE2\x80\xA6");
        return;
    }
    lastRefreshMs_ = nowMs_ == 0 ? 1 : nowMs_;
    limitToastShown_ = false;
    for (size_t i = 0; i < sources_.size(); ++i) {
        SourceState& s = sources_[i];
        if (s.loading) continue;
        s.loading = true;
        s.lastRequestMs = nowMs_;
        s.everRequested = true;
        Source* src = s.src.get();
        Platform plat = src->platform();
        jobs_->api([this, src, plat, i]() {
            auto res = std::make_shared<FetchResult>(src->fetch(true));
            jobs_->runOnMain([this, res, plat, i]() {
                SourceState& st = sources_[i];
                st.loading = false;
                st.error = res->error;
                st.end = res->end;
                if (!res->error.empty()) {
                    toast(std::string(platformName(plat)) + ": " + res->error);
                    std::fprintf(stderr, "%s: %s\n", platformName(plat), res->error.c_str());
                    return;
                }
                st.lastOk = std::time(nullptr);
                std::fprintf(stderr, "%s (%s): %zu Beitr\xC3\xA4ge geladen\n", platformName(plat),
                             st.src->displayName().c_str(), res->posts.size());
                if (res->posts.empty()) {
                    std::string hint = plat == Platform::Lemmy     ? " (keine Communities abonniert? listing = All probieren)"
                                       : plat == Platform::Bluesky ? " (folgst du jemandem? feed = discover probieren)"
                                                                   : "";
                    st.error.clear();
                    toast(std::string(platformName(plat)) + ": Timeline leer" + hint);
                    std::fprintf(stderr, "%s: Timeline leer%s\n", platformName(plat), hint.c_str());
                }
                mergePosts(plat, std::move(res->posts), true, static_cast<int>(i));
            });
        });
    }
}

void App::loadMore() {
    // The feed keeps at most max_posts posts. Older pages are not requested
    // beyond that (otherwise new pages would be cut off again right away and
    // requested over and over).
    if (all_.size() >= maxPosts()) {
        if (!limitToastShown_) toast("Feed-Ende: max_posts erreicht (SELECT l\xC3\xA4" "dt neu)");
        limitToastShown_ = true;
        return;
    }
    for (size_t i = 0; i < sources_.size(); ++i) {
        SourceState& s = sources_[i];
        if (s.loading || s.end || !s.error.empty()) continue;
        if (!filterMatchesSource(static_cast<int>(i))) continue;
        // At most one page per source every 3 seconds.
        if (s.everRequested && nowMs_ - s.lastRequestMs < 3000) continue;
        s.loading = true;
        s.lastRequestMs = nowMs_;
        s.everRequested = true;
        Source* src = s.src.get();
        Platform plat = src->platform();
        jobs_->api([this, src, plat, i]() {
            auto res = std::make_shared<FetchResult>(src->fetch(false));
            jobs_->runOnMain([this, res, plat, i]() {
                SourceState& st = sources_[i];
                st.loading = false;
                st.end = res->end || res->posts.empty();
                if (!res->error.empty()) {
                    st.error = res->error;
                    toast(std::string(platformName(plat)) + ": " + res->error);
                    return;
                }
                mergePosts(plat, std::move(res->posts), false, static_cast<int>(i));
            });
        });
    }
}

size_t App::maxPosts() const {
    return static_cast<size_t>(std::clamp(cfg_.getInt("general", "max_posts", 600), 100, 3000));
}

void App::mergePosts(Platform, std::vector<PostPtr> posts, bool reset, int sourceIndex) {
    for (PostPtr& p : posts) stamp(p, sourceIndex);
    std::string selKey = (feed_.sel < static_cast<int>(feed_.items.size())) ? feed_.items[feed_.sel]->key() : "";
    std::unordered_map<std::string, size_t> index;
    for (size_t i = 0; i < all_.size(); ++i) index[all_[i]->key()] = i;
    for (PostPtr& p : posts) {
        auto it = index.find(p->key());
        if (it != index.end()) {
            // keep the feed position of the first sighting, refresh the data
            std::time_t st = all_[it->second]->sortTime;
            p->sortTime = std::max(p->sortTime, st);
            all_[it->second] = p;
        } else {
            index[p->key()] = all_.size();
            all_.push_back(p);
        }
    }
    std::stable_sort(all_.begin(), all_.end(),
                     [](const PostPtr& a, const PostPtr& b) { return a->sortTime > b->sortTime; });
    // Only a reload trims the feed; pages loaded by scrolling are kept (see loadMore).
    if (reset && all_.size() > maxPosts()) all_.resize(maxPosts());
    for (SourceState& st : sources_) st.count = 0;
    for (const PostPtr& p : all_)
        if (p->source >= 0 && p->source < static_cast<int>(sources_.size())) ++sources_[p->source].count;
    cardCache_.clear();
    rebuildVisible();
    if (!selKey.empty()) {
        for (size_t i = 0; i < feed_.items.size(); ++i) {
            if (feed_.items[i]->key() == selKey) {
                feed_.sel = static_cast<int>(i);
                break;
            }
        }
    }
    // First load without a saved position: stay at the newest post while the
    // other accounts are still arriving.
    if (initialPhase_ && !userMoved_ && !restorePending_) {
        feed_.sel = 0;
        feed_.y = feed_.target = LIST_TOP;
    }
    tryRestore();
    bool loading = false;
    for (const SourceState& st : sources_) loading |= st.loading;
    if (!loading) initialPhase_ = false;
}

void App::loadState() {
    // Scripted test runs start at the top unless asked otherwise.
    if (!opt_.script.empty() && !opt_.withState) return;
    Config st;
    std::string err;
    if (!st.load(opt_.baseDir + "/state.ini", err)) return;
    savedKey_ = st.get("feed", "key");
    seenTime_ = static_cast<std::time_t>(std::atoll(st.get("feed", "seen").c_str()));
    restorePending_ = !savedKey_.empty() || seenTime_ > 0;
}

void App::saveState() {
    if (feed_.items.empty() || (!opt_.script.empty() && !opt_.withState)) return;
    std::string key = feed_.items[std::clamp(feed_.sel, 0, static_cast<int>(feed_.items.size()) - 1)]->key();
    std::string path = opt_.baseDir + "/state.ini";
    FILE* f = std::fopen((path + ".tmp").c_str(), "w");
    if (!f) return;
    std::fprintf(f, "; reading position, written by pocketfedi\n[feed]\nkey = %s\nseen = %lld\n", key.c_str(),
                 static_cast<long long>(seenTime_));
    std::fclose(f);
    std::rename((path + ".tmp").c_str(), path.c_str());
    lastSavedKey_ = key;
}

// After the first pages arrived: jump to the post read last time (or the
// first one older than what was seen). Stops as soon as the user moves.
void App::tryRestore() {
    if (!restorePending_ || userMoved_ || feed_.items.empty()) return;
    int target = -1;
    for (size_t i = 0; i < feed_.items.size(); ++i)
        if (feed_.items[i]->key() == savedKey_) target = static_cast<int>(i);
    if (target < 0 && seenTime_ > 0)
        for (size_t i = 0; i < feed_.items.size() && target < 0; ++i)
            if (feed_.items[i]->sortTime <= seenTime_) target = static_cast<int>(i);
    bool loading = false;
    for (const SourceState& s : sources_) loading |= s.loading;
    if (target >= 0) {
        feed_.sel = target;
        feed_.y = feed_.target = LIST_TOP;
    }
    if (!loading) {
        restorePending_ = false;
        int n = newCount();
        if (n > 0) toast(std::to_string(n) + (n == 1 ? " neuer Beitrag" : " neue Beitr\xC3\xA4ge") + " \xE2\x96\xB2", 3000);
    }
}

int App::newCount() const {
    if (seenTime_ <= 0) return 0;
    int n = 0;
    for (const PostPtr& p : feed_.items)
        if (p->sortTime > seenTime_) ++n;
    return n;
}

void App::buildFilters() {
    filters_.clear();
    filters_.push_back({"Alle", -1, -1});
    for (int p = 0; p < kPlatformCount; ++p) {
        std::vector<int> idx;
        for (size_t i = 0; i < sources_.size(); ++i)
            if (static_cast<int>(sources_[i].src->platform()) == p) idx.push_back(static_cast<int>(i));
        if (idx.empty()) continue;
        filters_.push_back({platformName(static_cast<Platform>(p)), p, -1});
        if (idx.size() > 1)
            for (int i : idx)
                filters_.push_back({std::string(platformName(static_cast<Platform>(p))) + ": " +
                                        sources_[i].src->displayName(),
                                    p, i});
    }
    filter_ = 0;
}

bool App::filterMatches(const Post& p) const {
    if (filters_.empty()) return true;
    const FilterOption& f = filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)];
    if (f.source >= 0) return p.source == f.source;
    return f.platform < 0 || static_cast<int>(p.platform) == f.platform;
}

bool App::filterMatchesSource(int source) const {
    if (filters_.empty()) return true;
    const FilterOption& f = filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)];
    if (f.source >= 0) return source == f.source;
    return f.platform < 0 || static_cast<int>(sources_[source].src->platform()) == f.platform;
}

std::string App::filterName() const {
    if (filters_.empty()) return "Alle";
    return filters_[std::clamp(filter_, 0, static_cast<int>(filters_.size()) - 1)].label;
}

void App::cycleFilter(int d) {
    int n = static_cast<int>(filters_.size());
    if (n == 0) return;
    filter_ = (filter_ + d + n) % n;
    rebuildVisible();
    feed_.sel = 0;
    feed_.y = feed_.target = LIST_TOP;
    views_.clear();
}

void App::rebuildVisible() {
    feed_.items.clear();
    for (const PostPtr& p : all_)
        if (filterMatches(*p)) feed_.items.push_back(p);
    feed_.modes.assign(feed_.items.size(), CardMode::Feed);
    feed_.sel = std::clamp(feed_.sel, 0, std::max(0, static_cast<int>(feed_.items.size()) - 1));
}

void App::openThread(const PostPtr& p) {
    auto tv = std::make_unique<ListView>();
    tv->kind = ViewKind::Thread;
    tv->post = p;
    tv->title = p->title.empty() ? "Thread" : p->title;
    tv->list.items = {p};
    tv->list.modes = {CardMode::Detail};
    tv->list.y = tv->list.target = LIST_TOP;
    ListView* raw = tv.get();
    views_.push_back(std::move(tv));
    int si = sourceFor(*p);
    if (si < 0) {
        raw->loading = false;
        return;
    }
    Source* src = sources_[si].src.get();
    Post copy = *p;
    jobs_->api([this, src, copy, raw, si]() {
        auto res = std::make_shared<ThreadResult>(src->thread(copy));
        jobs_->runOnMain([this, res, raw, si]() {
            if (!viewAlive(raw)) return;
            raw->loading = false;
            raw->error = res->error;
            if (!res->error.empty()) toast(res->error);
            if (!res->thread.root) return;
            CardList& l = raw->list;
            PostPtr root = res->thread.root;
            if (root->boostedBy.empty()) {
                root->boostedBy = raw->post->boostedBy;
                root->boostedById = raw->post->boostedById;
            }
            stamp(root, si);
            l.items.clear();
            l.modes.clear();
            for (auto& a : res->thread.ancestors) {
                stamp(a, si);
                l.items.push_back(a);
                l.modes.push_back(CardMode::Compact);
            }
            int rootIndex = static_cast<int>(l.items.size());
            l.items.push_back(root);
            l.modes.push_back(CardMode::Detail);
            for (auto& r : res->thread.replies) {
                stamp(r, si);
                l.items.push_back(r);
                l.modes.push_back(CardMode::Detail);
            }
            // Keep the root where it is on screen.
            if (l.sel == 0) l.sel = rootIndex;
            raw->post = root;
            cardCache_.clear();
        });
    });
}

// =================================================================== input

bool App::repeat(Btn b) const {
    int i = static_cast<int>(b);
    if (pressed_[i]) return true;
    int f = heldFrames_[i];
    return f > 16 && (f - 16) % 4 == 0;
}

void App::pollEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: quit_ = true; break;
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            bool d = e.type == SDL_KEYDOWN;
            Btn b = Btn::Count;
            switch (e.key.keysym.sym) {
            case SDLK_UP: b = Btn::Up; break;
            case SDLK_DOWN: b = Btn::Down; break;
            case SDLK_LEFT: b = Btn::Left; break;
            case SDLK_RIGHT: b = Btn::Right; break;
            case SDLK_RETURN:
            case SDLK_SPACE:
            case SDLK_a: b = Btn::A; break;
            case SDLK_ESCAPE:
            case SDLK_BACKSPACE:
            case SDLK_b: b = Btn::B; break;
            case SDLK_x: b = Btn::X; break;
            case SDLK_y: b = Btn::Y; break;
            case SDLK_q:
            case SDLK_PAGEUP: b = Btn::L1; break;
            case SDLK_w:
            case SDLK_PAGEDOWN: b = Btn::R1; break;
            case SDLK_s: b = Btn::Start; break;
            case SDLK_TAB:
            case SDLK_r: b = Btn::Select; break;
            case SDLK_F12: quit_ = d ? true : quit_; break;
            default: break;
            }
            if (b != Btn::Count) kbd_[static_cast<int>(b)] = d;
            break;
        }
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            bool d = e.type == SDL_CONTROLLERBUTTONDOWN;
            Btn b = Btn::Count;
            switch (e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: b = Btn::Up; break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: b = Btn::Down; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: b = Btn::Left; break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: b = Btn::Right; break;
            case SDL_CONTROLLER_BUTTON_A: b = Btn::A; break;
            case SDL_CONTROLLER_BUTTON_B: b = Btn::B; break;
            case SDL_CONTROLLER_BUTTON_X: b = Btn::X; break;
            case SDL_CONTROLLER_BUTTON_Y: b = Btn::Y; break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: b = Btn::L1; break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: b = Btn::R1; break;
            case SDL_CONTROLLER_BUTTON_START: b = Btn::Start; break;
            case SDL_CONTROLLER_BUTTON_BACK: b = Btn::Select; break;
            case SDL_CONTROLLER_BUTTON_GUIDE: b = Btn::Menu; break;
            default: break;
            }
            if (b != Btn::Count) pad_[static_cast<int>(b)] = d;
            break;
        }
        case SDL_CONTROLLERAXISMOTION: {
            // L2/R2 as page keys, left stick as d-pad.
            int v = e.caxis.value;
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) pad_[static_cast<int>(Btn::L2)] = v > 16000;
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) pad_[static_cast<int>(Btn::R2)] = v > 16000;
            break;
        }
        case SDL_CONTROLLERDEVICEADDED:
            if (SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which)) pads_.push_back(c);
            break;
        default: break;
        }
    }
    std::memcpy(prevDown_, down_, sizeof down_);
    for (int i = 0; i < static_cast<int>(Btn::Count); ++i) {
        down_[i] = kbd_[i] || pad_[i] || scriptBtn_[i];
        pressed_[i] = down_[i] && !prevDown_[i];
        heldFrames_[i] = down_[i] ? heldFrames_[i] + 1 : 0;
    }
    if (held(Btn::Select) && held(Btn::Start)) quit_ = true;
    if (pressed(Btn::Menu)) quit_ = true;
}

void App::scriptStep() {
    std::memset(scriptBtn_, 0, sizeof scriptBtn_);
    if (script_.empty() || scriptPos_ >= script_.size()) return;
    if (scriptWait_ > 0) {
        --scriptWait_;
        return;
    }
    const std::string& t = script_[scriptPos_];
    if (t == "idle") {
        bool idle = jobs_->idle() && http::active == 0 && images_->pending() == 0;
        idleFrames_ = idle ? idleFrames_ + 1 : 0;
        if (idleFrames_ < 4 && scriptWait_ > -600) {
            --scriptWait_; // negative: counts frames spent waiting (max 10 s)
            if (scriptWait_ <= -600) scriptWait_ = 0;
            else return;
        }
        scriptWait_ = 0;
        idleFrames_ = 0;
        ++scriptPos_;
        return;
    }
    ++scriptPos_;
    if (t.compare(0, 5, "wait:") == 0) {
        scriptWait_ = std::atoi(t.c_str() + 5);
        return;
    }
    if (t.compare(0, 5, "shot:") == 0) {
        screenshot(t.substr(5));
        return;
    }
    if (t == "quit") {
        quit_ = true;
        return;
    }
    if (t.compare(0, 4, "act:") == 0) { // run the action menu entry containing the text
        if (actions_) {
            std::string needle = t.substr(4);
            for (const ActionItem& it : actions_->items) {
                if (it.label.find(needle) != std::string::npos) {
                    ActionItem copy = it;
                    actions_.reset();
                    if (copy.run) copy.run();
                    return;
                }
            }
            std::fprintf(stderr, "script: action '%s' not found\n", needle.c_str());
        }
        return;
    }
    if (t.compare(0, 5, "type:") == 0) { // enter text into the open keyboard
        if (keyboard_) keyboard_->text = t.substr(5);
        if (compose_) {
            std::string& f = compose_->editingTitle ? compose_->title : compose_->text;
            f += t.substr(5);
            compose_->cursor = f.size();
        }
        return;
    }
    if (t.compare(0, 5, "find:") == 0) { // select the first post containing the text
        std::string needle = t.substr(5);
        CardList& l = views_.empty() ? feed_ : views_.back()->list;
        for (size_t i = 0; i < l.items.size(); ++i) {
            const Post& p = *l.items[i];
            if ((p.title + " " + p.body.plain()).find(needle) != std::string::npos) {
                l.sel = static_cast<int>(i);
                l.y = l.target = LIST_TOP;
                return;
            }
        }
        std::fprintf(stderr, "script: '%s' not found\n", needle.c_str());
        return;
    }
    static const std::pair<const char*, Btn> names[] = {
        {"up", Btn::Up}, {"down", Btn::Down}, {"left", Btn::Left}, {"right", Btn::Right},
        {"a", Btn::A},   {"b", Btn::B},       {"x", Btn::X},       {"y", Btn::Y},
        {"l1", Btn::L1}, {"r1", Btn::R1},     {"start", Btn::Start}, {"select", Btn::Select},
        {"l2", Btn::L2}, {"r2", Btn::R2},
    };
    // "down*3" presses three times; "hold-down:30" holds for 30 frames.
    std::string name = t;
    int times = 1, holdFrames = 0;
    size_t star = name.find('*');
    if (star != std::string::npos) {
        times = std::max(1, std::atoi(name.c_str() + star + 1));
        name = name.substr(0, star);
    }
    if (name.compare(0, 5, "hold-") == 0) {
        size_t c = name.find(':');
        holdFrames = c == std::string::npos ? 30 : std::atoi(name.c_str() + c + 1);
        name = name.substr(5, c == std::string::npos ? std::string::npos : c - 5);
    }
    for (auto& n : names) {
        if (name == n.first) {
            // Expand into press/release frames.
            std::vector<std::string> expanded;
            for (int k = 0; k < times; ++k) {
                expanded.push_back("#" + name + ":" + std::to_string(holdFrames > 0 ? holdFrames : 2));
                expanded.push_back("wait:6");
            }
            script_.insert(script_.begin() + static_cast<long>(scriptPos_), expanded.begin(), expanded.end());
            return;
        }
    }
    if (!name.empty() && name[0] == '#') {
        size_t c = name.find(':');
        std::string btn = name.substr(1, c - 1);
        int frames = std::atoi(name.c_str() + c + 1);
        for (auto& n : names) {
            if (btn == n.first) {
                scriptBtn_[static_cast<int>(n.second)] = true;
                if (frames > 1) {
                    // keep it held: re-insert with one frame less
                    script_.insert(script_.begin() + static_cast<long>(scriptPos_),
                                   "#" + btn + ":" + std::to_string(frames - 1));
                }
            }
        }
        return;
    }
    std::fprintf(stderr, "script: unknown step '%s'\n", t.c_str());
}

// ================================================================== update

void App::toast(const std::string& msg, uint32_t ms) {
    toast_ = msg;
    toastUntil_ = nowMs_ + ms;
}

int App::cardHeight(const PostPtr& p, CardMode mode, int indent) {
    return card(*p, CARD_X + indent, 0, CARD_W - indent, mode, false, false);
}

void App::updateList(CardList& l, bool isFeed) {
    int n = static_cast<int>(l.items.size());
    if (n == 0) return;
    l.sel = std::clamp(l.sel, 0, n - 1);
    auto indentOf = [&](int i) {
        return std::min(l.items[i]->depth, MAX_DEPTH) * DEPTH_INDENT;
    };
    auto height = [&](int i) { return cardHeight(l.items[i], l.modes[i], indentOf(i)); };
    const int viewH = LIST_BOTTOM - LIST_TOP;
    int h = height(l.sel);
    int step = viewH * 2 / 3;

    if (repeat(Btn::Down)) {
        if (l.target + h > LIST_BOTTOM + 1) {
            l.target = std::max(l.target - step, static_cast<float>(LIST_BOTTOM - h));
        } else if (l.sel + 1 < n) {
            l.y += h + GAP;
            l.target += h + GAP;
            ++l.sel;
            int h2 = height(l.sel);
            if (l.target + h2 > LIST_BOTTOM) l.target = h2 > viewH ? LIST_TOP : static_cast<float>(LIST_BOTTOM - h2);
            if (l.target < LIST_TOP && h2 <= viewH) l.target = LIST_TOP;
        }
    }
    if (repeat(Btn::Up)) {
        if (l.target < LIST_TOP - 1) {
            l.target = std::min(l.target + step, static_cast<float>(LIST_TOP));
        } else if (l.sel > 0) {
            int hp = height(l.sel - 1);
            --l.sel;
            l.y -= hp + GAP;
            l.target -= hp + GAP;
            if (l.target < LIST_TOP) l.target = hp > viewH ? static_cast<float>(LIST_BOTTOM - hp) : LIST_TOP;
        }
    }
    int jump = 0;
    if (repeat(Btn::R1) || repeat(Btn::R2)) jump = 5;
    if (repeat(Btn::L1) || repeat(Btn::L2)) jump = -5;
    if (jump) {
        int ns = std::clamp(l.sel + jump, 0, n - 1);
        if (ns != l.sel) {
            l.sel = ns;
            l.y = l.target = LIST_TOP;
            // slide in from the direction of travel
            l.y += jump > 0 ? 60 : -60;
        } else if (jump < 0) {
            l.target = LIST_TOP;
        }
    }
    float d = l.target - l.y;
    l.y = std::fabs(d) < 0.5f ? l.target : l.y + d * 0.35f;

    if (isFeed && l.sel >= n - 8) loadMore();
}

void App::updateViewer() {
    Viewer& v = *viewer_;
    const Post& p = *v.post;
    int n = static_cast<int>(p.media.size());
    if (n == 0) {
        viewer_.reset();
        return;
    }
    v.index = std::clamp(v.index, 0, n - 1);
    const Media& m = p.media[v.index];
    for (int b = 0; b < static_cast<int>(Btn::Count); ++b)
        if (down_[b]) v.lastInput = nowMs_;
    if (!m.videoUrl.empty() && updateVideo(m)) return;
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = (full && full->state == ImageEntry::Ready) ? full : images_->get(m.previewUrl, ImageClass::Preview);
    int iw = 0, ih = 0;
    if (e && e->state == ImageEntry::Ready) {
        iw = e->srcW;
        ih = e->srcH;
    } else if (m.width > 0 && m.height > 0) {
        iw = m.width;
        ih = m.height;
    }
    if (!v.initialised && iw > 0) {
        v.fitWidth = static_cast<double>(ih) / iw > 1.4; // tall memes: fit width, start at the top
        v.initialised = true;
    }
    auto change = [&](int d) {
        int ni = v.index + d;
        if (ni < 0 || ni >= n) return;
        v.index = ni;
        v.zoom = 1;
        v.panX = v.panY = 0;
        v.initialised = false;
    };
    if (pressed(Btn::B)) {
        revealed_.insert(p.key());
        viewer_.reset();
        return;
    }
    if (pressed(Btn::L1)) change(-1);
    if (pressed(Btn::R1)) change(1);
    if (pressed(Btn::Select)) v.showAlt = !v.showAlt;
    if (pressed(Btn::A)) {
        v.fitWidth = !v.fitWidth;
        v.zoom = 1;
        v.panX = v.panY = 0;
    }
    if (iw <= 0) return;
    double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
    double base = v.fitWidth ? static_cast<double>(W) / iw : fit;
    double oldScale = base * v.zoom;
    if (repeat(Btn::X)) v.zoom = std::min(8.0f, v.zoom * 1.4f);
    if (repeat(Btn::Y)) v.zoom = std::max(1.0f, v.zoom / 1.4f);
    double scale = base * v.zoom;
    if (scale != oldScale) {
        // zoom around the screen centre
        double cx = (v.panX + W / 2.0) / oldScale, cy = (v.panY + H / 2.0) / oldScale;
        v.panX = static_cast<float>(cx * scale - W / 2.0);
        v.panY = static_cast<float>(cy * scale - H / 2.0);
    }
    double dw = iw * scale, dh = ih * scale;
    bool panX = dw > W + 1, panY = dh > H + 1;
    float speed = held(Btn::R2) ? 30.0f : 14.0f;
    if (held(Btn::Up)) v.panY -= speed;
    if (held(Btn::Down)) v.panY += speed;
    if (panX) {
        if (held(Btn::Left)) v.panX -= speed;
        if (held(Btn::Right)) v.panX += speed;
    } else {
        if (pressed(Btn::Left)) change(-1);
        if (pressed(Btn::Right)) change(1);
    }
    v.panX = panX ? std::clamp(v.panX, 0.0f, static_cast<float>(dw - W)) : 0;
    v.panY = panY ? std::clamp(v.panY, 0.0f, static_cast<float>(dh - H)) : 0;
}

void App::setFontSize(int size) {
    size = std::clamp(size, 12, 26);
    if (size == fs_) return;
    fs_ = size;
    savedFs_ = size; // chosen in the menu: this one is saved
    theme_.size = fs_;
    cardCache_.clear();
    saveSettings();
}

void App::saveSettings() {
    std::string path = opt_.baseDir + "/settings.ini";
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return;
    }
    std::fprintf(f, "; written by pocketfedi (menu). Delete to use config.ini values again.\n[display]\n");
    std::fprintf(f, "font_size = %d\nshow_sensitive = %s\nvolume = %d\n", savedFs_, showSensitive_ ? "true" : "false",
                 volume_);
    std::fclose(f);
}

void App::updateMenu() {
    const int items = 10;
    if (repeat(Btn::Down)) menuSel_ = (menuSel_ + 1) % items;
    if (repeat(Btn::Up)) menuSel_ = (menuSel_ + items - 1) % items;
    if (menuSel_ == 5 && pressed(Btn::Left)) cycleFilter(-1);
    if (menuSel_ == 5 && pressed(Btn::Right)) cycleFilter(1);
    if (menuSel_ == 6 && repeat(Btn::Left)) setFontSize(fs_ - 1);
    if (menuSel_ == 6 && repeat(Btn::Right)) setFontSize(fs_ + 1);
    if (pressed(Btn::A)) {
        switch (menuSel_) {
        case 0:
            views_.clear();
            refresh();
            menuOpen_ = false;
            break;
        case 1:
            menuOpen_ = false;
            openKeyboard();
            break;
        case 2:
            menuOpen_ = false;
            openNotifications();
            break;
        case 3:
            menuOpen_ = false;
            openNewPostPicker();
            break;
        case 4:
            menuOpen_ = false;
            openOwnProfile();
            break;
        case 5: cycleFilter(1); break;
        case 6: setFontSize(fs_ >= 26 ? 12 : fs_ + 1); break;
        case 7:
            showSensitive_ = !showSensitive_;
            cardCache_.clear();
            saveSettings();
            break;
        case 8:
            infoOpen_ = true;
            menuOpen_ = false;
            break;
        case 9: quit_ = true; break;
        }
    }
    if (pressed(Btn::B) || pressed(Btn::Start)) menuOpen_ = false;
}

void App::update() {
    if (infoOpen_) {
        if (pressed(Btn::B) || pressed(Btn::A) || pressed(Btn::Start)) infoOpen_ = false;
        return;
    }
    if (menuOpen_) {
        updateMenu();
        return;
    }
    if (viewer_) {
        updateViewer();
        return;
    }
    if (compose_) {
        updateCompose();
        return;
    }
    if (keyboard_) {
        updateKeyboard();
        return;
    }
    if (actions_) {
        updateActions();
        return;
    }
    CardList& l = views_.empty() ? feed_ : views_.back()->list;
    bool isFeed = views_.empty();
    if (pressed(Btn::Start)) {
        menuOpen_ = true;
        menuSel_ = 0;
        return;
    }
    if (pressed(Btn::R2)) {
        openKeyboard();
        return;
    }
    if (isFeed && pressed(Btn::Select)) {
        refresh();
        toast("Lade neu \xE2\x80\xA6");
    }
    if (isFeed && pressed(Btn::L2)) {
        cycleFilter(1);
        toast("Filter: " + filterName(), 2000);
    }
    if (!isFeed && pressed(Btn::B)) {
        views_.pop_back();
        return;
    }
    PostPtr cur = l.items.empty() ? nullptr : l.items[std::clamp(l.sel, 0, static_cast<int>(l.items.size()) - 1)];
    auto openViewer = [&](const PostPtr& p) {
        PostPtr target = p;
        if (p->media.empty() && p->quote && !p->quote->media.empty()) target = p->quote;
        if (target->media.empty()) {
            toast("Keine Bilder in diesem Beitrag");
            return;
        }
        viewer_ = std::make_unique<Viewer>();
        viewer_->post = target;
        viewer_->lastInput = nowMs_;
    };
    if (cur && pressed(Btn::X) && cur->kind == ItemKind::Post) openViewer(cur);
    if (cur && pressed(Btn::Y)) openActions(cur);
    if (cur && pressed(Btn::A)) {
        if (cur->kind != ItemKind::Post) {
            activate(cur);
        } else if (isFeed) {
            openThread(cur);
        } else {
            ListView* v = views_.back().get();
            bool isRoot = v->kind == ViewKind::Thread && cur == v->post;
            if (v->kind != ViewKind::Thread) openThread(cur);
            else if (hasImages(*cur)) openViewer(cur);
            else if (!isRoot && cur->platform != Platform::Lemmy) openThread(cur);
        }
    }
    if (isFeed && (pressed(Btn::Up) || pressed(Btn::Down) || pressed(Btn::L1) || pressed(Btn::R1)))
        userMoved_ = true;
    updateList(l, isFeed);
    if (isFeed && !feed_.items.empty() && !restorePending_ && !initialPhase_) {
        const PostPtr& cur2 = feed_.items[std::clamp(feed_.sel, 0, static_cast<int>(feed_.items.size()) - 1)];
        if (cur2->sortTime > seenTime_ && cur2->sortTime < 4102444800LL) seenTime_ = cur2->sortTime;
        // Save the position now and then (the device may just be switched off).
        if (cur2->key() != lastSavedKey_ && nowMs_ - lastStateSave_ > 5000) {
            saveState();
            lastStateSave_ = nowMs_;
        }
    }
    if (!isFeed && views_.back()->kind != ViewKind::Thread && l.sel >= static_cast<int>(l.items.size()) - 6)
        loadView(views_.back().get(), true);
}

// ================================================================= drawing

void App::fillRect(const SDL_Rect& r, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(renderer_, &r);
}

void App::rectOutline(const SDL_Rect& r, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_RenderDrawRect(renderer_, &r);
}

std::string App::timeAgo(std::time_t t) const {
    if (t <= 0) return "";
    std::time_t now = std::time(nullptr) + http::clockOffset();
    long d = static_cast<long>(now - t);
    if (d < 60) return "jetzt";
    if (d < 3600) return std::to_string(d / 60) + " Min.";
    if (d < 86400) return std::to_string(d / 3600) + " Std.";
    if (d < 7 * 86400) return std::to_string(d / 86400) + " T.";
    std::tm tm{};
    localtime_r(&t, &tm);
    std::tm nowTm{};
    localtime_r(&now, &nowTm);
    char b[32];
    if (tm.tm_year == nowTm.tm_year) std::strftime(b, sizeof b, "%d.%m.", &tm);
    else std::strftime(b, sizeof b, "%d.%m.%y", &tm);
    return b;
}

App::CardCache& App::cache(const Post& p, int w, CardMode mode) {
    CardCache& c = cardCache_[&p];
    if (c.width == w && c.mode == mode) return c;
    c = CardCache{};
    c.width = w;
    c.mode = mode;
    TextTheme th = theme_;
    th.size = mode == CardMode::Quote || mode == CardMode::Compact ? fs_ - 1 : fs_;
    c.body = layoutRich(*text_, p.body, w, th);
    if (!p.title.empty())
        c.title = layoutPlain(*text_, p.title, w, mode == CardMode::Detail ? fs_ + 3 : fs_ + 2, FontStyle::Bold, kText);
    if (!p.contentWarning.empty())
        c.cw = layoutPlain(*text_, "\xE2\x9A\xA0 " + p.contentWarning, w - 12, fs_ - 1, FontStyle::Bold, kWarn);
    return c;
}

void App::drawImage(ImageEntry* e, const SDL_Rect& r, bool cover, bool alignTop) {
    SDL_Texture* t = images_->texture(e, nowMs_);
    if (!e) { // no preview image (e.g. Lemmy video without thumbnail)
        fillRect(r, {24, 24, 32, 255});
        return;
    }
    if (!t) {
        fillRect(r, {24, 24, 32, 255});
        if (e && e->state == ImageEntry::Failed) {
            text_->drawClipped("Bild nicht ladbar: " + e->error, r.x + 8, r.y + r.h / 2 - 10, r.w - 16, fs_ - 4,
                               FontStyle::Regular, kFaint);
        } else {
            // simple loading shimmer
            int phase = static_cast<int>((nowMs_ / 8) % static_cast<uint32_t>(std::max(1, r.w + 120))) - 120;
            SDL_Rect s{r.x + std::max(0, phase), r.y, std::min(120, r.w - std::max(0, phase)), r.h};
            if (s.w > 0) fillRect(s, {32, 32, 42, 255});
        }
        return;
    }
    int tw = e->w, th = e->h;
    SDL_Rect src{0, 0, tw, th};
    SDL_Rect dst = r;
    double ra = static_cast<double>(r.w) / r.h, ia = static_cast<double>(tw) / th;
    if (cover) {
        if (ia > ra) { // wider: crop sides
            src.w = static_cast<int>(th * ra);
            src.x = (tw - src.w) / 2;
        } else { // taller: crop top/bottom
            src.h = static_cast<int>(tw / ra);
            src.y = alignTop ? 0 : (th - src.h) / 2;
        }
    } else {
        fillRect(r, {10, 10, 12, 255});
        if (ia > ra) {
            dst.h = static_cast<int>(r.w / ia);
            dst.y = r.y + (r.h - dst.h) / 2;
        } else {
            dst.w = static_cast<int>(r.h * ia);
            dst.x = r.x + (r.w - dst.w) / 2;
        }
    }
    SDL_RenderCopy(renderer_, t, &src, &dst);
}

int App::mediaBlock(const Post& p, int x, int y, int w, CardMode mode, bool draw) {
    int n = static_cast<int>(p.media.size());
    if (n == 0) return 0;
    bool hidden = p.sensitive && !showSensitive_ && !revealed_.count(p.key());
    auto aspectOf = [&](const Media& m, const std::string& url) {
        int iw = m.width, ih = m.height;
        if (iw <= 0 || ih <= 0) {
            if (!images_->knownSize(url, iw, ih) && !images_->knownSize(m.fullUrl, iw, ih)) {
                iw = 4;
                ih = 3;
            }
        }
        return static_cast<double>(ih) / iw;
    };
    auto badges = [&](const Media& m, const SDL_Rect& r, ImageEntry* e) {
        int bx = r.x + 6, by = r.y + r.h - 22;
        auto badge = [&](const std::string& s, SDL_Color c, int at) {
            float tw = text_->measure(s, 12, FontStyle::Bold);
            SDL_Rect b{at, by, static_cast<int>(tw) + 10, 18};
            fillRect(b, {0, 0, 0, 180});
            text_->draw(s, at + 5, by + 1, 12, FontStyle::Bold, c);
            return b.w + 4;
        };
        if (m.kind == MediaKind::Video) {
            bx += badge("\xE2\x96\xB6 Video", kText, bx);
            // play symbol in the middle
            int cs = std::min(56, std::min(r.w, r.h) - 8);
            if (cs > 24) {
                fillRect({r.x + (r.w - cs) / 2, r.y + (r.h - cs) / 2, cs, cs}, {0, 0, 0, 150});
                float pw = text_->measure("\xE2\x96\xB6", cs / 2, FontStyle::Bold);
                text_->draw("\xE2\x96\xB6", r.x + (r.w - pw) / 2 + 2, r.y + (r.h - cs) / 2 + cs / 6, cs / 2, FontStyle::Bold, kText);
            }
        }
        if (m.kind == MediaKind::Gifv) bx += badge("GIF", kText, bx);
        if (e && e->animated()) bx += badge("GIF", kText, bx);
        if (!m.alt.empty()) bx += badge("ALT", kText, bx);
    };
    auto hiddenBox = [&](const SDL_Rect& r) {
        fillRect(r, {34, 26, 30, 255});
        text_->drawClipped("Sensibler Inhalt \xC2\xB7 X zum Anzeigen", r.x + 10, r.y + r.h / 2 - 11, r.w - 20, fs_ - 3,
                           FontStyle::Bold, kWarn);
    };

    if (mode == CardMode::Compact) {
        int s = 56;
        if (draw) {
            for (int i = 0; i < n && i < 6; ++i) {
                SDL_Rect r{x + i * (s + 4), y, s, s};
                if (hidden) fillRect(r, {34, 26, 30, 255});
                else drawImage(images_->get(p.media[i].previewUrl, ImageClass::Preview), r, true, false);
            }
        }
        return s;
    }

    if (mode == CardMode::Detail) {
        int cy = y;
        for (int i = 0; i < n; ++i) {
            const Media& m = p.media[i];
            const std::string& url = m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl;
            int h = std::clamp(static_cast<int>(w * aspectOf(m, url)), 40, 6000);
            if (hidden) h = std::min(h, 120);
            if (draw && cy + h > 0 && cy < H) {
                SDL_Rect r{x, cy, w, h};
                if (hidden) hiddenBox(r);
                else {
                    ImageEntry* e = images_->get(url, ImageClass::Preview);
                    drawImage(e, r, false, false);
                    badges(m, r, e);
                }
            }
            cy += h + 6;
        }
        return cy - y - 6;
    }

    // Feed / quote
    int maxH = mode == CardMode::Quote ? 220 : 400;
    if (n == 1) {
        const Media& m = p.media[0];
        const std::string& url = m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl;
        double aspect = aspectOf(m, url);
        int natural = static_cast<int>(w * aspect);
        int h = std::clamp(natural, 60, maxH);
        if (hidden) h = std::min(h, 100);
        if (draw && y + h > 0 && y < H) {
            SDL_Rect r{x, y, w, h};
            if (hidden) hiddenBox(r);
            else {
                ImageEntry* e = images_->get(url, ImageClass::Preview);
                // Up to 2:1 portrait the whole image is shown (memes keep
                // their bottom line); only really long images are cut.
                bool tall = aspect > 2.0;
                drawImage(e, r, tall, true);
                if (tall) {
                    // fade at the cut + a hint in the top corner, so it is
                    // visible as soon as the image is
                    for (int k = 0; k < 24; ++k) {
                        SDL_Rect f{x, y + h - 24 + k, w, 1};
                        fillRect(f, {0, 0, 0, static_cast<Uint8>(k * 8)});
                    }
                    std::string s = "\xE2\x96\xBC langes Bild \xC2\xB7 X";
                    float tw = text_->measure(s, 13, FontStyle::Bold);
                    SDL_Rect b{x + w - static_cast<int>(tw) - 16, y + 6, static_cast<int>(tw) + 10, 20};
                    fillRect(b, {0, 0, 0, 190});
                    text_->draw(s, b.x + 5, b.y + 1, 13, FontStyle::Bold, kText);
                }
                badges(m, r, e);
            }
        }
        return h;
    }
    int h = hidden ? 100 : (n == 2 ? w * 56 / 100 : w * 66 / 100);
    if (mode == CardMode::Quote) h = std::min(h, 200);
    if (!draw || y + h < 0 || y > H) return h;
    if (hidden) {
        hiddenBox({x, y, w, h});
        return h;
    }
    int half = (w - 4) / 2, hh = (h - 4) / 2;
    std::vector<SDL_Rect> cells;
    if (n == 2) cells = {{x, y, half, h}, {x + half + 4, y, w - half - 4, h}};
    else if (n == 3) cells = {{x, y, half, h}, {x + half + 4, y, w - half - 4, hh}, {x + half + 4, y + hh + 4, w - half - 4, h - hh - 4}};
    else cells = {{x, y, half, hh}, {x + half + 4, y, w - half - 4, hh}, {x, y + hh + 4, half, h - hh - 4},
                  {x + half + 4, y + hh + 4, w - half - 4, h - hh - 4}};
    for (size_t i = 0; i < cells.size(); ++i) {
        ImageEntry* e = images_->get(p.media[i].previewUrl, ImageClass::Preview);
        drawImage(e, cells[i], true, false);
        badges(p.media[i], cells[i], e);
    }
    if (n > 4) {
        SDL_Rect& last = cells.back();
        fillRect(last, {0, 0, 0, 150});
        std::string more = "+" + std::to_string(n - 3);
        float tw = text_->measure(more, fs_ + 8, FontStyle::Bold);
        text_->draw(more, last.x + (last.w - tw) / 2, last.y + last.h / 2 - fs_, fs_ + 8, FontStyle::Bold, kText);
    }
    return h;
}

int App::linkCard(const Post& p, int x, int y, int w, bool draw) {
    const LinkCard& c = p.card;
    if (c.url.empty()) return 0;
    bool img = !c.imageUrl.empty();
    int thumb = img ? 72 : 0;
    int tx = x + 8 + (img ? thumb + 8 : 0);
    int tw = w - (tx - x) - 8;
    std::string title = c.title.empty() ? domainOf(c.url) : c.title;
    Layout tl = layoutPlain(*text_, title, tw, fs_ - 2, FontStyle::Bold, kText);
    Layout dl = layoutPlain(*text_, c.description, tw, fs_ - 4, FontStyle::Regular, kDim);
    int lines = std::min<int>(2, static_cast<int>(tl.lines.size()));
    int dlines = std::min<int>(2, static_cast<int>(dl.lines.size()));
    int lh = text_->lineHeight(fs_ - 2), dlh = text_->lineHeight(fs_ - 4), slh = text_->lineHeight(12);
    int textH = lines * lh + dlines * dlh + slh + 4;
    int h = std::max(thumb + 16, textH + 14);
    if (!draw) return h;
    SDL_Rect box{x, y, w, h};
    fillRect(box, kQuoteBg);
    rectOutline(box, {54, 54, 66, 255});
    if (img) drawImage(images_->get(c.imageUrl, ImageClass::Preview), {x + 8, y + 8, thumb, thumb}, true, false);
    int cy = y + 7;
    drawLayout(renderer_, *text_, tl, tx, cy, lines);
    cy += lines * lh;
    if (dlines) {
        drawLayout(renderer_, *text_, dl, tx, cy, dlines);
        cy += dlines * dlh;
    }
    text_->drawClipped("\xF0\x9F\x94\x97 " + domainOf(c.url), tx, cy + 2, tw, 12, FontStyle::Regular, kAccent);
    return h;
}

int App::card(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw) {
    if (p.kind != ItemKind::Post) return specialCard(p, x, y, w, mode, selected, draw);
    const bool quote = mode == CardMode::Quote;
    const bool compact = mode == CardMode::Compact;
    const int stripe = quote ? 0 : 4;
    const int pad = quote ? 8 : 10;
    const int ix = x + stripe + pad;
    const int iw = w - stripe - 2 * pad;
    if (draw) {
        int h = card(p, x, y, w, mode, selected, false);
        if (y > H || y + h < 0) return h;
        SDL_Rect bg{x, y, w, h};
        fillRect(bg, quote ? kQuoteBg : selected ? kCardSel : kCard);
        if (quote) rectOutline(bg, {58, 58, 72, 255});
        else {
            SDL_Rect st{x, y, stripe, h};
            fillRect(st, platformColor(p.platform));
        }
        if (selected) {
            SDL_Rect top{x, y, w, 2};
            fillRect(top, {platformColor(p.platform).r, platformColor(p.platform).g, platformColor(p.platform).b, 160});
        }
    }
    CardCache& cc = cache(p, iw, mode);
    int cy = y + pad;
    const int small = fs_ - 4;
    const int smallLh = text_->lineHeight(small);

    // Boost / reply line
    std::string meta;
    if (!p.boostedBy.empty()) meta = "\xE2\x86\xBB " + p.boostedBy + " hat geteilt";
    else if (!p.replyTo.empty() && !quote) meta = "\xE2\x86\xA9 Antwort an " + p.replyTo;
    if (!p.notifLine.empty() && !quote) {
        if (draw) text_->drawClipped(p.notifLine, ix, cy, iw, small + 1, FontStyle::Bold, kAccent);
        cy += text_->lineHeight(small + 1) + 2;
    }
    if (!meta.empty() && !quote) {
        if (draw) text_->drawClipped(meta, ix, cy, iw, small, FontStyle::Regular, kDim);
        cy += smallLh + 2;
    }

    // Header
    std::string when = timeAgo(p.createdAt);
    float whenW = text_->measure(when, small, FontStyle::Regular);
    if (!p.title.empty()) {
        // Lemmy post: community line + title
        if (draw) {
            float cx = static_cast<float>(ix);
            cx += text_->drawClipped("!" + p.community, cx, cy, iw * 0.6f, small, FontStyle::Bold,
                                     platformColor(Platform::Lemmy));
            text_->drawClipped("  " + p.author.handle, cx, cy, ix + iw - whenW - 8 - cx, small, FontStyle::Regular, kDim);
            text_->draw(when, ix + iw - whenW, cy, small, FontStyle::Regular, kDim);
        }
        cy += smallLh + 3;
        int maxTitle = mode == CardMode::Detail ? -1 : compact ? 2 : 4;
        int lines = maxTitle < 0 ? static_cast<int>(cc.title.lines.size())
                                 : std::min<int>(maxTitle, static_cast<int>(cc.title.lines.size()));
        if (draw) drawLayout(renderer_, *text_, cc.title, ix, cy, lines, -1000, H + 1000);
        if (lines > 0) cy += cc.title.lines[lines - 1].y + cc.title.lines[lines - 1].height;
        cy += 4;
    } else {
        int av = quote || compact || p.platform == Platform::Lemmy ? 26 : 40;
        if (draw) {
            SDL_Rect ar{ix, cy, av, av};
            if (!p.author.avatarUrl.empty()) drawImage(images_->get(p.author.avatarUrl, ImageClass::Avatar), ar, true, false);
            else fillRect(ar, {50, 50, 62, 255});
            int nx = ix + av + 8;
            int nameSize = av >= 40 ? fs_ - 1 : fs_ - 3;
            float maxName = static_cast<float>(ix + iw - nx) - whenW - 10;
            if (av >= 40) {
                text_->drawClipped(p.author.displayName, nx, cy, maxName, nameSize, FontStyle::Bold, kText);
                text_->drawClipped(p.author.handle, nx, cy + text_->lineHeight(nameSize), ix + iw - nx, small,
                                   FontStyle::Regular, kDim);
            } else {
                float nw = text_->drawClipped(p.author.displayName, nx, cy + 2, maxName * 0.6f, nameSize, FontStyle::Bold,
                                              kText);
                text_->drawClipped("  " + p.author.handle, nx + nw, cy + 3, maxName - nw, small, FontStyle::Regular, kDim);
            }
            text_->draw(when, ix + iw - whenW, cy + (av >= 40 ? 0 : 3), small, FontStyle::Regular, kDim);
        }
        cy += av + 6;
    }

    // Content warning
    bool cwHidden = !p.contentWarning.empty() && mode != CardMode::Detail;
    if (!p.contentWarning.empty()) {
        int h = cc.cw.height + 10;
        if (draw) {
            SDL_Rect box{ix, cy, iw, h};
            fillRect(box, {48, 40, 24, 255});
            drawLayout(renderer_, *text_, cc.cw, ix + 6, cy + 5);
        }
        cy += h + 6;
        if (cwHidden) {
            if (draw) text_->draw("Inhalt verborgen \xC2\xB7 A zum Lesen", ix, cy, small, FontStyle::Italic, kDim);
            cy += smallLh + 4;
        }
    }

    // Body
    if (!cwHidden && !cc.body.lines.empty()) {
        int maxLines = mode == CardMode::Detail ? -1 : compact ? 3 : quote ? 5 : 9;
        int total = static_cast<int>(cc.body.lines.size());
        int lines = maxLines < 0 ? total : std::min(maxLines, total);
        if (draw) drawLayout(renderer_, *text_, cc.body, ix, cy, lines, -10, H + 10);
        cy += cc.body.lines[lines - 1].y + cc.body.lines[lines - 1].height;
        if (lines < total) {
            if (draw) text_->draw("\xE2\x80\xA6 weiterlesen (A)", ix, cy, small, FontStyle::Italic, kAccent);
            cy += smallLh;
        }
        cy += 6;
    }

    // Media
    if (!cwHidden || mode == CardMode::Detail) {
        int mh = mediaBlock(p, ix, cy, iw, mode, draw);
        if (mh > 0) cy += mh + 8;
    }
    // Link preview
    if (!quote && !compact) {
        int lh = linkCard(p, ix, cy, iw, draw);
        if (lh > 0) cy += lh + 8;
    }
    // Quote
    if (p.quote && !quote) {
        int qh = card(*p.quote, ix, cy, iw, CardMode::Quote, false, draw);
        cy += qh + 8;
    }

    // Footer
    if (!quote) {
        if (draw) drawFooter(p, ix, cy, iw, small);
        cy += smallLh;
    } else {
        cy -= 6;
    }
    return cy - y + pad;
}

void App::drawList(CardList& l) {
    int n = static_cast<int>(l.items.size());
    if (n == 0) return;
    auto indentOf = [&](int i) { return std::min(l.items[i]->depth, MAX_DEPTH) * DEPTH_INDENT; };
    auto drawItem = [&](int i, int y) {
        int ind = indentOf(i);
        int h = card(*l.items[i], CARD_X + ind, y, CARD_W - ind, l.modes[i], i == l.sel, true);
        // thread guide lines
        for (int d = 1; d <= std::min(l.items[i]->depth, MAX_DEPTH); ++d) {
            SDL_Rect g{CARD_X + (d - 1) * DEPTH_INDENT + 5, y - GAP, 2, h + GAP};
            fillRect(g, {60, 60, 74, 255});
        }
        return h;
    };
    int cy = static_cast<int>(std::lround(l.y));
    for (int i = l.sel; i < n && cy < H; ++i) cy += drawItem(i, cy) + GAP;
    cy = static_cast<int>(std::lround(l.y));
    for (int i = l.sel - 1; i >= 0; --i) {
        int ind = indentOf(i);
        int h = card(*l.items[i], CARD_X + ind, 0, CARD_W - ind, l.modes[i], false, false);
        cy -= h + GAP;
        if (cy + h < 0) break;
        drawItem(i, cy);
    }
}

void App::drawTopBar() {
    fillRect({0, 0, W, TOP}, {20, 20, 26, 255});
    fillRect({0, TOP - 1, W, 1}, {44, 44, 56, 255});
    float x = 8;
    x += text_->draw("pocketfedi", x, 3, 15, FontStyle::Bold, kText);
    std::string where;
    if (!views_.empty()) {
        where = views_.back()->title;
        if (views_.back()->loading) where += "  \xE2\x80\xA6";
    } else {
        where = filterName();
    }
    x += text_->drawClipped("  \xC2\xB7  " + where, x, 4, 300, 14, FontStyle::Regular, kDim);
    if (views_.empty()) {
        int n = 0;
        for (int i = 0; i < feed_.sel && i < static_cast<int>(feed_.items.size()); ++i)
            if (feed_.items[i]->sortTime > seenTime_ && seenTime_ > 0) ++n;
        if (n > 0) text_->draw("  \xE2\x96\xB2 " + std::to_string(n) + " neu", x, 4, 14, FontStyle::Bold, kAccent);
    }

    // right: sources, image loads, clock
    std::time_t now = std::time(nullptr) + http::clockOffset();
    std::tm tm{};
    localtime_r(&now, &tm);
    char clock[8];
    std::strftime(clock, sizeof clock, "%H:%M", &tm);
    float cw = text_->measure(clock, 14, FontStyle::Bold);
    float rx = W - 8 - cw;
    text_->draw(clock, rx, 4, 14, FontStyle::Bold, kText);
    rx -= 12;
    if (images_->pending() > 0) {
        std::string s = "\xE2\x87\xA3" + std::to_string(images_->pending());
        float sw = text_->measure(s, 13, FontStyle::Regular);
        rx -= sw;
        text_->draw(s, rx, 5, 13, FontStyle::Regular, kDim);
        rx -= 10;
    }
    for (int i = static_cast<int>(sources_.size()) - 1; i >= 0; --i) {
        const SourceState& s = sources_[i];
        SDL_Color c = platformColor(s.src->platform());
        rx -= 12;
        SDL_Rect dot{static_cast<int>(rx), 9, 9, 9};
        bool blink = s.loading && (nowMs_ / 250) % 2;
        if (!s.error.empty()) {
            fillRect(dot, kError);
        } else if (blink) {
            rectOutline(dot, c);
        } else {
            fillRect(dot, c);
        }
    }
}

void App::drawHints(const std::string& t) {
    fillRect({0, H - BOT, W, BOT}, {20, 20, 26, 255});
    fillRect({0, H - BOT, W, 1}, {44, 44, 56, 255});
    text_->drawClipped(t, 8, H - BOT + 2, W - 16, 13, FontStyle::Regular, kDim);
}

void App::drawViewer() {
    Viewer& v = *viewer_;
    fillRect({0, 0, W, H}, {0, 0, 0, 255});
    const Post& p = *v.post;
    if (p.media.empty()) return;
    const Media& m = p.media[std::clamp(v.index, 0, static_cast<int>(p.media.size()) - 1)];
    if (!m.videoUrl.empty()) {
        drawVideo(m);
        return;
    }
    ImageEntry* full = images_->get(m.fullUrl, ImageClass::Full);
    ImageEntry* e = full;
    bool fullReady = full && full->state == ImageEntry::Ready;
    if (!fullReady) {
        ImageEntry* pre = images_->get(m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl, ImageClass::Preview);
        if (pre && pre->state == ImageEntry::Ready) e = pre;
    }
    if (e && e->state == ImageEntry::Ready) {
        int iw = e->srcW, ih = e->srcH;
        double fit = std::min(static_cast<double>(W) / iw, static_cast<double>(H) / ih);
        double base = v.fitWidth ? static_cast<double>(W) / iw : fit;
        double scale = base * v.zoom;
        int dw = static_cast<int>(iw * scale), dh = static_cast<int>(ih * scale);
        SDL_Rect dst{dw > W ? -static_cast<int>(v.panX) : (W - dw) / 2, dh > H ? -static_cast<int>(v.panY) : (H - dh) / 2,
                     dw, dh};
        SDL_RenderCopy(renderer_, images_->texture(e, nowMs_), nullptr, &dst);
        // scroll indicator for tall images
        if (dh > H) {
            int barH = std::max(20, H * H / dh);
            int barY = static_cast<int>((H - barH) * (v.panY / std::max(1.0f, static_cast<float>(dh - H))));
            fillRect({W - 4, barY, 3, barH}, {255, 255, 255, 120});
        }
    } else if (e && e->state == ImageEntry::Failed) {
        text_->draw("Bild nicht ladbar: " + e->error, 20, H / 2 - 10, fs_, FontStyle::Regular, kError);
    } else {
        text_->draw("Lade Bild \xE2\x80\xA6", W / 2 - 50, H / 2 - 10, fs_, FontStyle::Regular, kDim);
    }
    if (!fullReady && e != full && e && e->state == ImageEntry::Ready) {
        text_->draw("\xE2\x87\xA3 volle Aufl\xC3\xB6sung", 8, 6, 12, FontStyle::Regular, {255, 255, 255, 170});
    }

    // overlay
    std::string info = std::to_string(v.index + 1) + "/" + std::to_string(p.media.size());
    if (e && e->state == ImageEntry::Ready) info += "  \xC2\xB7  " + std::to_string(e->srcW) + "\xC3\x97" + std::to_string(e->srcH);
    if (m.kind == MediaKind::Video) info += "  \xC2\xB7  Video (nur Vorschaubild)";
    if (m.kind == MediaKind::Gifv) info += "  \xC2\xB7  GIF-Video (nur Vorschaubild)";
    if (m.kind == MediaKind::Audio) info += "  \xC2\xB7  Audio";
    std::string hints = "A Anpassen  X/Y Zoom  L/R Bild  B Zur\xC3\xBC" "ck";
    if (!m.alt.empty()) hints = "SELECT Alt-Text  " + hints;
    if (v.showAlt && !m.alt.empty()) {
        Layout al = layoutPlain(*text_, m.alt, W - 24, fs_ - 2, FontStyle::Regular, kText);
        int ah = std::min(al.height, H - 80) + 16;
        fillRect({0, H - BOT - ah, W, ah}, {0, 0, 0, 200});
        drawLayout(renderer_, *text_, al, 12, H - BOT - ah + 8, -1, H - BOT - ah, H - BOT);
    }
    if (nowMs_ - v.lastInput > 3000 && !v.showAlt) return;
    fillRect({0, H - BOT, W, BOT}, {0, 0, 0, 170});
    float iw = text_->draw(info, 8, H - BOT + 2, 13, FontStyle::Bold, kText);
    text_->drawClipped(hints, 8 + iw + 16, H - BOT + 2, W - iw - 32, 13, FontStyle::Regular, kDim);
}

void App::drawMenu() {
    fillRect({0, 0, W, H}, {0, 0, 0, 160});
    // Fixed sizes: the menu must stay usable at any font size.
    SDL_Rect box{W / 2 - 180, 28, 360, 418};
    fillRect(box, {30, 30, 40, 255});
    rectOutline(box, {70, 70, 90, 255});
    text_->draw("Men\xC3\xBC", box.x + 16, box.y + 10, 20, FontStyle::Bold, kText);
    std::vector<std::string> items = {
        "Neu laden",
        "\xF0\x9F\x94\x8D Suchen \xE2\x80\xA6",
        "\xF0\x9F\x94\x94 Benachrichtigungen",
        "\xE2\x9C\x8F Neuer Beitrag \xE2\x80\xA6",
        "\xF0\x9F\x91\xA4 Mein Profil",
        "Filter: \xE2\x97\x80 " + filterName() + " \xE2\x96\xB6",
        "Schriftgr\xC3\xB6\xC3\x9F" "e: \xE2\x97\x80 " + std::to_string(fs_) + " \xE2\x96\xB6",
        std::string("Sensible Medien: ") + (showSensitive_ ? "anzeigen" : "verbergen"),
        "Quellen & Status",
        "Beenden",
    };
    for (size_t i = 0; i < items.size(); ++i) {
        SDL_Rect r{box.x + 10, box.y + 44 + static_cast<int>(i) * 37, box.w - 20, 34};
        if (static_cast<int>(i) == menuSel_) fillRect(r, {54, 54, 74, 255});
        text_->draw(items[i], r.x + 10, r.y + 6, 18, FontStyle::Regular, kText);
    }
}

void App::drawInfo() {
    fillRect({0, 0, W, H}, {14, 14, 18, 255});
    int y = 12;
    text_->draw("Quellen & Status", 16, y, fs_ + 2, FontStyle::Bold, kText);
    y += 34;
    for (const SourceState& s : sources_) {
        SDL_Color c = platformColor(s.src->platform());
        fillRect({16, y + 5, 10, 10}, c);
        std::string line = std::string(platformName(s.src->platform())) + "  " + s.src->displayName();
        if (!s.src->name.empty()) line += "  (" + s.src->label() + ")";
        text_->drawClipped(line, 34, y, W - 50, fs_ - 1, FontStyle::Bold, kText);
        y += text_->lineHeight(fs_ - 1);
        std::string st = s.loading ? "l\xC3\xA4" "dt \xE2\x80\xA6" : s.error.empty() ? "ok" : "Fehler";
        st += "  \xC2\xB7  " + std::to_string(s.count) + " Beitr\xC3\xA4ge";
        if (s.end) st += "  \xC2\xB7  Ende erreicht";
        text_->drawClipped(st, 34, y, W - 50, fs_ - 4, FontStyle::Regular, kDim);
        y += text_->lineHeight(fs_ - 4);
        if (!s.error.empty()) {
            Layout el = layoutPlain(*text_, s.error, W - 50, fs_ - 4, FontStyle::Regular, kError);
            drawLayout(renderer_, *text_, el, 34, y);
            y += el.height;
        }
        y += 8;
    }
    for (const std::string& w : warnings_) {
        Layout wl = layoutPlain(*text_, w, W - 32, fs_ - 4, FontStyle::Regular, kWarn);
        drawLayout(renderer_, *text_, wl, 16, y);
        y += wl.height + 4;
    }
    char buf[220];
    std::snprintf(buf, sizeof buf,
                  "API-Anfragen: %d  \xC2\xB7  Bilder: %.0f MB im Speicher, %d laden  \xC2\xB7  %.1f MB geladen  \xC2\xB7  Uhr %+lds",
                  http::apiRequests.load(), images_->usedBytes() / 1048576.0, images_->pending(),
                  http::bytesLoaded / 1048576.0, http::clockOffset());
    text_->drawClipped(buf, 16, H - BOT - 26, W - 32, 12, FontStyle::Regular, kDim);
    drawHints("B Zur\xC3\xBC" "ck");
}

void App::drawToast() {
    if (toast_.empty() || nowMs_ > toastUntil_ || infoOpen_ || keyboard_) return;
    float tw = std::min<float>(W - 40, text_->measure(toast_, 14, FontStyle::Regular));
    SDL_Rect r{static_cast<int>((W - tw) / 2) - 12, H - BOT - 40, static_cast<int>(tw) + 24, 30};
    fillRect(r, {50, 50, 66, 235});
    text_->drawClipped(toast_, r.x + 12, r.y + 5, tw, 14, FontStyle::Regular, kText);
}

void App::render() {
    SDL_SetRenderTarget(renderer_, screen_);
    fillRect({0, 0, W, H}, kBg);
    if (viewer_) {
        drawViewer();
    } else {
        CardList& l = views_.empty() ? feed_ : views_.back()->list;
        if (l.items.empty() && !views_.empty()) {
            const ListView& v = *views_.back();
            std::string msg = v.loading ? "Lade \xE2\x80\xA6" : v.error.empty() ? "Nichts gefunden." : v.error;
            Layout ml = layoutPlain(*text_, msg, W - 80, fs_, FontStyle::Regular, v.error.empty() ? kDim : kError);
            drawLayout(renderer_, *text_, ml, 40, 140);
        } else if (l.items.empty()) {
            int y = 120;
            bool loading = false;
            for (auto& s : sources_) loading |= s.loading;
            std::string msg = sources_.empty() ? "Keine Quellen eingerichtet." : loading ? "Lade Feeds \xE2\x80\xA6" : "Keine Beitr\xC3\xA4ge.";
            text_->draw(msg, 40, y, fs_ + 2, FontStyle::Bold, kText);
            y += 40;
            if (sources_.empty()) {
                Layout hl = layoutPlain(*text_,
                                        "Trage deine Konten in config.ini im Ordner ports/pocketfedi ein "
                                        "(Vorlage: config.example.ini). Ohne Konten zeigt der Demo-Modus "
                                        "Beispielbeitr\xC3\xA4ge: [general] demo=true.",
                                        W - 80, fs_ - 1, FontStyle::Regular, kDim);
                drawLayout(renderer_, *text_, hl, 40, y);
                y += hl.height + 12;
            }
            for (const std::string& w : warnings_) {
                Layout wl = layoutPlain(*text_, w, W - 80, fs_ - 3, FontStyle::Regular, kWarn);
                drawLayout(renderer_, *text_, wl, 40, y);
                y += wl.height + 6;
            }
        } else {
            drawList(l);
        }
        if (!views_.empty() && views_.back()->loading && !l.items.empty()) {
            text_->draw("Lade \xE2\x80\xA6", W / 2 - 30, H - BOT - 26, 13, FontStyle::Italic, kDim);
        }
        drawTopBar();
        if (views_.empty())
            drawHints("A Thread  X Bilder  Y Aktionen  R2 Suche  L2 Filter  SELECT Neu  START Men\xC3\xBC");
        else if (views_.back()->kind == ViewKind::Thread)
            drawHints("A \xC3\x96" "ffnen/Bilder  X Bilder  Y Aktionen  B Zur\xC3\xBC" "ck  R2 Suche  START Men\xC3\xBC");
        else
            drawHints("A \xC3\x96" "ffnen  X Bilder  Y Aktionen  B Zur\xC3\xBC" "ck  R2 Suche  START Men\xC3\xBC");
        if (actions_) drawActions();
        if (keyboard_) drawKeyboard();
        if (compose_) drawCompose();
        if (menuOpen_) drawMenu();
        if (infoOpen_) drawInfo();
    }
    drawToast();
}

void App::screenshot(const std::string& name) {
    std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
    SDL_SetRenderTarget(renderer_, screen_);
    if (SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ABGR8888, px.data(), W * 4) != 0) {
        std::fprintf(stderr, "screenshot: %s\n", SDL_GetError());
        return;
    }
    std::string path = opt_.shotDir + "/" + name + ".png";
    stbi_write_png(path.c_str(), W, H, 4, px.data(), W * 4);
    std::printf("shot %s\n", path.c_str());
}

// ==================================================================== run

int App::run() {
    std::string base = opt_.baseDir;
    http::init(base + "/cacert.pem", opt_.fixturesDir, "pocketfedi/0.1 (handheld fediverse viewer)");
    if (!initSdl()) return 1;
    text_ = std::make_unique<TextRenderer>(renderer_);
    std::string err;
    if (!text_->loadFonts(base + "/fonts", err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    theme_.size = fs_;
    jobs_ = std::make_unique<Jobs>(3);
    images_ = std::make_unique<ImageCache>(renderer_, *jobs_, 160u << 20);
    startSources();
    {
        int mb = std::clamp(cfg_.getInt("general", "image_cache_mb", 200), 0, 4000);
        images_->setDiskCache(opt_.baseDir + "/cache", static_cast<size_t>(mb) << 20);
    }
    theme_.size = fs_;
    theme_.text = kText;
    theme_.dim = kDim;
    theme_.accent = kAccent;
    feed_.y = feed_.target = LIST_TOP;
    loadState();
    refresh();

    if (!opt_.script.empty()) {
        std::stringstream ss(opt_.script);
        std::string t;
        while (std::getline(ss, t, ',')) {
            while (!t.empty() && t.front() == ' ') t.erase(0, 1);
            if (!t.empty()) script_.push_back(t);
        }
    }

    uint32_t start = SDL_GetTicks();
    while (!quit_) {
        ++frame_;
        nowMs_ = opt_.headless ? static_cast<uint32_t>(frame_ * 16) : SDL_GetTicks() - start;
        images_->frame(frame_);
        jobs_->pumpMain();
        scriptStep();
        pollEvents();
        update();
        render();
        // The script's screenshot step reads the target before presenting.
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);
        int ow = W, oh = H;
        SDL_GetRendererOutputSize(renderer_, &ow, &oh);
        double s = std::min(static_cast<double>(ow) / W, static_cast<double>(oh) / H);
        SDL_Rect dst{static_cast<int>((ow - W * s) / 2), static_cast<int>((oh - H * s) / 2), static_cast<int>(W * s),
                     static_cast<int>(H * s)};
        SDL_RenderCopy(renderer_, screen_, nullptr, &dst);
        SDL_RenderPresent(renderer_);
        if (opt_.headless) SDL_Delay(1);
        if (opt_.frames > 0 && static_cast<int>(frame_) >= opt_.frames) quit_ = true;
        if (!script_.empty() && scriptPos_ >= script_.size() && opt_.frames == 0) quit_ = true;
    }
    if (!restorePending_) saveState();
    jobs_->stop();
    std::fprintf(stderr, "posts: %zu, glyphs: %zu, images: %.1f MB\n", all_.size(), text_->glyphCount(),
                 images_->usedBytes() / 1048576.0);
    return 0;
}
