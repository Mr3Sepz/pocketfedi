// Drawing of list rows: posts, media, link previews, polls, profiles.
// The same code draws the handheld cards (buttons) and the phone cards
// (touch: rounded, with tappable areas registered through addHit()).
#include "App.h"

#include "Http.h"
#include "Platform.h"
#include "RichTextParse.h"
#include "UiConst.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
const SDL_Color kLike{255, 95, 135, 255}, kBoost{90, 205, 125, 255}, kUp{255, 145, 60, 255}, kDown{120, 155, 255, 255},
    kSaved{250, 205, 90, 255};

PostPtr self(const Post& p) { return const_cast<Post&>(p).shared_from_this(); }

// Short text for test scripts ("tap:like|Kurzes").
std::string hitName(const Post& p) {
    std::string t = p.title.empty() ? p.body.plain() : p.title;
    if (t.empty()) t = p.author.displayName;
    for (char& c : t)
        if (c == '\n' || c == ',') c = ' ';
    size_t n = std::min<size_t>(t.size(), 48);
    while (n > 0 && n < t.size() && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
    return t.substr(0, n);
}
} // namespace

void App::addHit(const SDL_Rect& r, const std::string& id, std::function<void()> tap, std::function<void()> hold) {
    if (!touch) return;
    SDL_Rect c = r;
    if (hitClip_.w > 0 && !SDL_IntersectRect(&r, &hitClip_, &c)) return;
    hits_.push_back({c, id, std::move(tap), std::move(hold)});
}

void App::openHref(const Post& p, const LaidRun& run) {
    int si = sourceFor(p);
    std::string text = run.text;
    if (run.span & StyleMention) {
        openProfile(si, run.href.empty() ? text : run.href, text);
    } else if ((run.span & StyleTag) && !text.empty() && text[0] == '!') {
        openCommunity(si, text);
    } else if (run.span & StyleTag) {
        std::string tag = text;
        // A tag broken over two lines: take the name from the link.
        if (std::string t = hashtagOfUrl(run.href); !t.empty()) tag = t;
        else if (!run.href.empty() && run.href.find("://") == std::string::npos) tag = run.href; // Bluesky: the name itself
        openTag(tag);
    } else if (run.href.compare(0, 4, "http") == 0) {
        platform::openUrl(run.href);
    }
}

void App::drawBody(const Post& p, const Layout& l, int x, int y, int maxLines) {
    if (!touch) {
        drawLayout(renderer_, *text_, l, x, y, maxLines, -10, H + 10);
        return;
    }
    PostPtr pp = self(p);
    drawLayout(renderer_, *text_, l, x, y, maxLines, -10, H + 10, [&](const LaidRun& run, const SDL_Rect& r) {
        SDL_Rect big{r.x - S(3), r.y - S(3), r.w + S(6), r.h + S(6)};
        pendingHits_.push_back({big, "link|" + run.text, [this, pp, run] { openHref(*pp, run); }, nullptr});
    });
}

void App::drawImage(ImageEntry* e, const SDL_Rect& r, bool cover, bool alignTop, int radius) {
    SDL_Texture* t = images_->texture(e, nowMs_);
    if (e && e->animated()) animating_ = true;
    if (!t) {
        if (touch) shapes_->roundRect(r, radius, {38, 38, 48, 255});
        else fillRect(r, {24, 24, 32, 255});
        if (!e) return; // no preview image (e.g. Lemmy video without thumbnail)
        if (e->state == ImageEntry::Failed) {
            if (r.w > S(150))
                text_->drawClipped("Bild nicht ladbar: " + e->error, r.x + S(8), r.y + r.h / 2 - S(10), r.w - S(16), fs_ - S(4),
                                   FontStyle::Regular, kDim);
        } else if (!touch) {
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
            src.w = std::max(1, static_cast<int>(th * ra));
            src.x = (tw - src.w) / 2;
        } else { // taller: crop top/bottom
            src.h = std::max(1, static_cast<int>(tw / ra));
            src.y = alignTop ? 0 : (th - src.h) / 2;
        }
    } else {
        if (std::fabs(ia - ra) > 0.01 * ra) fillRect(r, {10, 10, 12, 255});
        if (ia > ra) {
            dst.h = std::max(1, static_cast<int>(std::lround(r.w / ia)));
            dst.y = r.y + (r.h - dst.h) / 2;
        } else {
            dst.w = std::max(1, static_cast<int>(std::lround(r.h * ia)));
            dst.x = r.x + (r.w - dst.w) / 2;
        }
    }
    SDL_RenderCopy(renderer_, t, &src, &dst);
    if (radius > 0) shapes_->maskCorners(r, radius, cardBg_);
}

void App::openViewer(const PostPtr& p, int index) {
    if (p->media.empty()) return;
    images_->forgetFailed(); // a tap on a picture that did not load: once more
    const Media& m = p->media[static_cast<size_t>(std::clamp(index, 0, static_cast<int>(p->media.size()) - 1))];
    if (!m.videoUrl.empty() && platform::native()) {
        platform::playVideo(resolveUrl(m.videoUrl), p->author.displayName, m.kind == MediaKind::Gifv);
        return;
    }
    viewer_ = std::make_unique<Viewer>();
    viewer_->post = p;
    viewer_->index = index;
    viewer_->lastInput = nowMs_;
}

