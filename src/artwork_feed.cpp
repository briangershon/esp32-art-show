#include "artwork_feed.h"
#include "artwork_cache.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <lgfx/v1/misc/colortype.hpp>
#include <algorithm>
#include <ctime>

// JPEG-only build of stb_image, pinned to upstream commit 21866938dc8288aec83f31bb02e655a0d3847cd7.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 640
#define STBI_MALLOC(size) heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define STBI_REALLOC(ptr, size) heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define STBI_FREE(ptr) heap_caps_free(ptr)
#include <vendor/stb_image.h>

extern const uint8_t certificateBundle[] asm("_binary_x509_crt_bundle_start");

namespace {
constexpr int artworkIds[] = {
    24645, 28560, 27992, 14620, 80607, 8991, 20684, 111436, 111442, 14655,
    14572, 25865, 16568, 14586, 11723, 25613, 110541, 69780, 61128, 16571,
    14561, 13508, 87008, 18951, 81558, 16776, 76395, 81537, 79349, 6005,
    153798, 16487, 81539, 10926, 27949, 87000, 111062, 26650, 14624, 60656,
};
static_assert(sizeof(artworkIds) / sizeof(artworkIds[0]) == artworkCount, "Playlist size mismatch");

constexpr size_t catalogLimit = 16 * 1024;
constexpr size_t catalogBatchSize = 10;
constexpr size_t jpegBudget = 3 * 1024 * 1024;
constexpr uint32_t retryDelayMs = 60000;
constexpr time_t earliestValidTime = 1704067200; // 2024-01-01 UTC
constexpr uint32_t psram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
QueueHandle_t artworkQueue = nullptr;
QueueHandle_t decodeQueue = nullptr;
QueueHandle_t frameQueue = nullptr;
SemaphoreHandle_t decoderMutex = nullptr;

struct CatalogEntry {
    char imageId[37];
    ArtworkInfo info;
    bool unavailable;
};

struct DecodeRequest {
    size_t index;
    const uint8_t* jpeg;
    size_t size;
};

struct FeedOptions {
    bool allowDownloads;
    int resumeArtworkId;
};

class DownloadBuffer : public Stream {
public:
    DownloadBuffer(uint8_t* destination, size_t limit) : data(destination), capacity(limit) {}

    size_t write(uint8_t byte) override { return write(&byte, 1); }

    size_t write(const uint8_t* bytes, size_t count) override {
        if (count > capacity - size) {
            return 0;
        }
        memcpy(data + size, bytes, count);
        size += count;
        return count;
    }

    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}

private:
    uint8_t* data;
    size_t capacity;
    size_t size = 0;
};

int download(const String& url, const char* contentType, uint8_t* data, size_t limit) {
    WiFiClientSecure client;
    client.setCACertBundle(certificateBundle);
    client.setHandshakeTimeout(8);

    HTTPClient request;
    if (!request.begin(client, url)) {
        return -1;
    }
    request.setConnectTimeout(5000);
    request.setTimeout(5000);
    request.setUserAgent("CoreS3Artwork/1.0");
    const char* headers[] = {"Content-Type"};
    request.collectHeaders(headers, 1);

    int bytes = -1;
    if (request.GET() == HTTP_CODE_OK && request.header("Content-Type").startsWith(contentType) &&
        request.getSize() <= static_cast<int>(limit)) {
        DownloadBuffer buffer(data, limit);
        bytes = request.writeToStream(&buffer);
    }
    request.end();
    return bytes;
}

bool validImageId(const char* value) {
    return strlen(value) == 36 && strspn(value, "0123456789abcdef-") == 36;
}

bool loadCatalog(size_t first, size_t last, const bool (&finished)[artworkCount],
                 CatalogEntry (&catalog)[catalogBatchSize], uint8_t* buffer) {
    String url = "https://api.artic.edu/api/v1/artworks?ids=";
    bool hasIds = false;
    for (size_t index = first; index < last; ++index) {
        if (finished[index]) {
            continue;
        }
        if (hasIds) {
            url += ',';
        }
        url += artworkIds[index];
        hasIds = true;
    }
    if (!hasIds) {
        return false;
    }
    url += "&fields=id,title,artist_title,is_public_domain,image_id";

    const int length = download(url, "application/json", buffer, catalogLimit);
    JsonDocument document;
    if (length <= 0 || deserializeJson(document, buffer, length) ||
        !document["data"].is<JsonArray>()) {
        return false;
    }

    for (JsonObjectConst item : document["data"].as<JsonArrayConst>()) {
        const int id = item["id"] | 0;
        for (size_t index = first; index < last; ++index) {
            if (finished[index] || id != artworkIds[index]) {
                continue;
            }
            auto& entry = catalog[index - first];
            const char* imageId = item["image_id"] | "";
            const char* title = item["title"] | "";
            if (item["is_public_domain"] == false) {
                entry.unavailable = true;
            } else if (item["is_public_domain"] == true && validImageId(imageId) && *title) {
                strlcpy(entry.imageId, imageId, sizeof(entry.imageId));
                strlcpy(entry.info.title, title, sizeof(entry.info.title));
                strlcpy(entry.info.artist, item["artist_title"] | "Unknown artist", sizeof(entry.info.artist));
            }
            break;
        }
    }
    return true;
}

