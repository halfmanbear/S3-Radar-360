#include <cassert>

#include "services/aircraft_class.h"
#include "services/update_package.h"
#include "ui/adaptive_labels.h"

int main() {
  ui::radar::AdaptiveLabels<8> labels;
  assert(!labels.update(4, true, 1));
  assert(labels.update(4, false, 2));
  assert(labels.update(3, true, 3));
  assert(labels.update(3, true, 2002));
  assert(!labels.update(3, true, 2003));
  assert(labels.update(5, true, 3000));
  assert(labels.update(4, true, 6000));
  assert(labels.update(3, true, 6001));
  assert(labels.update(3, false, 8001));
  assert(labels.update(3, true, 8002));
  assert(!labels.update(3, true, 10002));

  const uint32_t start[] = {11, 22, 33, 44, 55};
  const uint32_t reordered[] = {55, 33, 22, 11, 44};
  const uint32_t departed[] = {11, 22, 44, 55};
  assert(labels.select(start, 5, 1, false) == 11);
  assert(labels.select(reordered, 5, 5000, false) == 11);
  assert(labels.select(reordered, 5, 5001, false) == 55);
  assert(labels.select(reordered, 5, 6000, true) == 33);
  assert(labels.select(departed, 4, 6001, false) == 22);
  assert(labels.select(departed, 4, 11001, false) == 44);
  assert(labels.select(departed, 4, 16001, false) == 11);

  using namespace services::adsb;
  Aircraft plane{};
  const auto role = [&] { return aircraftRole(plane, "a12345,G-ABCD", "g-meds"); };
  strcpy(plane.callsign, "UKP123A");
  assert(role() == Role::Police);
  strcpy(plane.callsign, "UKP123E");
  assert(role() == Role::Other);
  strcpy(plane.callsign, "HLE05E");
  assert(role() == Role::Medical);
  strcpy(plane.callsign, "HLE025");
  assert(role() == Role::Other);
  plane.hex = 0xA12345;
  assert(role() == Role::Police);
  ++plane.hex;
  strcpy(plane.registration, "G-MEDS");
  assert(role() == Role::Medical);
  strcpy(plane.registration, "G-MED");
  assert(role() == Role::Other);

  using services::update::newerVersion;
  assert(newerVersion("v0.15.10", "0.15.9"));
  assert(!newerVersion("0.15.9", "0.15.10"));
  assert(!newerVersion("0.15.10", "0.15.10"));
  assert(!newerVersion("0.16.0-rc.1", "0.15.10"));
  assert(!newerVersion("4294967296.0.0", "0.15.10"));

  using namespace services::update;
  uint8_t header[kHeaderSize] = {};
  memcpy(header, "PRU1", 4);
  memcpy(header + kBoardOffset, "s3supermini", 12);
  memcpy(header + kVersionOffset, "0.15.0", 7);
  header[kLengthOffset + 2] = 0x1c;
  size_t length = 0;
  assert(!validateHeader(header, "s3supermini", "0.15.0", 0x1c0000, 36, length));
  assert(length == 0x1c0000);
  assert(validateHeader(header, "rd03", nullptr, 0x300000, 36, length));
  assert(validateHeader(header, "s3supermini", "0.15.1", 0x1c0000, 36, length));
  header[kLengthOffset]++;
  assert(validateHeader(header, "s3supermini", nullptr, 0x1c0000, 36, length));
  header[0] = 0xe9;
  assert(validateHeader(header, "s3supermini", nullptr, 0x1c0000, 36, length));
}
