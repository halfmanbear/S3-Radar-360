#include "services/map_store.h"

#include <esp_heap_caps.h>
#include <rom/miniz.h>

#include <cstdlib>

namespace services::mapstore {

// The ESP32-S3 ROM has miniz's inflater. Its state (about 11 KB) is too big
// for the loop task's stack, so it is allocated.
bool inflateRaw(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
  auto* state = static_cast<tinfl_decompressor*>(
      heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_8BIT));
  if (state == nullptr) return false;
  tinfl_init(state);
  size_t in_size = in_len;
  size_t out_size = out_len;
  const tinfl_status status = tinfl_decompress(state, in, &in_size, out, out, &out_size,
                                               TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  free(state);
  return status == TINFL_STATUS_DONE && out_size == out_len;
}

}  // namespace services::mapstore
