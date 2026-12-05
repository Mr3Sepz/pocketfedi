#pragma once

#include "Config.h"
#include "Images.h"
#include "Jobs.h"
#include "Model.h"
#include "Sources.h"
#include "Text.h"
#include "Video.h"

#include <SDL.h>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

enum class Btn { Up, Down, Left, Right, A, B, X, Y, L1, R1, L2, R2, Start, Select, Menu, Count };

struct AppOptions {
    std::string baseDir;      // folder with fonts/, cacert.pem
    std::string configPath;
    std::string userConfigPath; // the user's config.ini (also read in demo mode for [general])
    std::string fixturesDir;
    std::string script;       // scripted input for tests
    std::string shotDir = "."; // screenshots from the script
    int frames = 0;           // quit after N frames (0 = run)
    int fontSize = 0;         // overrides config/settings (tests)
    bool withState = false;   // scripted runs: still use state.ini
    bool headless = false;
    bool fullscreen = false;
};

enum class CardMode { Feed, Detail, Compact, Quote };

// A vertically scrolling list of posts with one selected card. The selected
// card is the scroll anchor, so cards above it may change height (images
// finished loading) without moving what the user is looking at.
struct CardList {
    std::vector<PostPtr> items;
    std::vector<CardMode> modes;
    int sel = 0;
    float y = 0;       // screen y of the selected card's top (animated)
    float target = 0;
};

// One source's contribution to a list view (profile, hashtag, community,
// search): fetches pages on the API thread.
struct Pager {
    int source = -1;
    std::function<FetchResult(Source&, PageCursor&)> fetch;
    std::shared_ptr<PageCursor> cursor = std::make_shared<PageCursor>();
    bool loading = false, end = false, requested = false;
    std::string error;
    uint32_t lastMs = 0;
};

enum class ViewKind { Thread, Profile, Tag, Community, Search, Follows, Notifications };

// A pushed screen above the feed.
struct ListView {
    ViewKind kind = ViewKind::Thread;
    std::string title;
    CardList list;
    PostPtr post;          // thread root (Thread)
    bool loading = true;   // Thread: replies loading
    std::string error;
    std::vector<Pager> pagers;
    std::vector<PostPtr> all; // merged results (non-thread views)
    bool grouped = false;     // search: sections Profile / Hashtags / Beiträge
};

struct ActionItem {
    std::string label;
    std::function<void()> run;
    bool enabled = true;
};

struct ActionMenu {
    std::vector<ActionItem> items;
    int sel = 0;
    std::string title;
};

// Writing a post or reply (own keyboard with cursor, newline, counter).
struct ComposeView {
    int source = -1;
    Compose req;
    ComposeCaps caps;
    std::string header;      // "Antwort an …" / "Neuer Beitrag …"
    std::string text, title;
    size_t cursor = 0;       // byte offset in the edited field
    bool editingTitle = false;
    bool needsTitle = false; // Lemmy: new post
    int row = 1, col = 0;
    bool shift = false;
    int visibility = 0;      // index into kVisibilities (Mastodon/Pixelfed)
    bool confirm = false;    // "Wirklich senden?"
    bool sending = false;
    std::string draftKey;
};

// On-screen keyboard for search.
struct Keyboard {
    std::string title;
    std::string text;
    int row = 1, col = 0;
    bool shift = false;
    std::function<void(const std::string&)> done;
};

struct Viewer {
    PostPtr post;
    int index = 0;
    float zoom = 1;       // 1 = fit to screen
    bool fitWidth = false;
    float panX = 0, panY = 0;
    bool showAlt = false;
    bool initialised = false;
    uint32_t lastInput = 0; // overlay hides after a few seconds
    std::unique_ptr<VideoPlayer> video; // playing media[videoIndex]
    int videoIndex = -1;
    uint32_t volumeUntil = 0;           // show the volume bar until
};

class App {
public:
    explicit App(AppOptions opt);
    ~App();
    int run();

private:
    // setup
    bool initSdl();
    void startSources();

    // feed data
    void refresh();
    void loadMore();
    void mergePosts(Platform p, std::vector<PostPtr> posts, bool reset, int sourceIndex);
    void rebuildVisible();
    size_t maxPosts() const;
    void openThread(const PostPtr& p);
    void openProfile(int source, const std::string& ref, const std::string& title);
    void openTag(const std::string& tag);
    void openCommunity(int source, const std::string& name);
    void openSearch(const std::string& query);
    void openKeyboard();
    void openCompose(int source, const PostPtr& replyTo, const PostPtr& community, const std::string& prefill);
    void openNewPostPicker();
    void openOwnProfile();
    void openNotifications();
    void openFollows(int source, const std::string& ref, bool followers, const std::string& title);
    void runFollow(const PostPtr& account, bool on);
    void updateCompose();
    void drawCompose();
    void sendCompose();
    void insertCreated(const PostPtr& created, const PostPtr& replyTo, const PostPtr& community, int source);
    void loadView(ListView* v, bool more);
    void rebuildView(ListView* v);
    bool viewAlive(const ListView* v) const;
    void stamp(const PostPtr& p, int source);
    int sourceFor(const Post& p) const;
    void openActions(const PostPtr& p);
    void runAction(const PostPtr& p, Action a, bool on);
    void updateActions();
    void updateKeyboard();
    void drawActions();
    void drawKeyboard();
    void activate(const PostPtr& p); // A on a list row
    int specialCard(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw);
    void drawFooter(const Post& p, int x, int y, int w, int size);
    std::string platformLabel(const Post& p) const;

