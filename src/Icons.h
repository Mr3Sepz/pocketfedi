// Interface icons and soft shapes (rounded boxes, circles), drawn by the
// program itself so that they are sharp at every screen density.
#pragma once

#include <SDL.h>

#include <map>
#include <string>

enum class Icon {
    Home, Search, Edit, Bell, Menu, Back, Close, Reply, Boost, Heart, HeartFull, Up, Down, Bookmark, BookmarkFull,
    Share, More, Play, Refresh, User, Users, Settings, Plus, Check, Trash, Lock, Globe, Info, Link, Save, Exit, Star, Chat, Sort
};

class Shapes {
public:
    explicit Shapes(SDL_Renderer* r) : r_(r) {}
    ~Shapes() { reset(); }
    void reset();
    void icon(Icon i, int x, int y, int size, SDL_Color c);
    void roundRect(const SDL_Rect& r, int radius, SDL_Color c);
    void roundOutline(const SDL_Rect& r, int radius, SDL_Color c, SDL_Color inside);
    // Draws a texture cut to a circle (over any background). False if this
    // SDL is too old for it.
    bool circleImage(SDL_Texture* t, const SDL_Rect& src, int texW, int texH, const SDL_Rect& dst);
    // Paints the four corners outside the radius with the background colour.
    void maskCorners(const SDL_Rect& r, int radius, SDL_Color background);

private:
    SDL_Texture* disc(int radius, bool inverse);
    SDL_Renderer* r_;
    std::map<std::pair<int, int>, SDL_Texture*> tex_;
};
