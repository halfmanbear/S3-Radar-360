#pragma once

#include "services/adsb_client.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace services::adsb {

enum class Role : uint8_t { Other, Police, Medical };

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

namespace emergency {
struct FleetEntry {
  uint32_t hex;
  Role role;
  char registration[7];
};
#include "data/emergency_aircraft.h"

inline Role fleetRole(const Aircraft& ac) {
  constexpr size_t count = sizeof(kFleet) / sizeof(kFleet[0]);
  static_assert(sizeof(kByRegistration) / sizeof(kByRegistration[0]) == count);
  // A conflicting address or registration may indicate a reassigned aircraft.
  if (ac.hex && !ac.non_icao) {
    const auto* entry = std::lower_bound(kFleet, kFleet + count, ac.hex,
        [](const FleetEntry& e, uint32_t key) { return e.hex < key; });
    if (entry == kFleet + count || entry->hex != ac.hex) return Role::Other;
    return !ac.registration[0] || !strcasecmp(entry->registration, ac.registration)
        ? entry->role : Role::Other;
  }
  if (!ac.registration[0]) return Role::Other;
  const auto* index = std::lower_bound(kByRegistration, kByRegistration + count, ac.registration,
      [](uint16_t i, const char* key) { return strcasecmp(kFleet[i].registration, key) < 0; });
  if (index == kByRegistration + count) return Role::Other;
  const auto& entry = kFleet[*index];
  return !strcasecmp(entry.registration, ac.registration) ? entry.role : Role::Other;
}

// Reviewed operator designators from FAA JO 7340.2, chapter 3 section 2.
// Require a numeric flight number, optionally followed by one letter.
inline Role operatorRole(const char* call) {
  if (!call[0] || !call[1] || !call[2] || call[3] < '0' || call[3] > '9') return Role::Other;
  const char* end = call + 4;
  while (*end >= '0' && *end <= '9') ++end;
  if (*end && (end[1] || !((*end >= 'A' && *end <= 'Z') ||
                           (*end >= 'a' && *end <= 'z')))) return Role::Other;
  constexpr static char police[][4] = {
      "BPO", "EDL", "FPL", "GRY", "HBT", "HEP", "LIB", "NRW", "PBB", "PBW",
      "PFP", "PHH", "PHS", "PIK", "PMV", "POF", "PPH", "SRP", "SST", "TRP", "UAP"};
  constexpr static char medical[][4] = {
      "ABZ", "AMB", "BNO", "CHX", "DFL", "DOC", "DOK", "EGL", "HTT", "LYA",
      "MCY", "NVT", "REH", "RGA", "SAZ", "SLG", "SYD", "TYW"};
  for (const auto& prefix : police) if (!strncasecmp(call, prefix, 3)) return Role::Police;
  for (const auto& prefix : medical) if (!strncasecmp(call, prefix, 3)) return Role::Medical;
  return Role::Other;
}
}  // namespace emergency

inline Role aircraftRole(const Aircraft& aircraft, const char* police, const char* medical) {
  char hex[7] = "";
  if ((*police || *medical) && aircraft.hex && !aircraft.non_icao)
    snprintf(hex, sizeof(hex), "%06lx", static_cast<unsigned long>(aircraft.hex));
  const bool p = listed(police, hex) || listed(police, aircraft.registration);
  const bool m = listed(medical, hex) || listed(medical, aircraft.registration);
  if (p || m) return p == m ? Role::Other : (p ? Role::Police : Role::Medical);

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
  const Role operator_role = emergency::operatorRole(call);
  return operator_role == Role::Other ? emergency::fleetRole(aircraft) : operator_role;
}

}  // namespace services::adsb