    // input
    void pollEvents();
    void scriptStep();
    bool pressed(Btn b) const { return pressed_[static_cast<int>(b)]; }
    bool held(Btn b) const { return down_[static_cast<int>(b)]; }
    bool repeat(Btn b) const;

    // update / views
    void update();
    void updateList(CardList& list, bool isFeed);
    void updateViewer();
    bool updateVideo(const Media& m); // true if the video handled the input
    void drawVideo(const Media& m);
    std::string resolveUrl(const std::string& url) const;
    void updateMenu();
    void setFontSize(int size);
    void saveSettings();

    // drawing
    void render();
    void drawTopBar();
    void drawHints(const std::string& text);
    void drawList(CardList& list);
    int card(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw);
    int mediaBlock(const Post& p, int x, int y, int w, CardMode mode, bool draw);
    int linkCard(const Post& p, int x, int y, int w, bool draw);
    void drawImage(ImageEntry* e, const SDL_Rect& r, bool cover, bool alignTop);
    void drawViewer();
    void drawMenu();
    void drawInfo();
    void drawToast();
    void fillRect(const SDL_Rect& r, SDL_Color c);
    void rectOutline(const SDL_Rect& r, SDL_Color c);
    std::string timeAgo(std::time_t t) const;
    void toast(const std::string& msg, uint32_t ms = 4500);
    void screenshot(const std::string& name);
    int cardHeight(const PostPtr& p, CardMode mode, int indent);

    struct CardCache {
        int width = -1;
        CardMode mode = CardMode::Feed;
        Layout body, title, cw;
        bool truncated = false;
    };
    CardCache& cache(const Post& p, int w, CardMode mode);

    AppOptions opt_;
    Config cfg_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* screen_ = nullptr;
    std::unique_ptr<TextRenderer> text_;
    std::unique_ptr<Jobs> jobs_;
    std::unique_ptr<ImageCache> images_;
    std::vector<SDL_GameController*> pads_;
    TextTheme theme_;
    int fs_ = 17;
    int volume_ = 80; // video volume, saved in settings.ini
    int savedFs_ = 19; // font size to save (a --font-size test override is not saved)

    struct SourceState {
        std::unique_ptr<Source> src;
        bool loading = false;
        bool end = false;
        std::string error;
        int count = 0;
        std::time_t lastOk = 0;
        uint32_t lastRequestMs = 0; // throttling: earliest next page request
        bool everRequested = false;
    };
    std::vector<SourceState> sources_;
    std::vector<std::string> warnings_;
    std::vector<PostPtr> all_;
    CardList feed_;
    struct FilterOption {
        std::string label;
        int platform = -1; // -1 = all
        int source = -1;   // one account (if a platform has several)
    };
    std::vector<FilterOption> filters_;
    int filter_ = 0; // index into filters_ (0 = all)
    void buildFilters();
    bool filterMatches(const Post& p) const;
    bool filterMatchesSource(int source) const;
    void cycleFilter(int d);
    std::string filterName() const;
    bool limitToastShown_ = false;
    // Reading position: restored after the first load, saved in state.ini.
    std::time_t seenTime_ = 0;   // newest post the user has selected
    std::string savedKey_;
    bool restorePending_ = false, userMoved_ = false;
    bool initialPhase_ = true; // until every source answered once
    std::string lastSavedKey_;
    uint32_t lastStateSave_ = 0;
    void loadState();
    void saveState();
    void tryRestore();
    int newCount() const;
    uint32_t lastRefreshMs_ = 0;
    bool showSensitive_ = false;
    std::unordered_set<std::string> revealed_;
    std::unordered_map<const Post*, CardCache> cardCache_;

    std::vector<std::unique_ptr<ListView>> views_; // stack of screens above the feed
    std::unique_ptr<ActionMenu> actions_;
    std::unique_ptr<Keyboard> keyboard_;
    std::unique_ptr<ComposeView> compose_;
    std::unordered_map<std::string, std::string> drafts_; // unsent texts per target
    std::string lastQuery_;
    std::unique_ptr<Viewer> viewer_;
    bool menuOpen_ = false;
    int menuSel_ = 0;
    bool infoOpen_ = false;

    std::string toast_;
    uint32_t toastUntil_ = 0;

    bool down_[static_cast<int>(Btn::Count)] = {};
    bool prevDown_[static_cast<int>(Btn::Count)] = {};
    bool pressed_[static_cast<int>(Btn::Count)] = {};
    int heldFrames_[static_cast<int>(Btn::Count)] = {};
    bool kbd_[static_cast<int>(Btn::Count)] = {};
    bool pad_[static_cast<int>(Btn::Count)] = {};

    // script
    std::vector<std::string> script_;
    size_t scriptPos_ = 0;
    int scriptWait_ = 0;
    int idleFrames_ = 0;
    bool scriptBtn_[static_cast<int>(Btn::Count)] = {};

    uint64_t frame_ = 0;
    uint32_t nowMs_ = 0;
    bool quit_ = false;
};
