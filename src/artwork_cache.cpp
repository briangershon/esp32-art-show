#include "artwork_cache.h"

#include <LittleFS.h>
#include <esp_partition.h>
#include <esp_rom_crc.h>

namespace {
constexpr char partitionLabel[] = "spiffs";
constexpr char mountPath[] = "/littlefs";
constexpr char temporaryPath[] = "/littlefs/art-pending";
constexpr uint32_t cacheVersion = 1;

struct CacheHeader {
    uint32_t version;
    uint32_t id;
    uint32_t size;
    ArtworkInfo info;
    uint32_t checksum;
};

void cachePath(char (&path)[48], int id) {
    snprintf(path, sizeof(path), "%s/art-%d", mountPath, id);
}

bool partitionIsErased() {
    const auto* partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, partitionLabel);
    if (!partition) {
        return false;
    }

    uint8_t bytes[1024];
    for (size_t offset = 0; offset < partition->size; offset += sizeof(bytes)) {
        const size_t length = min(sizeof(bytes), partition->size - offset);
        if (esp_partition_read(partition, offset, bytes, length) != ESP_OK) {
            return false;
        }
        for (size_t index = 0; index < length; ++index) {
            if (bytes[index] != 0xff) {
                return false;
            }
        }
        if (offset % (64 * 1024) == 0) {
            vTaskDelay(1);
        }
    }
    return true;
}

uint32_t checksum(const CacheHeader& header, const uint8_t* jpeg) {
    const uint32_t initial = esp_rom_crc32_le(0, reinterpret_cast<const uint8_t*>(&header),
                                             offsetof(CacheHeader, checksum));
    return esp_rom_crc32_le(initial, jpeg, header.size);
}
}

bool mountArtworkCache() {
    if (!LittleFS.begin(false, mountPath, 2, partitionLabel) &&
        !(partitionIsErased() && LittleFS.format() && LittleFS.begin(false, mountPath, 2, partitionLabel))) {
        return false;
    }
    remove(temporaryPath);
    return true;
}

size_t readCachedArtwork(int id, ArtworkInfo& info, uint8_t* jpeg) {
    char path[48];
    cachePath(path, id);
    FILE* file = fopen(path, "rb");
    if (!file) {
        return 0;
    }

    CacheHeader header{};
    const bool valid = fread(&header, 1, sizeof(header), file) == sizeof(header) &&
                       header.version == cacheVersion && header.id == static_cast<uint32_t>(id) &&
                       header.size > 0 && header.size <= artworkImageLimit && header.info.title[0] &&
                       header.info.title[sizeof(header.info.title) - 1] == '\0' &&
                       header.info.artist[sizeof(header.info.artist) - 1] == '\0' &&
                       fread(jpeg, 1, header.size, file) == header.size &&
                       fgetc(file) == EOF && !ferror(file) && checksum(header, jpeg) == header.checksum;
    fclose(file);

    if (!valid) {
        remove(path);
        return 0;
    }
    info = header.info;
    return header.size;
}

bool writeCachedArtwork(int id, const ArtworkInfo& info, const uint8_t* jpeg, size_t size) {
    CacheHeader header{cacheVersion, static_cast<uint32_t>(id), static_cast<uint32_t>(size), info, 0};
    header.checksum = checksum(header, jpeg);
    FILE* file = fopen(temporaryPath, "wb");
    if (!file) {
        return false;
    }
    const bool written = fwrite(&header, 1, sizeof(header), file) == sizeof(header) &&
                         fwrite(jpeg, 1, size, file) == size;
    const bool closed = fclose(file) == 0;
    char path[48];
    cachePath(path, id);
    if (written && closed && rename(temporaryPath, path) == 0) {
        return true;
    }
    remove(temporaryPath);
    return false;
}
