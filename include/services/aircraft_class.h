#pragma once

#include "services/adsb_client.h"
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace services::adsb {

enum class Role { Other, Police, Medical };

inline bool listed(const char* list, const char* id) {
  const size_t length = strlen(id);
  if (!length) return false;
  for (const char* token = list; *token;) {
    const char* end = strchr(token, ',');
    const size_t size = end ? end - token : strlen(token);
    if (size == length && strncasecmp(token, id, length) == 0) return true;
    if (!end) break;
    token = end + 1;
  }
  return false;
}

inline Role aircraftRole(const Aircraft& aircraft, const char* police, const char* medical) {
  const char* call = aircraft.callsign;
  const bool ukp = strncasecmp(call, "UKP", 3) == 0;
  if (ukp || strncasecmp(call, "HLE", 3) == 0) {
    size_t digits = 0;
    const char* id = call + 3;
    while (id[digits] >= '0' && id[digits] <= '9') ++digits;
    const char suffix = id[digits];
    if ((digits == 2 || (ukp && digits == 3)) &&
        (!suffix || (id[digits + 1] == '\0' && strchr(ukp ? "AZ" : "AEZ", suffix)))) {
      return ukp ? Role::Police : Role::Medical;
    }
  }
  char hex[7] = "";
  if (aircraft.hex && !aircraft.non_icao) snprintf(hex, sizeof(hex), "%06lx", static_cast<unsigned long>(aircraft.hex));
  const bool p = listed(police, hex) || listed(police, aircraft.registration);
  const bool m = listed(medical, hex) || listed(medical, aircraft.registration);
  if (p == m) return Role::Other;
  return p ? Role::Police : Role::Medical;
}

}  // namespace services::adsb
