#pragma once

#include "Config.h"
#include "Icons.h"
#include "Images.h"
#include "Jobs.h"
#include "MediaList.h"
#include "Model.h"
#include "Sources.h"
#include "Text.h"
#include "Video.h"

#include <SDL.h>
#include <nlohmann/json.hpp>

#include <deque>
#include <exception>
#include <functional>
#include <map>
#include <set>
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
    bool demo = false;
    bool touch = false;       // phone interface
    int winW = 0, winH = 0;   // window size (tests)
    float density = 0;        // pixels per layout unit, 0 = ask the system
    std::string hitsFile;     // tests: write the tappable areas to this file
    std::string version = "dev";
};

// Runs a source call; an unexpected answer (exception) becomes an error text.
template <typename R, typename F>
R guarded(F f) {
    try {
        return f();
    } catch (const std::exception& e) {
        R r;
        r.error = std::string("unerwartete Antwort des Servers (") + e.what() + ")";
        return r;
    }
}
template <typename F>
std::string guardedText(F f) {
    try {
        return f();
    } catch (const std::exception& e) {
        return std::string("unerwartete Antwort des Servers (") + e.what() + ")";
    }
}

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
    int top = -1; // LIST_TOP that y refers to (phone: the bars change their height)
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
    int pages = 0, seen = 0;  // ranked search
    std::time_t oldest = 0;
};

enum class ViewKind { Thread, Profile, Tag, Community, Search, Follows, Notifications, Bookmarks, Page };

// Settings-like screens of the touch interface: a list of rows that is built
// anew for every frame, so it always shows the current state.
struct Row {
    enum Type { Section, Text, Item, Toggle, Stepper, Button } type = Item;
    std::string label, sub;
    int icon = -1;             // Icon or -1
    SDL_Color tint{125, 175, 255, 255};
    bool on = false;           // Toggle / selected
    bool chevron = false;
    std::string value;         // Stepper / right side
    std::function<void()> tap, minus, plus;
};
struct Page {
    std::function<void(std::vector<Row>&)> build;
    float y = 0; // scroll position
    int height = 0;
};

int periodKey(const Period& p); // a number for each period, also for every pair of dates

// The phone's search: query, WHAT and WHERE, results per WHAT.
struct SearchBox {
    std::string q;
    Find what = Find::All;
    int where = -1;     // -1 = all networks, else a Platform
    int order = 0;      // App::Order (posts and hashtags)
    Period period = Period::Week;
    bool sortable() const { return what == Find::Posts || what == Find::Tags; }
    bool ranged() const { return sortable() && (order == 2 || order == 3); } // Top, Talk
    bool exact = false; // hashtag opened from a post: no list of similar ones
    int run = 0;        // counts searches; late answers of older ones are dropped
    struct Tab {
        std::vector<Pager> pagers;
        std::vector<PostPtr> all;
        std::vector<PostPtr> heads; // hashtag: one row per account to follow it
    };
    std::map<int, Tab> tabs; // by key()
    // Every WHAT and every kind of ranking has its own results.
    int key() const { return static_cast<int>(what) + 10 * (!sortable() || order == 0 ? 0 : ranged() ? 2 + periodKey(period) : 1); }
    float scroll[3] = {0, 0, 0}; // the rows of choices
    int width[3] = {0, 0, 0};
    int shownChoice[3] = {-1, -1, -1};
    std::string shownError;
};
struct Recent {
    std::string q;
    Find what = Find::All;
    int where = -1;
};

// A pushed screen above the feed.
// The list of media accounts: what is shown of it.
struct MediaBox {
    std::string language = "*"; // as shown ("Deutsch"), "*" = all
    std::string q;
};

