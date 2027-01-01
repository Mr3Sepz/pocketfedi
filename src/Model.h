// Platform-neutral post model. Mastodon statuses, Bluesky posts and Lemmy
// posts/comments are all converted into these structures; the UI only ever
// sees this model.
#pragma once

#include <cstdint>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

enum class Platform { Mastodon, Bluesky, Lemmy, Pixelfed };
constexpr int kPlatformCount = 4;

const char* platformName(Platform p);

// Inline formatting of a span of text.
enum SpanStyle : uint8_t {
    StyleNone = 0,
    StyleBold = 1,
    StyleItalic = 2,
    StyleLink = 4,
    StyleMention = 8,
    StyleTag = 16,
    StyleCode = 32,
    StyleStrike = 64,
    StyleEmoji = 128, // custom emoji: text = ":name:", href = image URL
};

struct Span {
    std::string text;
    uint8_t style = StyleNone;
    std::string href; // for links/mentions/tags
};

enum class BlockKind { Paragraph, Quote, Heading, ListItem, Code, Spoiler };

struct Block {
    BlockKind kind = BlockKind::Paragraph;
    int level = 0; // quote nesting / heading level / list nesting
    std::vector<Span> spans;
};

struct RichText {
    std::vector<Block> blocks;
    bool empty() const;
    std::string plain() const; // for tests and logs
};

enum class MediaKind { Image, Video, Gifv, Audio, Unknown };

struct Media {
    MediaKind kind = MediaKind::Image;
    std::string previewUrl; // small image, also for videos (thumbnail)
    std::string fullUrl;
    std::string videoUrl;   // MP4 / WebM / HLS playlist for videos and GIF-videos
    std::string alt;
    int width = 0, height = 0; // aspect ratio hint, 0 = unknown
};

struct LinkCard {
    std::string url;
    std::string title;
    std::string description;
    std::string imageUrl;
};

struct Author {
    std::string id;          // platform reference for profile lookups
    std::string displayName;
    std::string handle; // @user@instance / @handle.bsky.social / user@instance
    std::string avatarUrl;
};

// Mastodon polls.
struct Poll {
    std::string id;
    struct Option {
        std::string title;
        int votes = 0;
        bool mine = false;
    };
    std::vector<Option> options;
    int votes = 0;
    std::time_t expiresAt = 0;
    bool multiple = false, expired = false, voted = false;
};

struct Post;
using PostPtr = std::shared_ptr<Post>;

// Rows in lists are mostly posts; profiles, hashtags, communities and
// section headers (search results) reuse the same structure.
enum class ItemKind { Post, Account, Tag, Community, Header };

struct Post : std::enable_shared_from_this<Post> {
    ItemKind kind = ItemKind::Post;
    int source = -1;             // index of the account (source) it came from
    Platform platform = Platform::Mastodon;
    std::string id;     // platform id (status id, at:// uri, lemmy post id)
    std::string cid;    // bluesky only
    std::string url;    // web link
    Author author;
    std::time_t createdAt = 0;   // when the post was written
    std::time_t sortTime = 0;    // position in the feed (boost/repost time)

    std::string boostedBy;       // "X hat geteilt"
    std::string boostedById;     // profile reference of the booster
    std::string cursorId;        // Mastodon: id of the outer (boost) status, for paging
    std::string replyTo;         // "Antwort an @x"
    std::string viaTag;          // in the feed because of this followed hashtag (Bluesky)

    // Lemmy
    std::string title;
    std::string community;       // !name@instance

    bool sensitive = false;      // NSFW / sensitive media: images hidden until opened
    std::string contentWarning;  // Mastodon spoiler_text
    RichText body;
    std::vector<Media> media;
    LinkCard card;
    PostPtr quote;               // Bluesky quote post / Mastodon quote

    int replies = 0, boosts = 0, likes = 0, score = 0;
    bool hasScore = false;       // Lemmy shows score instead of likes

    // Own interaction state
    bool liked = false, boosted = false;
    int myVote = 0;              // Lemmy: -1, 0, 1
    std::string likeRef, boostRef; // Bluesky: record URIs needed to undo

    bool bookmarked = false;     // saved (all platforms)
    std::string visibility;      // Mastodon/Pixelfed: public, unlisted, private, direct
    std::vector<std::pair<std::string, std::string>> mentions; // (account id, @handle) for replies
    std::shared_ptr<Poll> poll;

    // Notifications: "♥ X hat favorisiert" etc.; notifId keeps keys unique
    std::string notifLine;
    std::string notifId;

    // Bluesky replies need the thread root
    std::string rootUri, rootCid;

    // ItemKind::Account / Tag / Community
    std::string bannerUrl;
    bool iFollow = false;       // I follow this account / subscribed to the community
    bool followedBy = false;    // the account follows me
    bool isSelf = false;        // own profile / own post
    std::string followRef;      // Bluesky follow record URI; Mastodon: "requested"; Tag: "?" = being asked, "-" = unknown
    std::string numericId;      // Lemmy community id (subscribe, new posts)
    int followers = 0, following = 0, postsCount = 0;
    std::string verified;       // confirmed web sites ("tagesschau.de"), Bluesky: "Bluesky"
    std::time_t lastActive = 0; // newest post, 0 = unknown
    std::string listed;         // from the media list: software of its server; the id is still the handle
    std::string tagName;         // Tag: without '#'; Community: name@host

    std::string parentId;        // reply parent (thread building)
    std::string threadId;        // open this post's thread instead (Lemmy comments in profiles)
    // Nesting depth inside a thread view
    int depth = 0;
    std::string lemmyPath;

    std::string key() const; // unique over platforms
};

// A post plus the replies shown in the detail view (flattened, with depth).
struct Thread {
    PostPtr root;
    std::vector<PostPtr> ancestors; // posts above (Mastodon/Bluesky)
    std::vector<PostPtr> replies;   // depth-first, Post::depth set
};

// Parses ISO-8601 timestamps ("2024-05-01T12:34:56.789Z", "+02:00", or
// without zone = UTC as Lemmy < 0.19 sends them). Returns 0 on failure.
std::time_t parseIsoTime(const std::string& s);