int App::mediaBlock(const Post& p, int x, int y, int w, CardMode mode, bool draw) {
    int n = static_cast<int>(p.media.size());
    if (n == 0) return 0;
    const int rad = touch ? S(10) : 0;
    const int gap = touch ? S(4) : 4;
    bool hidden = p.sensitive && !showSensitive_ && !revealed_.count(p.key());
    PostPtr pp = draw && touch ? self(p) : nullptr;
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
        const int bs = touch ? S(11) : 12, bh = touch ? S(19) : 18;
        int bx = r.x + S(6), by = r.y + r.h - bh - S(touch ? 6 : 4);
        auto badge = [&](const std::string& s, SDL_Color c, int at) {
            float tw = text_->measure(s, bs, FontStyle::Bold);
            SDL_Rect b{at, by, static_cast<int>(tw) + S(10), bh};
            if (touch) shapes_->roundRect(b, S(5), {0, 0, 0, 180});
            else fillRect(b, {0, 0, 0, 180});
            text_->draw(s, at + S(5), by + (bh - text_->lineHeight(bs)) / 2, bs, FontStyle::Bold, c);
            return b.w + S(4);
        };
        if (m.kind == MediaKind::Video || (touch && (m.kind == MediaKind::Gifv || m.kind == MediaKind::Audio))) {
            if (m.kind != MediaKind::Gifv)
                bx += badge(m.kind == MediaKind::Audio ? "Audio" : touch ? "Video" : "\xE2\x96\xB6 Video", kText, bx);
            // play symbol in the middle
            int cs = std::min(S(56), std::min(r.w, r.h) - S(8));
            if (cs > S(24)) {
                SDL_Rect c{r.x + (r.w - cs) / 2, r.y + (r.h - cs) / 2, cs, cs};
                if (touch) {
                    shapes_->roundRect(c, cs / 2, {0, 0, 0, 165});
                    shapes_->icon(Icon::Play, c.x + cs / 4, c.y + cs / 4, cs / 2, kText);
                } else {
                    fillRect(c, {0, 0, 0, 150});
                    float pw = text_->measure("\xE2\x96\xB6", cs / 2, FontStyle::Bold);
                    text_->draw("\xE2\x96\xB6", r.x + (r.w - pw) / 2 + 2, r.y + (r.h - cs) / 2 + cs / 6, cs / 2, FontStyle::Bold, kText);
                }
            }
        }
        if (m.kind == MediaKind::Gifv) bx += badge("GIF", kText, bx);
        if (e && e->animated()) bx += badge("GIF", kText, bx);
        if (!m.alt.empty()) bx += badge("ALT", kText, bx);
    };
    auto hiddenBox = [&](const SDL_Rect& r) {
        if (touch) {
            shapes_->roundRect(r, rad, {52, 38, 42, 255});
            std::string s = "Sensibler Inhalt \xC2\xB7 tippen zum Anzeigen";
            float tw = std::min<float>(text_->measure(s, fs_ - S(3), FontStyle::Bold), r.w - S(20));
            text_->drawClipped(s, r.x + (r.w - tw) / 2, r.y + r.h / 2 - S(11), r.w - S(20), fs_ - S(3), FontStyle::Bold, kWarn);
            std::string key = p.key();
            addHit(r, "reveal|" + hitName(p), [this, key] {
                revealed_.insert(key);
                cardCache_.clear();
            });
            return;
        }
        fillRect(r, {34, 26, 30, 255});
        text_->drawClipped("Sensibler Inhalt \xC2\xB7 X zum Anzeigen", r.x + 10, r.y + r.h / 2 - 11, r.w - 20, fs_ - 3,
                           FontStyle::Bold, kWarn);
    };
    auto tap = [&](const SDL_Rect& r, int i) {
        if (pp) addHit(r, "media" + std::to_string(i) + "|" + hitName(p) + (p.media[static_cast<size_t>(i)].videoUrl.empty() ? "" : "#video|"), [this, pp, i] { openViewer(pp, i); },
                       [this, pp] { openActions(pp); });
    };

    if (mode == CardMode::Compact) {
        int s = S(56);
        if (draw) {
            for (int i = 0; i < n && i < 6; ++i) {
                SDL_Rect r{x + i * (s + gap), y, s, s};
                if (r.x + s > x + w) break;
                if (hidden) fillRect(r, {34, 26, 30, 255});
                else drawImage(images_->get(p.media[i].previewUrl, ImageClass::Preview), r, true, false, rad);
                if (!hidden) tap(r, i);
            }
        }
        return s;
    }

    if (mode == CardMode::Detail) {
        int cy = y;
        for (int i = 0; i < n; ++i) {
            const Media& m = p.media[i];
            const std::string& url = m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl;
            int h = std::clamp(static_cast<int>(w * aspectOf(m, url)), S(40), S(6000));
            if (hidden) h = std::min(h, S(120));
            if (draw && cy + h > 0 && cy < H) {
                SDL_Rect r{x, cy, w, h};
                if (hidden) hiddenBox(r);
                else {
                    ImageEntry* e = images_->get(url, ImageClass::Preview);
                    drawImage(e, r, false, false, rad);
                    badges(m, r, e);
                    tap(r, i);
                }
            }
            cy += h + S(6);
            if (hidden) break;
        }
        return cy - y - S(6);
    }

    // Feed / quote
    int maxH = mode == CardMode::Quote ? S(220) : touch ? std::max(S(260), (H - TOP - SAFE_BOTTOM - S(56)) * 3 / 4) : 400;
    if (n == 1) {
        const Media& m = p.media[0];
        const std::string& url = m.kind == MediaKind::Image ? m.fullUrl : m.previewUrl;
        double aspect = aspectOf(m, url);
        int natural = static_cast<int>(w * aspect);
        int h = std::clamp(natural, S(60), maxH);
        if (hidden) h = std::min(h, S(100));
        if (touch && !hidden && images_->failed(url, ImageClass::Preview)) h = std::min(h, S(90)); // no big empty box
        if (draw && y + h > 0 && y < H) {
            SDL_Rect r{x, y, w, h};
            // Phone: a portrait picture that hits the height limit gets a
            // narrower box instead of black bars.
            if (touch && !hidden && aspect <= 2.0 && natural > h) {
                r.w = std::max(S(120), static_cast<int>(h / aspect));
                r.x = x + (w - r.w) / 2;
            }
            if (hidden) hiddenBox(r);
            else {
                ImageEntry* e = images_->get(url, ImageClass::Preview);
                // Up to 2:1 portrait the whole image is shown (memes keep
                // their bottom line); only really long images are cut.
                bool tall = aspect > 2.0;
                drawImage(e, r, tall, true, rad);
                if (tall) {
                    // a hint in the top corner, visible as soon as the image is
                    if (!touch)
                        for (int k = 0; k < 24; ++k)
                            fillRect({x, y + h - 24 + k, w, 1}, {0, 0, 0, static_cast<Uint8>(k * 8)});
                    std::string s = touch ? "langes Bild \xC2\xB7 tippen" : "\xE2\x96\xBC langes Bild \xC2\xB7 X";
                    int hs = touch ? S(12) : 13;
                    float tw = text_->measure(s, hs, FontStyle::Bold);
                    SDL_Rect b{x + w - static_cast<int>(tw) - S(16), y + S(6), static_cast<int>(tw) + S(10), S(20)};
                    if (touch) shapes_->roundRect(b, S(5), {0, 0, 0, 190});
                    else fillRect(b, {0, 0, 0, 190});
                    text_->draw(s, b.x + S(5), b.y + S(1), hs, FontStyle::Bold, kText);
                }
                badges(m, r, e);
                tap(r, 0);
            }
        }
        return h;
    }
    int h = hidden ? S(100) : (n == 2 ? w * 56 / 100 : w * 66 / 100);
    if (mode == CardMode::Quote) h = std::min(h, S(200));
    if (!draw || y + h < 0 || y > H) return h;
    if (hidden) {
        hiddenBox({x, y, w, h});
        return h;
    }
    int half = (w - gap) / 2, hh = (h - gap) / 2;
    std::vector<SDL_Rect> cells;
    if (n == 2) cells = {{x, y, half, h}, {x + half + gap, y, w - half - gap, h}};
    else if (n == 3) cells = {{x, y, half, h}, {x + half + gap, y, w - half - gap, hh}, {x + half + gap, y + hh + gap, w - half - gap, h - hh - gap}};
    else cells = {{x, y, half, hh}, {x + half + gap, y, w - half - gap, hh}, {x, y + hh + gap, half, h - hh - gap},
                  {x + half + gap, y + hh + gap, w - half - gap, h - hh - gap}};
    for (size_t i = 0; i < cells.size(); ++i) {
        ImageEntry* e = images_->get(p.media[i].previewUrl, ImageClass::Preview);
        drawImage(e, cells[i], true, false, rad);
        badges(p.media[i], cells[i], e);
        tap(cells[i], static_cast<int>(i));
    }
    if (n > 4) {
        SDL_Rect& last = cells.back();
        if (touch) shapes_->roundRect(last, rad, {0, 0, 0, 150});
        else fillRect(last, {0, 0, 0, 150});
        std::string more = "+" + std::to_string(n - 4);
        float tw = text_->measure(more, fs_ + S(8), FontStyle::Bold);
        text_->draw(more, last.x + (last.w - tw) / 2, last.y + last.h / 2 - fs_, fs_ + S(8), FontStyle::Bold, kText);
    }
    return h;
}

