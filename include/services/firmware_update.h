#pragma once

#include "services/update_notice.h"
#include <cstddef>
#include <cstdint>

namespace services::update {

bool available();
void confirmBoot();

bool check();
/** `replace_stock`: the user confirmed overwriting the original GeekMagic firmware. */
bool download(bool replace_stock);
bool busy();
bool downloadAvailable();
void setDisplayReady(bool ready);
bool restartReady();
const char* latest();
const char* status();
unsigned progress();

void poll(bool online);
bool transferring();
const Notice& onlineNotice();
bool beginUpload(const Notice& notice, bool replace_stock);
bool writeUpload(const uint8_t* data, size_t size);
bool finishUpload();
void abortUpload();

}  // namespace services::update