struct ListView {
    ViewKind kind = ViewKind::Thread;
    uint64_t serial = 0;   // tells views apart that reuse the same memory
    std::unique_ptr<Page> page;
    std::unique_ptr<SearchBox> box; // phone search
    std::unique_ptr<MediaBox> media; // list of media accounts
    bool root = false;     // main page of the bottom bar (no back arrow)
    std::string title;
    CardList list;
    PostPtr post;          // thread root (Thread)
    bool loading = true;   // Thread: replies loading
    std::string error;
    std::vector<Pager> pagers;
    std::vector<PostPtr> all; // merged results (non-thread views)
    bool grouped = false;     // search: sections Profile / Hashtags / Beiträge
    int diceWhere = -1;       // network asked for, -1 = any
    PostPtr inside;           // search within this account or community
    std::string insideQuery;
    Period insideWhen = Period::All;
    int insideSteps = 0;
    bool insidePaused = false; // enough found: goes on when asked to
    int dice = 0;             // opened at random: Dice + 1, offers "another one"
    std::unordered_map<const Post*, int> rank; // search by popularity: place of each post
};

struct ActionItem {
    std::string label;
    std::function<void()> run;
    bool enabled = true;
    int icon = -1; // Icon (phone)
};

struct ActionMenu {
    std::vector<ActionItem> items;
    int sel = 0;
    std::string title;
    float y = 0; // touch: scroll position of the sheet
};

// Tappable area, collected while drawing.
struct Hit {
    SDL_Rect r;
    std::string id;
    std::function<void()> tap, hold;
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
    float dragX = 0, dragY = 0; // touch: picture follows the finger
    bool overlay = true;
    bool initialised = false;
    uint32_t lastInput = 0; // overlay hides after a few seconds
    std::unique_ptr<VideoPlayer> video; // playing media[videoIndex]
    int videoIndex = -1;
    uint32_t volumeUntil = 0;           // show the volume bar until
};

class App {
public:
    enum class Order { New, Hot, Top, Talk, Mix };
    explicit App(AppOptions opt);
    ~App();
    int run();

private:
    // setup
    bool initSdl();
    void startSources();

    // feed data
    void refresh();
    void refreshSource(size_t i);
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
    void tagFollowed(const Post& tag, bool on);
    void updateCompose();
    void drawCompose();
    void sendCompose();
    void insertCreated(const PostPtr& created, const PostPtr& replyTo, const PostPtr& community, int source);
    void loadView(ListView* v, bool more);
    void rebuildView(ListView* v);
    bool viewAlive(const ListView* v, uint64_t serial) const;
    ListView* pushView(std::unique_ptr<ListView> v);
    void applyState(const Post& r, const PostPtr& target);
    void openHref(const Post& p, const LaidRun& run);
    void openViewer(const PostPtr& p, int index);
    void openBookmarks();
    void openSubscriptions(int source);
    void replyTo(const PostPtr& p);
    void runVote(const PostPtr& p, std::vector<int> choices);
    void runDelete(const PostPtr& p);
    void removePost(const std::string& key);
    void publish(Compose req, int source, const std::string& draftKey);
    void stamp(const PostPtr& p, int source);
    int sourceFor(const Post& p) const;
    void openActions(const PostPtr& p);
    void runAction(const PostPtr& p, Action a, bool on);
    void updateActions();
    void updateKeyboard();
    void drawActions();
    void drawKeyboard();
    void activate(const PostPtr& p); // A on a list row
    void drawBody(const Post& p, const Layout& l, int x, int y, int maxLines);
    int pollBlock(const Post& p, int x, int y, int w, bool draw);
    void drawTouchFooter(const PostPtr& p, int x, int y, int w);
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
    void drawImage(ImageEntry* e, const SDL_Rect& r, bool cover, bool alignTop, int radius = 0);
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