ArtworkFrame decodeJpeg(const DecodeRequest& request, bool validateOnly) {
    ArtworkFrame frame{};
    frame.index = request.index;
    // Limit peak decoder scratch space while the feed is validating new downloads.
    xSemaphoreTake(decoderMutex, portMAX_DELAY);
    int channels;
    auto* source = stbi_load_from_memory(request.jpeg, request.size,
                                         &frame.width, &frame.height, &channels, 3);
    if (source && !validateOnly) {
        const size_t count = size_t(frame.width) * frame.height;
        frame.pixels = static_cast<uint16_t*>(heap_caps_malloc(count * sizeof(uint16_t), psram));
        if (frame.pixels) {
            for (size_t index = 0; index < count; ++index) {
                const uint8_t* rgb = source + index * 3;
                frame.pixels[index] = lgfx::swap565(rgb[0], rgb[1], rgb[2]);
            }
        }
    }
    if (!source) {
        frame.width = 0;
        frame.height = 0;
    }
    stbi_image_free(source);
    xSemaphoreGive(decoderMutex);
    return frame;
}

void decodeFrames(void*) {
    DecodeRequest request;
    for (;;) {
        if (xQueueReceive(decodeQueue, &request, portMAX_DELAY) == pdTRUE) {
            const auto frame = decodeJpeg(request, false);
            xQueueSend(frameQueue, &frame, portMAX_DELAY);
        }
    }
}

bool publishArtwork(size_t index, const ArtworkInfo& info, const uint8_t* buffer,
                    size_t length, size_t& bytesUsed) {
    if (length > jpegBudget - bytesUsed) {
        Serial.printf("Artwork %d exceeds the slideshow JPEG budget\n", artworkIds[index]);
        return true; // The retained JPEGs occupy this budget for the rest of the boot.
    }
    auto* jpeg = static_cast<uint8_t*>(heap_caps_malloc(length, psram));
    if (!jpeg) {
        return false;
    }
    memcpy(jpeg, buffer, length);
    const Artwork artwork{index, artworkIds[index], info, jpeg, length};
    bytesUsed += length;
    xQueueSend(artworkQueue, &artwork, portMAX_DELAY);
    return true;
}

bool fetchArtwork(size_t index, const CatalogEntry& entry, uint8_t* buffer, bool cacheMounted,
                  size_t& bytesUsed) {
    const String url = String("https://www.artic.edu/iiif/2/") + entry.imageId +
                       "/full/400,/0/default.jpg";
    const int length = download(url, "image/jpeg", buffer, artworkImageLimit);
    if (length < 4 || buffer[length - 2] != 0xff || buffer[length - 1] != 0xd9 ||
        !decodeJpeg({index, buffer, static_cast<size_t>(length)}, true).width) {
        return false;
    }
    if (cacheMounted && !writeCachedArtwork(artworkIds[index], entry.info, buffer, length)) {
        Serial.printf("Could not cache artwork %d\n", artworkIds[index]);
    }
    return publishArtwork(index, entry.info, buffer, length, bytesUsed);
}

bool canDownload() {
    return WiFi.isConnected() && time(nullptr) >= earliestValidTime;
}

