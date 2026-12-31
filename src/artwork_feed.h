#pragma once

#include <cstddef>
#include <cstdint>

constexpr size_t artworkCount = 6;

struct Artwork {
    size_t index;
    int id;
    char title[256];
    char artist[96];
    int width;
    int height;
    const uint16_t* pixels;
};

bool startArtworkFeed(int width, int height);
bool receiveArtwork(Artwork& artwork);