int App::linkCard(const Post& p, int x, int y, int w, bool draw) {
    const LinkCard& c = p.card;
    if (c.url.empty()) return 0;
    bool img = !c.imageUrl.empty();
    int thumb = img ? S(72) : 0;
    int tx = x + S(8) + (img ? thumb + S(8) : 0);
    int tw = w - (tx - x) - S(8);
    std::string title = c.title.empty() ? domainOf(c.url) : c.title;
    Layout tl = layoutPlain(*text_, title, tw, fs_ - S(2), FontStyle::Bold, kText);
    Layout dl = layoutPlain(*text_, c.description, tw, fs_ - S(4), FontStyle::Regular, kDim);
    int lines = std::min<int>(2, static_cast<int>(tl.lines.size()));
    int dlines = std::min<int>(2, static_cast<int>(dl.lines.size()));
    const int us = S(12);
    int lh = text_->lineHeight(fs_ - S(2)), dlh = text_->lineHeight(fs_ - S(4)), slh = text_->lineHeight(us);
    int textH = lines * lh + dlines * dlh + slh + S(4);
    int h = std::max(thumb + S(16), textH + S(14));
    if (!draw) return h;
    SDL_Rect box{x, y, w, h};
    if (touch) {
        shapes_->roundRect(box, S(10), kQuoteBg);
        std::string url = c.url;
        addHit(box, "card|" + title, [url] { platform::openUrl(url); });
    } else {
        fillRect(box, kQuoteBg);
        rectOutline(box, {54, 54, 66, 255});
    }
    if (img) {
        SDL_Color keep = cardBg_;
        cardBg_ = kQuoteBg;
        drawImage(images_->get(c.imageUrl, ImageClass::Preview), {x + S(8), y + S(8), thumb, thumb}, true, false, touch ? S(7) : 0);
        cardBg_ = keep;
    }
    int cy = y + S(7);
    drawLayout(renderer_, *text_, tl, tx, cy, lines);
    cy += lines * lh;
    if (dlines) {
        drawLayout(renderer_, *text_, dl, tx, cy, dlines);
        cy += dlines * dlh;
    }
    if (touch) {
        shapes_->icon(Icon::Link, tx, cy + S(3), us + S(1), kAccent);
        text_->drawClipped(domainOf(c.url), tx + us + S(5), cy + S(2), tw - us - S(5), us, FontStyle::Regular, kAccent);
    } else {
        text_->drawClipped("\xF0\x9F\x94\x97 " + domainOf(c.url), tx, cy + 2, tw, 12, FontStyle::Regular, kAccent);
    }
    return h;
}

int App::pollBlock(const Post& p, int x, int y, int w, bool draw) {
    if (!p.poll || p.poll->options.empty()) return 0;
    const Poll& q = *p.poll;
    std::time_t now = std::time(nullptr) + http::clockOffset();
    bool over = q.expired || (q.expiresAt > 0 && q.expiresAt < now);
    int si = sourceFor(p);
    bool open = touch && !over && !q.voted && !p.isSelf && si >= 0 && sources_[si].src->canAct();
    const std::string key = p.key();
    std::set<int>& picked = pollPick_[key];
    if (!open) picked.clear();
    const int size = fs_ - S(1), lh = text_->lineHeight(size), minRow = std::max(lh + S(10), touch ? S(42) : 0), gap = S(5);
    const int mark = S(20), side = S(10); // choice circle, padding
    const int percentW = static_cast<int>(text_->measure("100 %", size, FontStyle::Bold)) + S(8);
    int cy = y, total = 0;
    for (const auto& o : q.options) total += o.votes;
    PostPtr pp = draw && open ? self(p) : nullptr;
    for (size_t i = 0; i < q.options.size(); ++i) {
        const auto& o = q.options[i];
        // Long answers wrap: the whole text must be readable before voting.
        const int textW = w - 2 * side - (open ? mark + side : percentW);
        Layout title = layoutPlain(*text_, (o.mine ? "\xE2\x9C\x93 " : "") + o.title, textW, size, o.mine ? FontStyle::Bold : FontStyle::Regular, kText);
        const int row = std::max(minRow, title.height + S(touch ? 18 : 10));
        if (draw && cy + row > 0 && cy < H) {
            SDL_Rect r{x, cy, w, row};
            int idx = static_cast<int>(i);
            if (touch) shapes_->roundRect(r, S(8), kQuoteBg);
            else fillRect(r, kQuoteBg);
            int tx = x + side;
            if (open) {
                bool on = picked.count(idx) > 0;
                int d = mark;
                SDL_Rect c{tx, cy + (row - d) / 2, d, d};
                shapes_->roundOutline(c, q.multiple ? S(5) : d / 2, on ? kAccent : kDim, on ? kAccent : kQuoteBg);
                if (on) shapes_->icon(Icon::Check, c.x + S(2), c.y + S(2), d - S(4), kBg);
                tx += d + side;
                addHit(r, "poll" + std::to_string(i) + "|" + hitName(p), [this, key, idx, multiple = q.multiple] {
                    std::set<int>& s = pollPick_[key];
                    if (s.count(idx)) s.erase(idx);
                    else {
                        if (!multiple) s.clear();
                        s.insert(idx);
                    }
                    cardCache_.clear();
                });
            } else {
                int pct = total > 0 ? (o.votes * 100 + total / 2) / total : 0;
                int bw = total > 0 ? static_cast<int>(static_cast<double>(w) * o.votes / total) : 0;
                SDL_Color bar = o.mine ? SDL_Color{62, 84, 140, 255} : SDL_Color{52, 52, 68, 255};
                if (bw > S(4)) {
                    if (touch) shapes_->roundRect({x, cy, bw, row}, S(8), bar);
                    else fillRect({x, cy, bw, row}, bar);
                }
                std::string ps = std::to_string(pct) + " %";
                float pw = text_->measure(ps, size, FontStyle::Bold);
                text_->draw(ps, x + w - side - pw, cy + (row - lh) / 2, size, FontStyle::Bold, kText);
            }
            drawLayout(renderer_, *text_, title, tx, cy + (row - title.height) / 2);
        }
        cy += row + gap;
    }
    if (open && !picked.empty()) {
        int bh = S(42);
        if (draw) {
            SDL_Rect r{x, cy, w, bh};
            shapes_->roundRect(r, bh / 2, kAccent);
            float tw = text_->measure("Abstimmen", size, FontStyle::Bold);
            text_->draw("Abstimmen", x + (w - tw) / 2, cy + (bh - lh) / 2, size, FontStyle::Bold, kBg);
            addHit(r, "vote|" + hitName(p), [this, pp] { runVote(pp, {pollPick_[pp->key()].begin(), pollPick_[pp->key()].end()}); });
        }
        cy += bh + gap;
    }
    const int small = fs_ - S(4);
    if (draw) {
        std::string info = fmtCount(q.votes) + (q.votes == 1 ? " Stimme" : " Stimmen");
        if (over) info += "  \xC2\xB7  beendet";
        else if (q.expiresAt > 0) {
            long left = static_cast<long>(q.expiresAt - now);
            info += "  \xC2\xB7  noch " + (left >= 172800 ? std::to_string(left / 86400) + " Tage"
                                          : left >= 3600   ? std::to_string(left / 3600) + " Std."
                                                           : std::to_string(std::max(1L, left / 60)) + " Min.");
        }
        if (q.multiple) info += "  \xC2\xB7  Mehrfachauswahl";
        text_->drawClipped(info, x, cy, w, small, FontStyle::Regular, kDim);
    }
    return cy + text_->lineHeight(small) - y;
}