    // --- touch interface (Touch.cpp)
    void addHit(const SDL_Rect& r, const std::string& id, std::function<void()> tap, std::function<void()> hold = nullptr);
    void relayout();
    void applyChrome();
    void applyChromeSoon() {
        fling_ = 0;
        dirty_ = true;
    }
    bool navVisible() const;
    void onFinger(const SDL_Event& e);
    void fingerDown(SDL_FingerID id, float x, float y);
    void fingerMove(SDL_FingerID id, float x, float y);
    void fingerUp(SDL_FingerID id, float x, float y, bool cancelled);
    void updateTouch();
    void touchViewer();
    void scrollBy(float dy);
    void scrollList(CardList& l, float dy);
    void goBack();
    void goFeed();
    void renderTouch();
    void drawTouchTop();
    void drawNav();
    void drawSheet();
    void drawPage(ListView& v);
    void drawWelcome();
    void drawTouchViewer();
    void drawTouchToast();
    void button(const SDL_Rect& r, const std::string& label, bool filled, const std::string& id, std::function<void()> fn);
    bool scriptTouch(const std::string& step);
    void writeHits();
    void confirm(const std::string& question, const std::string& yes, std::function<void()> fn);

    // --- accounts, settings (Accounts.cpp)
    void reloadSources();
    void setDemo(bool on);
    void openPage(const std::string& title, std::function<void(std::vector<Row>&)> build);
    void openMenuPage();
    void openAccountsPage();
    void openAccountPage(const std::string& section);
    void openSettingsPage();
    void openStatusPage();
    void openAboutPage();
    void openSelf(int source);
    void openAddAccount();
    void addMastodon(Platform kind, const std::string& instance);
    void addBluesky(const std::string& handle);
    void addLemmy(const std::string& instance, const std::string& user);
    void verifyAccount(const std::string& kind, std::map<std::string, std::string> values);
    void saveAccount(const std::string& kind, const std::map<std::string, std::string>& values);
    void oauthReturn(const std::string& uri);
    void saveUserConfig();
    void pollPlatform();
    void form(nlohmann::json spec, std::function<void(const std::map<std::string, std::string>&)> done);
    // --- search (Search.cpp)
    void openSearchPage();
    void openTagSearch(const std::string& tag);
    ListView* searchView() const;
    void searchInput();
    void searchHome(ListView* v);
    void runSearch(ListView* v, std::string q);
    void showTab(ListView* v);
    void setWhat(ListView* v, Find what);
    void setWhere(ListView* v, int where);
    void setHow(ListView* v, Order o, Period p);
    void searchStep(ListView* v, int key, size_t i);
    void loadSearch(ListView* v, bool more);
    void rebuildSearch(ListView* v);
    void remember(const SearchBox& b);
    std::vector<int> searchSources(Find what) const;
    bool searchable(Find what, int where) const;
    std::string nothingFound(const SearchBox& b) const;
    static const char* placeholder(Find what);
    void openCommunityList(int source, const std::string& listing);
    void openTrends(int source);
    void askInside(const PostPtr& who);
    void openInside(const PostPtr& who, const std::string& q, const Period& when);
    void insideFooter(ListView* v);
    static double profileScore(const Post& p, const std::string& want);
    // --- random community or hashtag (Random.cpp)
    enum class Dice { Any, Communities, Tags };
    // Media.cpp: list of media accounts
    int mediaSource() const;
    void openMedia();
    void readMedia();
    void setMedia(std::vector<MediaEntry> list);
    void loadMedia();
    void pasteMedia();
    void showMedia();
    void searchMedia(ListView* v);
    void chooseMediaLanguage(ListView* v);
    void rebuildMedia(ListView* v);
    std::pair<std::string, std::function<void()>> mediaHeadAction(const std::string& id);
    std::vector<MediaEntry> media_;
    std::map<std::string, PostPtr> mediaCards_; // by handle
    std::time_t mediaLoaded_ = 0;
    uint32_t mediaTried_ = 0;
    bool mediaRead_ = false, mediaLoading_ = false;

