#pragma once

#include <cstddef>
#include <cstdint>

namespace services::update {

bool available();
void confirmBoot();

bool check();
bool download();
bool busy();
bool downloadAvailable();
void setDisplayReady(bool ready);
bool restartReady();
const char* latest();
const char* status();
unsigned progress();

bool beginUpload();
bool writeUpload(const uint8_t* data, size_t size);
bool finishUpload();
void abortUpload();

}  // namespace services::update
