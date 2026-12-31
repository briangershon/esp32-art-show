#pragma once

#include <cstddef>
#include <cstdint>

constexpr size_t artworkCount = 40;
constexpr size_t artworkImageLimit = 256 * 1024;

struct ArtworkInfo {
    char title[256];
    char artist[96];
};

struct Artwork {
    size_t index;
    int id;
    ArtworkInfo info;
    uint8_t* jpeg;
    size_t jpegSize;
};

struct ArtworkFrame {
    size_t index;
    int width;
    int height;
    uint16_t* pixels;
};

bool startArtworkFeed(bool allowDownloads, int resumeArtworkId);
bool receiveArtwork(Artwork& artwork);
bool requestArtworkFrame(const Artwork& artwork);
bool receiveArtworkFrame(ArtworkFrame& frame);