int App::card(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw) {
    if (p.kind != ItemKind::Post) return specialCard(p, x, y, w, mode, selected, draw);
    const bool quote = mode == CardMode::Quote;
    const bool compact = mode == CardMode::Compact;
    const int stripe = quote || touch ? 0 : 4;
    const int pad = quote ? S(touch ? 10 : 8) : S(touch ? 12 : 10);
    const int ix = x + stripe + pad;
    const int iw = w - stripe - 2 * pad;
    const SDL_Color bgc = quote ? kQuoteBg : selected && !touch ? kCardSel : kCard;
    PostPtr pp;
    const SDL_Color outerBg = cardBg_;
    if (draw) {
        int h = card(p, x, y, w, mode, selected, false);
        if (y > H || y + h < 0) return h;
        SDL_Rect bg{x, y, w, h};
        cardBg_ = bgc;
        if (touch) {
            pp = self(p);
            shapes_->roundRect(bg, S(quote ? 10 : 14), bgc);
            bool isRoot = !views_.empty() && views_.back()->kind == ViewKind::Thread && views_.back()->post == pp;
            addHit(bg, (quote ? "quote|" : "post|") + hitName(p),
                   [this, pp, isRoot] {
                       if (!isRoot && !pp->id.empty()) openThread(pp);
                   },
                   [this, pp] { openActions(pp); });
        } else {
            fillRect(bg, bgc);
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
    }
    CardCache& cc = cache(p, iw, mode);
    int cy = y + pad;
    const int small = fs_ - S(4);
    const int smallLh = text_->lineHeight(small);

    // Boost / reply line
    std::string meta;
    const bool boosted = !p.boostedBy.empty();
    const bool viaTag = !boosted && !p.viaTag.empty();
    if (boosted) meta = (touch ? "" : "\xE2\x86\xBB ") + p.boostedBy + " hat geteilt";
    else if (viaTag) meta = "Du folgst #" + p.viaTag;
    else if (!p.replyTo.empty() && !quote)
        meta = std::string(touch ? "" : "\xE2\x86\xA9 ") + (p.replyTo == "Antwort" ? "Antwort" : p.replyTo == "Thread" ? "Thread wird fortgesetzt" : "Antwort an " + p.replyTo);
    if (!p.notifLine.empty() && !quote) {
        if (draw) text_->drawClipped(p.notifLine, ix, cy, iw, small + S(1), FontStyle::Bold, kAccent);
        cy += text_->lineHeight(small + S(1)) + S(touch ? 8 : 2);
    }
    if (!meta.empty() && !quote) {
        if (draw) {
            int mx = ix;
            if (touch && !viaTag) {
                shapes_->icon(boosted ? Icon::Boost : Icon::Reply, ix, cy + (smallLh - small) / 2, small, kDim);
                mx += small + S(6);
                if (boosted && !p.boostedById.empty())
                    addHit({ix, cy - S(6), iw * 3 / 4, smallLh + S(10)}, "booster|" + p.boostedBy, [this, pp] {
                        openProfile(sourceFor(*pp), pp->boostedById, pp->boostedBy);
                    });
            }
            text_->drawClipped(meta, mx, cy, ix + iw - mx, small, FontStyle::Regular, kDim);
        }
        cy += smallLh + S(touch ? 6 : 2);
    }

    // Header
    std::string when = timeAgo(p.createdAt);
    float whenW = text_->measure(when, small, FontStyle::Regular);
    std::string pn = platformLabel(p);
    float pnW = touch ? text_->measure(pn, small - S(1), FontStyle::Bold) : 0;
    auto profile = [&](const SDL_Rect& r) {
        if (touch && !p.author.id.empty())
            addHit(r, "author|" + p.author.displayName, [this, pp] { openProfile(sourceFor(*pp), pp->author.id, pp->author.displayName); });
    };
    if (!p.title.empty()) {
        // Lemmy post: community line + title
        if (draw && touch) {
            float right = ix + iw - std::max(whenW, pnW) - S(10);
            float cw = text_->drawClipped("!" + p.community, ix, cy, right - ix, small + S(1), FontStyle::Bold, platformColor(Platform::Lemmy));
            addHit({ix - S(4), cy - S(8), static_cast<int>(cw) + S(8), smallLh + S(12)}, "community|" + p.community,
                   [this, pp] { openCommunity(sourceFor(*pp), pp->community); });
            float aw = text_->drawClipped(p.author.handle, ix, cy + smallLh + S(2), right - ix, small, FontStyle::Regular, kDim);
            profile({ix - S(4), cy + smallLh, static_cast<int>(aw) + S(8), smallLh + S(8)});
            text_->draw(when, ix + iw - whenW, cy, small, FontStyle::Regular, kDim);
            if (!quote) text_->draw(pn, ix + iw - pnW, cy + smallLh + S(2), small - S(1), FontStyle::Bold, platformColor(p.platform));
        } else if (draw) {
            float cx = static_cast<float>(ix);
            cx += text_->drawClipped("!" + p.community, cx, cy, iw * 0.6f, small, FontStyle::Bold,
                                     platformColor(Platform::Lemmy));
            text_->drawClipped("  " + p.author.handle, cx, cy, ix + iw - whenW - 8 - cx, small, FontStyle::Regular, kDim);
            text_->draw(when, ix + iw - whenW, cy, small, FontStyle::Regular, kDim);
        }
        cy += touch ? 2 * smallLh + S(8) : smallLh + 3;
        int maxTitle = mode == CardMode::Detail ? -1 : compact ? 2 : 4;
        int lines = maxTitle < 0 ? static_cast<int>(cc.title.lines.size())
                                 : std::min<int>(maxTitle, static_cast<int>(cc.title.lines.size()));
        if (draw) drawLayout(renderer_, *text_, cc.title, ix, cy, lines, -1000, H + 1000);
        if (lines > 0) cy += cc.title.lines[lines - 1].y + cc.title.lines[lines - 1].height;
        cy += S(4);
    } else {
        int av = quote || compact || p.platform == Platform::Lemmy ? S(26) : S(touch ? 44 : 40);
        const bool large = av >= S(40);
        if (draw) {
            SDL_Rect ar{ix, cy, av, av};
            int ar_r = touch ? av / 2 : 0;
            if (!p.author.avatarUrl.empty()) drawImage(images_->get(p.author.avatarUrl, ImageClass::Avatar), ar, true, false, ar_r);
            else if (touch) shapes_->roundRect(ar, ar_r, {60, 60, 76, 255});
            else fillRect(ar, {50, 50, 62, 255});
            int nx = ix + av + S(touch ? 10 : 8);
            int nameSize = large ? fs_ - S(1) : fs_ - S(3);
            float maxName = static_cast<float>(ix + iw - nx) - whenW - S(10);
            if (large) {
                int lh1 = text_->lineHeight(nameSize);
                int ty = touch ? cy + (av - lh1 - smallLh) / 2 : cy;
                text_->drawClipped(p.author.displayName, nx, ty, maxName, nameSize, FontStyle::Bold, kText);
                text_->drawClipped(p.author.handle, nx, ty + lh1, ix + iw - nx - (touch ? pnW + S(8) : 0), small, FontStyle::Regular, kDim);
                if (touch) text_->draw(pn, ix + iw - pnW, ty + lh1, small - S(1), FontStyle::Bold, platformColor(p.platform));
                text_->draw(when, ix + iw - whenW, ty, small, FontStyle::Regular, kDim);
            } else {
                float nw = text_->drawClipped(p.author.displayName, nx, cy + S(2), maxName * 0.6f, nameSize, FontStyle::Bold,
                                              kText);
                text_->drawClipped("  " + p.author.handle, nx + nw, cy + S(3), maxName - nw, small, FontStyle::Regular, kDim);
                text_->draw(when, ix + iw - whenW, cy + S(3), small, FontStyle::Regular, kDim);
            }
            if (!quote) profile({ix - S(4), cy - S(4), iw * 7 / 10, av + S(8)});
        }
        cy += av + S(touch ? 8 : 6);
    }

    // Content warning
    const bool shown = touch && revealed_.count(p.key()) > 0;
    bool cwHidden = !p.contentWarning.empty() && mode != CardMode::Detail && !shown;
    if (!p.contentWarning.empty()) {
        int h = cc.cw.height + S(10);
        if (draw) {
            SDL_Rect box{ix, cy, iw, h};
            if (touch) shapes_->roundRect(box, S(8), {62, 52, 30, 255});
            else fillRect(box, {48, 40, 24, 255});
            drawLayout(renderer_, *text_, cc.cw, ix + S(6), cy + S(5));
        }
        cy += h + S(6);
        if (cwHidden) {
            const char* t = touch ? "Inhalt verborgen \xC2\xB7 tippen zum Anzeigen" : "Inhalt verborgen \xC2\xB7 A zum Lesen";
            if (draw) {
                text_->draw(t, ix, cy, small, FontStyle::Italic, touch ? kAccent : kDim);
                std::string key = p.key();
                addHit({ix, cy - h - S(6), iw, h + smallLh + S(12)}, "reveal|" + p.contentWarning, [this, key] {
                    revealed_.insert(key);
                    cardCache_.clear();
                });
            }
            cy += smallLh + S(4);
        }
    }

    // Body
    if (!cwHidden && !cc.body.lines.empty()) {
        int maxLines = mode == CardMode::Detail ? -1 : compact ? 3 : quote ? 5 : touch ? 14 : 9;
        int total = static_cast<int>(cc.body.lines.size());
        int lines = maxLines < 0 ? total : std::min(maxLines, total);
        if (draw) drawBody(p, cc.body, ix, cy, lines);
        cy += cc.body.lines[lines - 1].y + cc.body.lines[lines - 1].height;
        if (lines < total) {
            if (draw) text_->draw(touch ? "\xE2\x80\xA6 weiterlesen" : "\xE2\x80\xA6 weiterlesen (A)", ix, cy, small, FontStyle::Italic, kAccent);
            cy += smallLh;
        }
        cy += S(touch ? 8 : 6);
    }

    // Media
    if (!cwHidden || mode == CardMode::Detail) {
        int mh = mediaBlock(p, ix, cy, iw, mode, draw);
        if (mh > 0) cy += mh + S(8);
        if (!compact) {
            int ph = pollBlock(p, ix, cy, iw, draw);
            if (ph > 0) cy += ph + S(8);
        }
    }
    // Links go on top of the card's own area (and of "tap to open").
    if (draw && touch) {
        for (Hit& h : pendingHits_) addHit(h.r, h.id, std::move(h.tap));
        pendingHits_.clear();
    }
    // Link preview
    if (!quote && !compact) {
        int lh = linkCard(p, ix, cy, iw, draw);
        if (lh > 0) cy += lh + S(8);
    }
    // Quote
    if (p.quote && !quote) {
        int qh = card(*p.quote, ix, cy, iw, CardMode::Quote, false, draw);
        cy += qh + S(8);
    }

    // Footer
    if (!quote) {
        if (touch) {
            if (draw) drawTouchFooter(pp, ix, cy, iw);
            cy += S(36);
        } else {
            if (draw) drawFooter(p, ix, cy, iw, small);
            cy += smallLh;
        }
    } else {
        cy -= S(6);
    }
    if (draw) cardBg_ = outerBg;
    return cy - y + (touch && !quote ? S(6) : pad);
}

void App::drawTouchFooter(const PostPtr& p, int x, int y, int w) {
    const int h = S(36), is = S(19), ts = fs_ - S(4);
    const std::string name = hitName(*p);
    int si = sourceFor(*p);
    const int n = 5;
    const int cell = w / n;
    int k = 0;
    auto button = [&](Icon ic, const std::string& label, SDL_Color c, const std::string& id, std::function<void()> fn) {
        int bx = x + k * cell;
        if (k == n - 1) bx = x + w - is; // last one flush right
        shapes_->icon(ic, bx, y + (h - is) / 2, is, c);
        if (!label.empty()) text_->draw(label, bx + is + S(5), y + (h - text_->lineHeight(ts)) / 2, ts, FontStyle::Regular, c);
        addHit({x + k * cell - S(8), y - S(4), cell, h + S(10)}, id + "|" + name, std::move(fn));
        ++k;
    };
    auto cnt = [](int v) { return v > 0 ? fmtCount(v) : std::string(); };
    button(p->hasScore ? Icon::Chat : Icon::Reply, cnt(p->replies), kDim, "reply", [this, p] { replyTo(p); });
    if (p->hasScore) {
        button(Icon::Up, fmtCount(p->score), p->myVote > 0 ? kUp : kDim, "up", [this, p] { runAction(p, Action::Upvote, p->myVote <= 0); });
        button(Icon::Down, "", p->myVote < 0 ? kDown : kDim, "down", [this, p] { runAction(p, Action::Downvote, p->myVote >= 0); });
    } else {
        bool closed = p->visibility == "private" || p->visibility == "direct";
        button(closed ? Icon::Lock : Icon::Boost, cnt(p->boosts), p->boosted ? kBoost : closed ? kFaint : kDim, "boost", [this, p, closed] {
            if (closed && !p->isSelf) toast("Dieser Beitrag ist nicht \xC3\xB6" "ffentlich und kann nicht geteilt werden");
            else runAction(p, Action::Boost, !p->boosted);
        });
        button(p->liked ? Icon::HeartFull : Icon::Heart, cnt(p->likes), p->liked ? kLike : kDim, "like",
               [this, p] { runAction(p, Action::Like, !p->liked); });
    }
    button(p->bookmarked ? Icon::BookmarkFull : Icon::Bookmark, "", p->bookmarked ? kSaved : kDim, "save",
           [this, p] { runAction(p, Action::Bookmark, !p->bookmarked); });
    button(Icon::More, "", kDim, "more", [this, p] { openActions(p); });
    (void)si;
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
            SDL_Rect g{CARD_X + (d - 1) * DEPTH_INDENT + S(5), y - GAP, S(2), h + GAP};
            fillRect(g, {60, 60, 74, 255});
        }
        return h;
    };
    int top = static_cast<int>(std::lround(l.y));
    if (touch) top += static_cast<int>(pull_);
    int cy = top;
    for (int i = l.sel; i < n && cy < H; ++i) cy += drawItem(i, cy) + GAP;
    cy = top;
    for (int i = l.sel - 1; i >= 0; --i) {
        int ind = indentOf(i);
        int h = card(*l.items[i], CARD_X + ind, 0, CARD_W - ind, l.modes[i], false, false);
        cy -= h + GAP;
        if (cy + h < 0) break;
        drawItem(i, cy);
    }
}

