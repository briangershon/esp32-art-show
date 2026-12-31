#include "artwork_feed.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <lgfx/v1/misc/colortype.hpp>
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
constexpr int artworkIds[artworkCount] = {24645, 28560, 27992, 14620, 80607, 8991};
constexpr size_t imageLimit = 256 * 1024;
constexpr size_t catalogLimit = 16 * 1024;
constexpr uint32_t retryDelayMs = 60000;
constexpr time_t earliestValidTime = 1704067200; // 2024-01-01 UTC
constexpr uint32_t psram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
QueueHandle_t artworkQueue = nullptr;
int displayWidth;
int displayHeight;

struct CatalogEntry {
    int id;
    char imageId[37];
    char title[sizeof(Artwork::title)];
    char artist[sizeof(Artwork::artist)];
    bool loaded;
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

bool loadCatalog(CatalogEntry (&catalog)[artworkCount], uint8_t* buffer) {
    String url = "https://api.artic.edu/api/v1/artworks?ids=";
    for (size_t index = 0; index < artworkCount; ++index) {
        if (index > 0) {
            url += ',';
        }
        url += artworkIds[index];
    }
    url += "&fields=id,title,artist_title,is_public_domain,image_id";

    const int length = download(url, "application/json", buffer, catalogLimit);
    JsonDocument document;
    if (length <= 0 || deserializeJson(document, buffer, length) ||
        !document["data"].is<JsonArray>()) {
        return false;
    }

    bool foundArtwork = false;
    for (JsonObjectConst item : document["data"].as<JsonArrayConst>()) {
        const int id = item["id"] | 0;
        const char* imageId = item["image_id"] | "";
        const char* title = item["title"] | "";
        if (item["is_public_domain"] != true || !validImageId(imageId) || !*title) {
            continue;
        }
        for (size_t index = 0; index < artworkCount; ++index) {
            if (id == artworkIds[index]) {
                auto& entry = catalog[index];
                entry.id = id;
                strlcpy(entry.imageId, imageId, sizeof(entry.imageId));
                strlcpy(entry.title, title, sizeof(entry.title));
                strlcpy(entry.artist, item["artist_title"] | "Unknown artist", sizeof(entry.artist));
                foundArtwork = true;
                break;
            }
        }
    }
    return foundArtwork;
}

uint16_t* fitImage(const uint8_t* source, int sourceWidth, int sourceHeight, int width, int height) {
    auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(width * height * sizeof(uint16_t), psram));
    if (!pixels) {
        return nullptr;
    }
    // Sample at the center of each output pixel and use the display's RGB565 byte order.
    for (int y = 0; y < height; ++y) {
        const int sourceY = (2 * y + 1) * sourceHeight / (2 * height);
        for (int x = 0; x < width; ++x) {
            const int sourceX = (2 * x + 1) * sourceWidth / (2 * width);
            const uint8_t* rgb = source + (sourceY * sourceWidth + sourceX) * 3;
            pixels[y * width + x] = lgfx::swap565(rgb[0], rgb[1], rgb[2]);
        }
    }
    return pixels;
}

bool loadArtwork(CatalogEntry& entry, size_t index, uint8_t* buffer) {
    const String url = String("https://www.artic.edu/iiif/2/") + entry.imageId +
                       "/full/400,/0/default.jpg";
    const int length = download(url, "image/jpeg", buffer, imageLimit);
    if (length <= 0) {
        return false;
    }
    int sourceWidth, sourceHeight, channels;
    auto* source = stbi_load_from_memory(buffer, length, &sourceWidth, &sourceHeight, &channels, 3);
    if (!source) {
        return false;
    }

    Artwork artwork{};
    artwork.index = index;
    artwork.id = entry.id;
    strlcpy(artwork.title, entry.title, sizeof(artwork.title));
    strlcpy(artwork.artist, entry.artist, sizeof(artwork.artist));
    if (sourceWidth * displayHeight > sourceHeight * displayWidth) {
        artwork.width = displayWidth;
        artwork.height = max(1, displayWidth * sourceHeight / sourceWidth);
    } else {
        artwork.width = max(1, displayHeight * sourceWidth / sourceHeight);
        artwork.height = displayHeight;
    }
    artwork.pixels = fitImage(source, sourceWidth, sourceHeight, artwork.width, artwork.height);
    stbi_image_free(source);
    if (!artwork.pixels) {
        return false;
    }
    // Ownership moves to the slideshow, which keeps the frame for the rest of this boot.
    xQueueSend(artworkQueue, &artwork, portMAX_DELAY);
    return true;
}

bool canDownload() {
    return WiFi.isConnected() && time(nullptr) >= earliestValidTime;
}

void fetchArtwork(void*) {
    auto* buffer = static_cast<uint8_t*>(heap_caps_malloc(imageLimit, psram));
    if (!buffer) {
        vTaskDelete(nullptr);
        return;
    }

    CatalogEntry catalog[artworkCount]{};
    bool catalogReady = false;
    for (;;) {
        while (!canDownload()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        if (!catalogReady) {
            catalogReady = loadCatalog(catalog, buffer);
        }
        bool pending = !catalogReady;
        for (size_t index = 0; catalogReady && index < artworkCount; ++index) {
            auto& entry = catalog[index];
            if (entry.id && !entry.loaded) {
                entry.loaded = canDownload() && loadArtwork(entry, index, buffer);
                pending |= !entry.loaded;
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
        if (!pending) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(retryDelayMs));
    }
    heap_caps_free(buffer);
    vTaskDelete(nullptr);
}
}

bool startArtworkFeed(int width, int height) {
    displayWidth = width;
    displayHeight = height;
    artworkQueue = xQueueCreate(artworkCount, sizeof(Artwork));
    if (!artworkQueue) {
        return false;
    }
    if (xTaskCreate(fetchArtwork, "artwork", 16384, nullptr, 1, nullptr) != pdPASS) {
        vQueueDelete(artworkQueue);
        artworkQueue = nullptr;
        return false;
    }
    return true;
}

bool receiveArtwork(Artwork& artwork) {
    return artworkQueue && xQueueReceive(artworkQueue, &artwork, 0) == pdTRUE;
}
