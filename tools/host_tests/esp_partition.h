#pragma once

#include <cstddef>

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr int ESP_PARTITION_TYPE_DATA = 1;
constexpr int ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 0x82;
constexpr int SPI_FLASH_MMAP_DATA = 0;
using spi_flash_mmap_handle_t = unsigned;
struct esp_partition_t { size_t size; };

const esp_partition_t* esp_partition_find_first(int, int, const char*);
esp_err_t esp_partition_mmap(const esp_partition_t*, size_t, size_t, int,
                             const void**, spi_flash_mmap_handle_t*);
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t, size_t);
esp_err_t esp_partition_write(const esp_partition_t*, size_t, const void*, size_t);