void App::drawFooter(const Post& p, int x, int y, int w, int size) {
    float cx = static_cast<float>(x);
    auto seg = [&](const std::string& s, SDL_Color c, bool bold = false) {
        cx += text_->draw(s, cx, y, size, bold ? FontStyle::Bold : FontStyle::Regular, c);
        cx += size * 1.2f;
    };
    if (p.hasScore) {
        SDL_Color c = p.myVote > 0 ? kUp : p.myVote < 0 ? kDown : kDim;
        std::string arrow = p.myVote < 0 ? "\xE2\x96\xBC " : "\xE2\x96\xB2 ";
        seg(arrow + fmtCount(p.score), c, p.myVote != 0);
        seg("\xF0\x9F\x92\xAC " + fmtCount(p.replies), kDim);
    } else {
        seg("\xE2\x86\xA9 " + fmtCount(p.replies), kDim);
        seg("\xE2\x87\x84 " + fmtCount(p.boosts), p.boosted ? kBoost : kDim, p.boosted);
        seg("\xE2\x99\xA5 " + fmtCount(p.likes), p.liked ? kLike : kDim, p.liked);
    }
    if (p.bookmarked) seg("\xE2\x98\x85", kSaved, true);
    std::string pn = platformLabel(p);
    float pw = text_->measure(pn, size, FontStyle::Bold);
    text_->draw(pn, x + w - pw, y, size, FontStyle::Bold, platformColor(p.platform));
}

