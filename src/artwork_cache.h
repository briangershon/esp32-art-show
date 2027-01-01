#pragma once

#include "artwork_feed.h"

bool mountArtworkCache();
size_t readCachedArtwork(int id, ArtworkInfo& info, uint8_t* jpeg);
bool writeCachedArtwork(int id, const ArtworkInfo& info, const uint8_t* jpeg, size_t size);