    struct DicePool { // what one account offers
        std::vector<PostPtr> items;
        uint32_t loadedMs = 0;
    };
    std::map<int, DicePool> dicePools_; // by source
    std::set<std::string> diceSeen_;    // not twice in one session
    bool diceRolling_ = false;
    std::set<std::string> openBios_; // long descriptions shown in full
    unsigned random();
    std::vector<int> diceSources(Dice d, int where) const;
    void rollDice(Dice d, int where = -1);
    void rollFrom(Dice d, int where, std::vector<int> order);
    bool openFromPool(Dice d, int where, int source);
    void drawDice(int x, int y, int size, SDL_Color c, SDL_Color dots);
    void drawDiceButton(const ListView& v);
    void openFollowedTags();
    void drawSearchTop(ListView& v);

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
    SDL_Texture* screen_ = nullptr; // 640x480 target (handheld); null: draw to the window
    std::unique_ptr<TextRenderer> text_;
    std::unique_ptr<Jobs> jobs_;
    std::unique_ptr<ImageCache> images_;
    std::unique_ptr<Shapes> shapes_;
    std::shared_ptr<SessionStore> sessions_;
    std::vector<SDL_GameController*> pads_;
    TextTheme theme_;
    int fs_ = 17;
    int volume_ = 80; // video volume, saved in settings.ini
    int savedFs_ = 19; // font size to save (a --font-size test override is not saved)