namespace {
std::string firstLetter(const std::string& s) {
    size_t n = 1;
    while (n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) ++n;
    std::string c = s.substr(0, n);
    if (c.size() == 1) c[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(c[0])));
    return c;
}
} // namespace

// ============================================================ list rows

std::string App::platformLabel(const Post& p) const {
    std::string name = platformName(p.platform);
    // Accounts/posts from other servers reached through a Mastodon/Pixelfed
    // account (Lemmy users, Threads, Bluesky bridge ...): "via Mastodon".
    if ((p.platform == Platform::Mastodon || p.platform == Platform::Pixelfed) && p.source >= 0 && !touch &&
        p.source < static_cast<int>(sources_.size())) {
        std::string host = sources_[p.source].src->label();
        const std::string& h = p.author.handle;
        if (!host.empty() && h.size() > host.size() + 1 &&
            h.compare(h.size() - host.size() - 1, std::string::npos, "@" + host) != 0)
            return "via " + name;
    }
    return name;
}

int App::specialCard(const Post& p, int x, int y, int w, CardMode mode, bool selected, bool draw) {
    const int small = fs_ - S(4);
    const int smallLh = text_->lineHeight(small);
    if (p.kind == ItemKind::Header) {
        int h = text_->lineHeight(fs_) + S(8);
        if (draw) {
            text_->draw(p.title, x + S(6), y + S(6), fs_, FontStyle::Bold, kDim);
            ListView* sv = touch ? searchView() : nullptr;
            if (p.id == "header:more" && touch) {
                const char* go = "weiter zur\xC3\xBC" "ck \xE2\x80\xBA";
                float tw = text_->measure(go, fs_ - S(2), FontStyle::Bold);
                text_->draw(go, x + w - tw - S(8), y + S(7), fs_ - S(2), FontStyle::Bold, kAccent);
                addHit({x, y - S(6), w, h + S(12)}, "searchon", [this] {
                    ListView* v = views_.back().get();
                    v->insidePaused = false;
                    v->insideSteps = 0;
                    v->pagers[0].lastMs = nowMs_ - 4000;
                    loadView(v, true);
                });
            }
            if (auto [label, tap] = p.id.compare(0, 13, "header:media:") == 0 ? mediaHeadAction(p.id) : decltype(mediaHeadAction("")){}; tap) {
                const float tw = text_->measure(label, fs_ - S(2), FontStyle::Bold);
                text_->draw(label, x + w - tw - S(8), y + S(7), fs_ - S(2), FontStyle::Bold, kAccent);
                addHit({x, y - S(4), w, h + S(8)}, "media|" + p.id.substr(13), tap);
            }
            if (sv && sv->box->what == Find::All) {
                Find to = p.title == "Profile" ? Find::Accounts : p.title == "Hashtags" ? Find::Tags : p.title == "Communities" ? Find::Communities : Find::Posts;
                float tw = text_->measure("alle \xE2\x80\xBA", fs_ - S(2), FontStyle::Bold);
                text_->draw("alle \xE2\x80\xBA", x + w - tw - S(8), y + S(7), fs_ - S(2), FontStyle::Bold, kAccent);
                addHit({x, y, w, h}, "all|" + p.title, [this, sv, to] { setWhat(sv, to); });
            }
            if (!touch) fillRect({x + 6, y + h - 2, w - 12, 1}, {60, 60, 74, 255});
            if (selected && !touch) fillRect({x, y + 4, 3, h - 6}, kAccent);
        }
        return h;
    }
    const bool big = mode == CardMode::Detail;
    const int pad = S(touch ? 12 : 10), stripe = touch ? 0 : 4;
    int ix = x + stripe + pad, iw = w - stripe - 2 * pad;
    const SDL_Color bgc = selected && !touch ? kCardSel : kCard;
    PostPtr pp;
    if (draw) {
        int h = specialCard(p, x, y, w, mode, selected, false);
        if (y > H || y + h < 0) return h;
        cardBg_ = bgc;
        if (touch) {
            pp = self(p);
            shapes_->roundRect({x, y, w, h}, S(14), bgc);
            std::string id = p.kind == ItemKind::Tag ? "tag|" + p.tagName : (big ? "profile|" : "account|") + p.author.displayName;
            if (!big) addHit({x, y, w, h}, id, [this, pp] { activate(pp); }, [this, pp] { openActions(pp); });
        } else {
            fillRect({x, y, w, h}, bgc);
            fillRect({x, y, stripe, h}, platformColor(p.platform));
            if (selected) {
                SDL_Color c = platformColor(p.platform);
                fillRect({x, y, w, 2}, {c.r, c.g, c.b, 160});
            }
        }
    }
    int cy = y + pad;

    if (p.kind == ItemKind::Tag) {
        if (draw) {
            const int si = sourceFor(p);
            int tw = iw;
            const bool can = si >= 0 && sources_[si].src->canFollowTags() && p.followRef != "-";
            if (touch && can) {
                const bool known = p.followRef != "?", on = p.iFollow;
                const std::string label = !known ? "\xE2\x80\xA6" : on ? "Entfolgen" : "Folgen";
                const int ts = fs_ - S(2), bh = S(36), bw = S(104);
                SDL_Rect r{ix + iw - bw, y + (specialCard(p, x, y, w, mode, selected, false) - bh) / 2, bw, bh};
                if (known && !on) shapes_->roundRect(r, bh / 2, kAccent);
                else shapes_->roundOutline(r, bh / 2, {92, 92, 112, 255}, kCard);
                text_->draw(label, r.x + (bw - text_->measure(label, ts, FontStyle::Bold)) / 2, r.y + (bh - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold,
                            known && !on ? kBg : kText);
                if (known) addHit({r.x - S(6), r.y - S(6), bw + S(12), bh + S(12)}, "tagfollow|" + std::string(platformName(p.platform)) + "|" + p.tagName, [this, pp, on] { runFollow(pp, !on); });
                tw -= bw + S(10);
            } else if (!touch && can && p.iFollow) {
                const char* f = "\xE2\x9C\x93 du folgst";
                text_->draw(f, ix + iw - text_->measure(f, small, FontStyle::Bold), cy, small, FontStyle::Bold, kAccent);
            }
            text_->drawClipped("#" + p.tagName, ix, cy, tw, fs_ + S(2), FontStyle::Bold, kAccent);
            std::string info = p.notifLine;
            if (info.empty()) {
                info = platformName(p.platform);
                if (can) info += "  \xC2\xB7  " + sources_[si].src->displayName();
                if (p.postsCount > 0) info += "  \xC2\xB7  " + fmtCount(p.postsCount) + " in 7 Tagen";
            }
            text_->drawClipped(info, ix, cy + text_->lineHeight(fs_ + S(2)), tw, small, FontStyle::Regular, kDim);
        }
        return text_->lineHeight(fs_ + S(2)) + smallLh + 2 * pad;
    }

    // Account / Community
    if (!p.notifLine.empty()) {
        if (draw) text_->drawClipped(p.notifLine, ix, cy, iw, small + S(1), FontStyle::Bold, kAccent);
        cy += text_->lineHeight(small + S(1)) + S(touch ? 8 : 4);
    }
    if (big && !p.bannerUrl.empty()) {
        int bh = S(110);
        if (draw) {
            SDL_Rect br{x + stripe, y, w - stripe, bh};
            drawImage(images_->get(p.bannerUrl, ImageClass::Preview), br, true, false);
            if (touch) { // only the upper two corners
                SDL_Rect clip{br.x, br.y, br.w, S(14)};
                SDL_RenderSetClipRect(renderer_, &clip);
                shapes_->maskCorners(br, S(14), kBg);
                SDL_RenderSetClipRect(renderer_, nullptr);
            }
        }
        cy = y + bh - S(30);
    }
    int av = big ? S(touch ? 72 : 64) : S(44);
    if (draw) {
        SDL_Rect ar{ix, cy, av, av};
        if (big && touch) shapes_->roundRect({ar.x - S(3), ar.y - S(3), av + S(6), av + S(6)}, av / 2 + S(3), bgc);
        else if (big) fillRect({ar.x - 2, ar.y - 2, av + 4, av + 4}, bgc);
        if (!p.author.avatarUrl.empty()) {
            ImageEntry* e = images_->get(p.author.avatarUrl, big && touch ? ImageClass::Preview : ImageClass::Avatar);
            SDL_Texture* t = big && touch ? images_->texture(e, nowMs_) : nullptr;
            int side = t ? std::min(e->w, e->h) : 0;
            // Over the banner the picture has to be really round.
            if (!t || !shapes_->circleImage(t, {(e->w - side) / 2, (e->h - side) / 2, side, side}, e->w, e->h, ar))
                drawImage(e, ar, true, false, touch ? av / 2 : 0);
        } else if (touch) shapes_->roundRect(ar, av / 2, {60, 60, 76, 255});
        else fillRect(ar, {50, 50, 62, 255});
    }
    int nx = ix + av + S(10);
    int textTop = big && !p.bannerUrl.empty() ? cy + S(32) : cy;
    int nameSize = big ? fs_ + S(2) : fs_;
    if (draw) {
        int nw = ix + iw - nx;
        if (touch && !big && !p.listed.empty()) { // media list: follow right here
            const bool on = p.iFollow;
            const std::string label = p.followRef == "requested" ? "Angefragt" : on ? "Entfolgen" : "Folgen";
            const int ts = fs_ - S(2), bh = S(36), bw = S(104);
            SDL_Rect r{ix + iw - bw, cy + (av - bh) / 2, bw, bh};
            if (!on) shapes_->roundRect(r, bh / 2, kAccent);
            else shapes_->roundOutline(r, bh / 2, {92, 92, 112, 255}, kCard);
            text_->draw(label, r.x + (bw - text_->measure(label, ts, FontStyle::Bold)) / 2, r.y + (bh - text_->lineHeight(ts)) / 2, ts, FontStyle::Bold, on ? kText : kBg);
            addHit({r.x - S(6), r.y - S(6), bw + S(12), bh + S(12)}, "listfollow|" + p.author.handle, [this, pp, on] { runFollow(pp, !on); });
            nw -= bw + S(10);
            // No picture without asking every server: the first letter instead.
            const std::string first = firstLetter(p.author.displayName);
            text_->draw(first, ix + (av - text_->measure(first, fs_ + S(4), FontStyle::Bold)) / 2, cy + (av - text_->lineHeight(fs_ + S(4))) / 2, fs_ + S(4), FontStyle::Bold, kDim);
        }
        text_->drawClipped(p.author.displayName, nx, textTop, nw, nameSize, FontStyle::Bold, kText);
        text_->drawClipped(p.author.handle, nx, textTop + text_->lineHeight(nameSize), nw, small,
                           FontStyle::Regular, kDim);
    }
    cy = std::max(cy + av, textTop + text_->lineHeight(nameSize) + smallLh) + S(6);

    // Bio / description
    CardCache& cc = cache(p, iw, big ? CardMode::Detail : CardMode::Compact);
    if (!cc.body.lines.empty()) {
        int total = static_cast<int>(cc.body.lines.size());
        // Communities often have pages of rules: folded, so that posts are in sight.
        const bool folds = touch && big && total > 9, folded = folds && !openBios_.count(p.key());
        int lines = folded ? 6 : big ? total : std::min(2, total);
        if (draw) {
            drawBody(p, cc.body, ix, cy, lines);
            if (big)
                for (Hit& h : pendingHits_) addHit(h.r, h.id, std::move(h.tap));
            pendingHits_.clear();
        }
        cy += cc.body.lines[lines - 1].y + cc.body.lines[lines - 1].height + S(6);
        if (folds) {
            const int bh = text_->lineHeight(fs_ - S(1)) + S(10);
            if (draw) {
                text_->draw(folded ? "Mehr anzeigen" : "Weniger anzeigen", ix, cy + S(3), fs_ - S(1), FontStyle::Bold, kAccent);
                addHit({x, cy - S(4), w, bh + S(8)}, "biomore", [this, key = p.key()] {
                    if (!openBios_.erase(key)) openBios_.insert(key);
                    dirty_ = true;
                });
            }
            cy += bh;
        }
    }
    if (!p.verified.empty()) {
        const std::string v = "\xE2\x9C\x93 " + (p.verified == "Bluesky" ? std::string("von Bluesky best\xC3\xA4tigt") : "best\xC3\xA4tigte Webseite: " + p.verified);
        if (draw) text_->drawClipped(v, ix, cy, iw, small, FontStyle::Bold, {96, 200, 130, 255});
        cy += smallLh + S(2);
    }
    // Relationship
    std::string rel;
    if (p.isSelf) rel = "Das bist du";
    else if (p.kind == ItemKind::Community && p.iFollow) rel = "\xE2\x9C\x93 abonniert";
    else if (p.followRef == "requested") rel = "Anfrage gesendet";
    else if (p.iFollow && p.followedBy) rel = "\xE2\x9C\x93 ihr folgt euch";
    else if (p.iFollow) rel = "\xE2\x9C\x93 du folgst";
    else if (p.followedBy) rel = "folgt dir";
    if (!rel.empty()) {
        if (draw) text_->draw(rel, ix, cy, small, FontStyle::Bold, kAccent);
        cy += smallLh + S(2);
    }
    // Counts
    int si = sourceFor(p);
    bool lists = touch && big && p.kind == ItemKind::Account && si >= 0 && sources_[si].src->supportsFollowLists();
    if (lists) {
        // Tappable numbers + buttons
        int rowH = S(46), cw = iw / 3;
        if (draw) {
            auto cell = [&](int i, int value, const std::string& label, std::function<void()> fn) {
                int cx = ix + i * cw;
                text_->draw(fmtCount(value), cx, cy, fs_, FontStyle::Bold, kText);
                text_->draw(label, cx, cy + text_->lineHeight(fs_), small, FontStyle::Regular, fn ? kAccent : kDim);
                if (fn) addHit({cx - S(6), cy - S(2), cw, rowH}, "count|" + label, std::move(fn));
            };
            std::string ref = p.author.id, name = p.author.displayName;
            cell(0, p.postsCount, "Beitr\xC3\xA4ge", nullptr);
            cell(1, p.following, "Folgt", [this, si, ref, name] { openFollows(si, ref, false, name); });
            cell(2, p.followers, "Follower", [this, si, ref, name] { openFollows(si, ref, true, name); });
        }
        cy += rowH;
    } else {
        std::string counts;
        if (p.kind == ItemKind::Community) {
            counts = fmtCount(p.followers) + " Abonnenten  \xC2\xB7  " + fmtCount(p.postsCount) + " Beitr\xC3\xA4ge";
        } else if (!p.listed.empty()) {
            if (p.followers > 0) counts = fmtCount(p.followers) + " Follower";
            if (p.lastActive > 0) counts += std::string(counts.empty() ? "" : "  \xC2\xB7  ") + "zuletzt " + dateText(p.lastActive);
        } else if (p.platform == Platform::Lemmy) {
            counts = fmtCount(p.postsCount) + " Beitr\xC3\xA4ge  \xC2\xB7  " + fmtCount(p.following) + " Kommentare";
        } else if (p.postsCount + p.followers + p.following > 0 || !touch) {
            counts = fmtCount(p.postsCount) + " Beitr\xC3\xA4ge  \xC2\xB7  folgt " + fmtCount(p.following) + "  \xC2\xB7  " +
                     fmtCount(p.followers) + " Follower";
        }
        if (draw) {
            std::string pn = p.listed.empty() ? platformLabel(p) : p.listed;
            float pw = text_->measure(pn, small, FontStyle::Bold);
            text_->drawClipped(counts, ix, cy, std::min<float>(iw * 0.8f, iw - pw - S(8)), small, FontStyle::Regular, kDim);
            text_->draw(pn, ix + iw - pw, cy, small, FontStyle::Bold, platformColor(p.platform));
        }
        cy += smallLh;
    }
    // Buttons on the profile / community page
    if (touch && big && si >= 0 && sources_[si].src->canAct()) {
        const int bh = S(40), gap = S(8);
        const bool community = p.kind == ItemKind::Community;
        const bool canFollow = community || (!p.isSelf && p.platform != Platform::Lemmy);
        cy += S(8);
        if (draw) {
            struct B {
                std::string label;
                bool filled;
                std::function<void()> fn;
            };
            std::vector<B> bs;
            if (canFollow) {
                bool on = p.iFollow || p.followRef == "requested";
                bs.push_back({community ? (on ? "Abonniert" : "Abonnieren") : p.followRef == "requested" ? "Angefragt" : on ? "Entfolgen" : "Folgen",
                              !on, [this, pp, on] { runFollow(pp, !on); }});
            }
            if (sources_[si].src->composeCaps().post) {
                if (community) bs.push_back({"Neuer Beitrag", false, [this, pp, si] { openCompose(si, nullptr, pp, ""); }});
                else if (!p.isSelf && p.platform != Platform::Lemmy)
                    bs.push_back({"Erw\xC3\xA4hnen", false, [this, pp, si] { openCompose(si, nullptr, nullptr, pp->author.handle + " "); }});
            }
            if (p.isSelf) bs.push_back({"Gespeicherte Beitr\xC3\xA4ge", false, [this] { openBookmarks(); }});
            int bw = bs.empty() ? 0 : (iw - gap * (static_cast<int>(bs.size()) - 1)) / static_cast<int>(bs.size());
            for (size_t i = 0; i < bs.size(); ++i) {
                SDL_Rect r{ix + static_cast<int>(i) * (bw + gap), cy, bw, bh};
                if (bs[i].filled) shapes_->roundRect(r, bh / 2, kAccent);
                else shapes_->roundOutline(r, bh / 2, {92, 92, 112, 255}, kCard);
                int ts = fs_ - S(2);
                float tw = std::min<float>(text_->measure(bs[i].label, ts, FontStyle::Bold), bw - S(12));
                text_->drawClipped(bs[i].label, r.x + (bw - tw) / 2, cy + (bh - text_->lineHeight(ts)) / 2, bw - S(12), ts, FontStyle::Bold,
                                   bs[i].filled ? kBg : kText);
                addHit(r, "button|" + bs[i].label, bs[i].fn);
            }
        }
        if (canFollow || p.isSelf) cy += bh;
    }
    if (touch && big && si >= 0) {
        const int bh = S(40), is = S(18), ts = fs_ - S(2);
        cy += S(10);
        if (draw) {
            SDL_Rect r{ix, cy, iw, bh};
            shapes_->roundRect(r, bh / 2, {44, 44, 56, 255});
            shapes_->icon(Icon::Search, ix + S(13), cy + (bh - is) / 2, is, kDim);
            text_->drawClipped(p.kind == ItemKind::Community ? "In dieser Community suchen" : "In diesem Profil suchen", ix + S(40), cy + (bh - text_->lineHeight(ts)) / 2,
                               iw - S(52), ts, FontStyle::Regular, kDim);
            addHit(r, "inside", [this, pp] { askInside(pp); });
        }
        cy += bh;
    }
    return cy - y + pad;
}