void fillMissingArtwork(bool (&finished)[artworkCount], uint8_t* buffer, bool cacheMounted,
                        size_t& bytesUsed) {
    while (std::find(finished, finished + artworkCount, false) != finished + artworkCount) {
        while (!canDownload()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        for (size_t first = 0; first < artworkCount && canDownload(); first += catalogBatchSize) {
            const size_t last = min(first + catalogBatchSize, artworkCount);
            CatalogEntry catalog[catalogBatchSize]{};
            if (!loadCatalog(first, last, finished, catalog, buffer)) {
                continue;
            }
            for (size_t index = first; index < last && canDownload(); ++index) {
                const auto& entry = catalog[index - first];
                if (entry.unavailable) {
                    finished[index] = true;
                } else if (entry.imageId[0]) {
                    finished[index] = fetchArtwork(index, entry, buffer, cacheMounted, bytesUsed);
                    vTaskDelay(pdMS_TO_TICKS(1000));
                }
            }
        }
        if (std::find(finished, finished + artworkCount, false) != finished + artworkCount) {
            vTaskDelay(pdMS_TO_TICKS(retryDelayMs));
        }
    }
}

void runArtworkFeed(const FeedOptions& options, uint8_t* buffer) {
    bool finished[artworkCount]{};
    size_t bytesUsed = 0;
    const bool cacheMounted = mountArtworkCache();
    if (cacheMounted) {
        unsigned int hits = 0;
        const auto loadCached = [&](size_t index) {
            ArtworkInfo info{};
            const size_t length = readCachedArtwork(artworkIds[index], info, buffer);
            if (length) {
                ++hits;
                finished[index] = true;
                if (!publishArtwork(index, info, buffer, length, bytesUsed)) {
                    Serial.printf("Could not retain cached artwork %d\n", artworkIds[index]);
                }
            }
        };
        const size_t resumeIndex =
            std::find(artworkIds, artworkIds + artworkCount, options.resumeArtworkId) - artworkIds;
        // Publish the saved artwork first so startup can select it while the cache scan continues.
        if (resumeIndex < artworkCount) {
            loadCached(resumeIndex);
        }
        for (size_t index = 0; index < artworkCount; ++index) {
            if (index != resumeIndex) {
                loadCached(index);
            }
        }
        Serial.printf("Artwork cache: %u of %u on flash (%u JPEG bytes)\n",
                      hits, static_cast<unsigned int>(artworkCount), static_cast<unsigned int>(bytesUsed));
    } else {
        Serial.println("Artwork cache unavailable");
    }
    if (options.allowDownloads) {
        fillMissingArtwork(finished, buffer, cacheMounted, bytesUsed);
    }
    Serial.printf("Artwork feed ready: %u JPEG bytes in PSRAM\n", static_cast<unsigned int>(bytesUsed));
}

void feedTask(void* argument) {
    auto* buffer = static_cast<uint8_t*>(heap_caps_malloc(artworkImageLimit, psram));
    if (buffer) {
        runArtworkFeed(*static_cast<const FeedOptions*>(argument), buffer);
        heap_caps_free(buffer);
    }
    vTaskDelete(nullptr);
}
}

bool startArtworkFeed(bool allowDownloads, int resumeArtworkId) {
    artworkQueue = xQueueCreate(4, sizeof(Artwork));
    decodeQueue = xQueueCreate(1, sizeof(DecodeRequest));
    frameQueue = xQueueCreate(1, sizeof(ArtworkFrame));
    decoderMutex = xSemaphoreCreateMutex();
    TaskHandle_t decoderTask = nullptr;
    static FeedOptions options;
    options = {allowDownloads, resumeArtworkId};
    if (artworkQueue && decodeQueue && frameQueue && decoderMutex &&
        xTaskCreate(decodeFrames, "artwork-decode", 8192, nullptr, 1, &decoderTask) == pdPASS &&
        xTaskCreate(feedTask, "artwork-feed", 16384, &options,
                    1, nullptr) == pdPASS) {
        return true;
    }

    if (decoderTask) {
        vTaskDelete(decoderTask);
    }
    for (auto queue : {artworkQueue, decodeQueue, frameQueue}) {
        if (queue) {
            vQueueDelete(queue);
        }
    }
    if (decoderMutex) {
        vSemaphoreDelete(decoderMutex);
    }
    artworkQueue = nullptr;
    decodeQueue = nullptr;
    frameQueue = nullptr;
    decoderMutex = nullptr;
    return false;
}

bool receiveArtwork(Artwork& artwork) {
    return artworkQueue && xQueueReceive(artworkQueue, &artwork, 0) == pdTRUE;
}

bool requestArtworkFrame(const Artwork& artwork) {
    const DecodeRequest request{artwork.index, artwork.jpeg, artwork.jpegSize};
    return decodeQueue && xQueueSend(decodeQueue, &request, 0) == pdTRUE;
}

bool receiveArtworkFrame(ArtworkFrame& frame) {
    return frameQueue && xQueueReceive(frameQueue, &frame, 0) == pdTRUE;
}