    struct SourceState {
        std::shared_ptr<Source> src;
        bool loading = false;
        bool again = false; // reload wanted while a page was loading
        bool end = false;
        std::string error;
        int count = 0;
        std::time_t lastOk = 0;
        bool tagsLoading = false;   // posts of hashtags followed in this app only
        std::time_t tagUntil = 0;   // their posts are known from here on
        uint32_t loadingSince = 0;  // for the loading screen, 0 = not loading
        uint32_t lastRequestMs = 0; // throttling: earliest next page request
        bool everRequested = false;
    };
    std::vector<SourceState> sources_;
    int epoch_ = 0; // counts account changes; answers of older sources are ignored
    std::vector<std::string> warnings_;
    std::vector<PostPtr> all_;
    CardList feed_;
    struct FilterOption {
        std::string label;
        int platform = -1; // -1 = all
        int source = -1;   // one account (if a platform has several)
    };
    std::vector<FilterOption> filters_;
    // Order of the common feed (saved in settings.ini).
    Order order_ = Order::New;
    std::string pinned_; // key of a post just written: stays on top
    // Top and Talk look at a period and have a pool of posts per period.
    Period period_ = Period::Day;
    bool ranged() const { return order_ == Order::Top || order_ == Order::Talk; }
    int poolKey() const { return ranged() ? 1 + periodKey(period_) : 0; }
    struct Deep { // search for the best posts of one account
        PageCursor cursor;
        int pages = 0, seen = 0;
        std::time_t oldest = 0;
        bool covered = false; // the whole period was searched
        std::unordered_set<std::string> ids;
        std::vector<PostPtr> found;
    };
    std::vector<Deep> deep_; // by source
    struct Pool {
        std::vector<PostPtr> all;
        std::vector<Deep> deep;
        std::vector<char> end;
        uint32_t loadedMs = 0;
        bool complete = false;
    };
    std::map<int, Pool> pools_; // those not in use at the moment
    int gen_ = 0;               // counts pool changes
    int livePages_ = 0;         // pages per account at the last normal reload
    void switchPool(int from);
    void startDeep(size_t i);
    void loadLocalTags(size_t i, std::time_t since, std::time_t until);
    bool anyLoading() const;
    void deepStep(size_t i);
    std::time_t periodStart() const;
    std::string coverageNote() const;
    void orderFeed(std::vector<PostPtr>& items, size_t frozen) const;
    void setOrder(Order o, Period p);
    void openOrderMenu();
    void openPeriodMenu(Order o);
    void openPeriodMenu(Order o, bool active, Period current, std::function<void(Period)> choose);
    void rankPosts(std::vector<PostPtr>& items, size_t frozen, Order order) const;
    std::string orderName(Order o) const;
    std::string orderLabel() const;
    static std::string periodName(const Period& p);
    static bool parseRange(const std::string& from, const std::string& to, Period& out);
    static std::string dateText(std::time_t t); // "14.05.2012"
    void askRange(const Period& current, std::function<void(Period)> done);
    static std::string shortDate(std::time_t t); // "14:05 Uhr", "28.12.", "28.12.25"
    // --- loading screens (Loading.cpp)
    bool feedLoading() const;
    std::string emptyFeedText() const;
    float wave(int y) const;
    void drawSkeleton(int y, bool rows);
    void drawFeedLoading(int y);
    void drawViewLoading(const ListView& v, int y);
    std::string viewLoadingText(const ListView& v) const;
    std::string networks(const std::vector<int>& sources) const;
    std::string feedProgress() const;
    void drawPill(const std::string& s);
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
    std::unordered_map<std::string, std::string> drafts_, draftTitles_; // unsent texts per target
    std::unordered_map<std::string, std::string> sendKeys_; // draft + text -> key against double posting
    std::set<std::string> busyActions_;
    std::map<std::string, std::set<int>> pollPick_;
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
    // touch state
    std::vector<Hit> hits_, pendingHits_;
    SDL_Rect hitClip_{0, 0, 0, 0};
    SDL_Color cardBg_{28, 28, 36, 255};
    struct Finger {
        SDL_FingerID id;
        float x, y;
    };
    std::vector<Finger> fingers_;
    struct Move {
        uint32_t t;
        float x, y;
    };
    std::deque<Move> moves_; // for the fling speed
    float downX_ = 0, downY_ = 0;
    uint32_t downMs_ = 0;
    int downFrames_ = 0; // frames drawn since the finger went down
    bool dragging_ = false, dragVertical_ = false, holdDone_ = false, multi_ = false, stoppedFling_ = false;
    float fling_ = 0;  // pixels per second
    // Automatic slow scrolling
    bool autoScroll_ = false, autoPaused_ = false, autoMoving_ = false, screenOn_ = true;
    int autoSpeed_ = 3;          // 1..10
    uint32_t autoHoldUntil_ = 0; // touched: goes on a little later
    void autoScrollStep(CardList& l, uint32_t dt);
    void drawAutoScroll();
    float pull_ = 0;   // pull to refresh
    float pinchDist_ = 0;
    float chipsX_ = 0; // scroll position of the filter row
    int chipsW_ = 0;
    uint32_t lastTapMs_ = 0;
    float lastTapX_ = 0, lastTapY_ = 0;
    int lastVisible_ = 0;
    bool animating_ = false, dirty_ = true;
    uint32_t pausedMs_ = 0, lastRenderMs_ = 0;
    float density_ = 1;
    Config user_; // the user's config.ini, edited by the accounts screens
    std::map<std::string, std::function<void(const std::map<std::string, std::string>&)>> forms_;
    int formCount_ = 0;
    struct PendingPost {
        Compose req;
        int source = -1;
        int epoch = 0;
    };
    std::map<std::string, PendingPost> pendingPosts_; // by draft key
    bool addingAccount_ = false;
    std::vector<Recent> recent_; // searches
    Find lastWhat_ = Find::All;
    int lastWhere_ = -1;
    int lastHow_ = 0; // order of the search
    Period lastHowPeriod_ = Period::Week;
    int scriptFails_ = 0;
    uint64_t viewSerial_ = 0;

    std::vector<std::string> script_;
    size_t scriptPos_ = 0;
    int scriptWait_ = 0;
    int idleFrames_ = 0;
    bool scriptBtn_[static_cast<int>(Btn::Count)] = {};

    uint64_t frame_ = 0;
    uint32_t nowMs_ = 0;
    bool quit_ = false;
};
