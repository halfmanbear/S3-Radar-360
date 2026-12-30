#pragma once

#include <cstddef>
#include <cstdint>

/**
 * Storage for vector maps (ui::map), one per saved location.
 *
 * Maps are files in their own folder (kDir) on GeekMagic's LittleFS volume.
 * Nothing outside that folder is read or written, so GeekMagic's own files
 * stay intact. The volume is never formatted. The active map is loaded into
 * PSRAM and drawn from there.
 *
 * A file holds either a plain map ("C3MP", see map_layer.h) or a compressed
 * one:
 *   "C3MZ", u32 deflate_bytes, the map's 32-byte C3MP header,
 *   then raw deflate of the rest of the map.
 * The plain header is kept so maps can be indexed without inflating them.
 */
namespace services::mapstore {

constexpr char kDir[] = "/s3-radar-360";
constexpr size_t kMaxMaps = 8;
/** A map this close to a location counts as "the map for that location". */
constexpr float kSameSpotKm = 5.0f;
/** Free space kept on the volume for LittleFS metadata and GeekMagic's own files. */
constexpr size_t kReserveBytes = 64 * 1024;
/** Largest map (uncompressed) accepted, whatever PSRAM is free. */
constexpr size_t kMaxMapBytes = 2 * 1024 * 1024;
constexpr size_t kPackedHeaderSize = 8 + 32;

struct Entry {
  uint32_t id;
  /** Bytes in the file. */
  uint32_t stored;
  /** Bytes of the map once inflated. */
  uint32_t bytes;
  /** The file holds a compressed map ("C3MZ"). */
  bool packed;
  double lat;
  double lon;
};

/** Mount the volume, index the stored maps and pick one for the current location. */
void init();

/** The volume is mounted and writable for maps. */
bool ready();
/** Size of the whole LittleFS volume (shared with GeekMagic's files). */
size_t capacity();
/** Bytes in use on the volume, by any file. */
size_t usedBytes();
/** Bytes used by this firmware's maps. */
size_t mapBytes();
/** Bytes still free for another map file. */
size_t freeBytes();
/** File bytes a new map for the current location may use while keeping existing maps. */
size_t roomForCurrentLocation();
/** Largest map, uncompressed, that can be loaded into PSRAM now. */
size_t rawLimit();

size_t count();
const Entry& entry(size_t index);
/** Index of the map being drawn, or -1. */
int activeIndex();

/**
 * Use the stored map nearest the current radar location (if one is close
 * enough to draw). Call after the location changes.
 */
void selectForLocation();

/**
 * Streamed upload of a map file (plain or compressed) for the current
 * location. It replaces the old map for that spot once it has been validated.
 */
bool uploadBegin(size_t expected_bytes);
bool uploadWrite(const uint8_t* data, size_t len);
/** Validates what was written and starts using it. False if it is not a map. */
bool uploadEnd();
void uploadAbort();

/** True if a stored map was made within kSameSpotKm of lat / lon. */
bool hasMapNear(double lat, double lon);

/** Remove one stored map. */
bool remove(size_t index);
/** Remove every stored map (only this firmware's files). */
bool removeAll();

/**
 * Inflate raw deflate data. Returns false unless exactly `out_len` bytes come
 * out. (map_inflate.cpp; the host tests supply their own.)
 */
bool inflateRaw(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len);

}  // namespace services::mapstore
