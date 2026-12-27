#include <cassert>
#include <cstring>
#include <string_view>

#include "config.h"
#include "data/aircraft_icons.h"
#include "services/adsb_response.h"
#include "services/adsb_store.h"
#include "services/http_body_framing.h"
#include "ui/units.h"

using namespace services::adsb;
using services::http::BodyFramer;
using services::http::BodyFraming;

static unsigned long now = 5000;
unsigned long millis() { return now; }

struct Fixture {
  std::string_view wire;
  int read() {
    if (wire.empty()) return -1;
    const auto byte = static_cast<unsigned char>(wire.front());
    wire.remove_prefix(1);
    return byte;
  }
};

int main() {
  char url[128];
  formatFeedUrl(url, sizeof(url), "https://example.test/lat/", "/lon/", "/dist/",
                51.5, -0.1, 7.0f);
  assert(std::strcmp(url, "https://example.test/lat/51.500000/lon/-0.100000/dist/4") == 0);

  JsonDocument doc;
  JsonDocument filter;
  buildFilter(filter);
  assert(!deserializeJson(doc, R"({"ac":[]})", DeserializationOption::Filter(filter)));
  assert(validFeedResponse(doc));
  assert(!deserializeJson(doc, R"({"error":"feed unavailable"})"));
  assert(!validFeedResponse(doc));
  assert(!deserializeJson(doc, R"({"ac":{}})"));
  assert(!validFeedResponse(doc));

  for (bool complete : {false, true}) {
    Fixture fixture{complete ? "9\r\n{\"ac\":[]}\r\n0\r\n\r\n"
                             : "9\r\n{\"ac\":[]}"};
    BodyFramer body(fixture, BodyFraming::kChunked, -1);
    assert(!deserializeJson(doc, body));
    body.drain();
    assert(body.complete() == complete);
    assert(body.truncated() != complete);
  }
  Fixture identity{R"({"ac":[]})"};
  BodyFramer truncated(identity, BodyFraming::kIdentity, 20);
  assert(!deserializeJson(doc, truncated));
  truncated.drain();
  assert(truncated.truncated());

  assert(!deserializeJson(doc, R"({"ac":[
    {"lat":51.8,"lon":0,"hex":"aaaaaa"},
    {"lat":51.2,"lon":0,"hex":"bbbbbb"},
    {"lat":51.01,"lon":0,"hex":"cccccc"},
    {"lat":51,"lon":0,"hex":"eeeeee","squawk":"7700","seen_pos":100},
    {"lat":58.1,"lon":0,"hex":"dddddd","squawk":"7700"}
  ]})"));
  Aircraft planes[2]{};
  assert(parseAircraft(doc["ac"].as<JsonArray>(), planes, 2, Filter{}, 51, 0) == 2);
  assert((planes[0].hex == 0xcccccc || planes[1].hex == 0xcccccc));
  publish(planes, 2);
  Alert alert;
  assert(alerts(&alert, 1) == 1 && alert.emergency == kSquawkGeneral);
  now += config::kAdsbStaleMs + 1;
  assert(alerts(&alert, 1) == 0);
  invalidateSnapshot();
  assert(snapshotAircraft(planes, 2, nullptr) == 0);

  // Icon shapes: the type designator wins, the emitter category is the fallback.
  namespace icons = data::aircraft_icons;
  assert(!deserializeJson(doc, R"({"ac":[
    {"lat":51,"lon":0.001,"hex":"000001","t":"B744","category":"A5"},
    {"lat":51,"lon":0.002,"hex":"000002","t":"F16"},
    {"lat":51,"lon":0.003,"hex":"000003","t":"C130"},
    {"lat":51,"lon":0.004,"hex":"000004","t":"EC35","category":"A7"},
    {"lat":51,"lon":0.005,"hex":"000005","t":"GLF6"},
    {"lat":51,"lon":0.006,"hex":"000006","t":"DH8D"},
    {"lat":51,"lon":0.007,"hex":"000007","t":"B789"},
    {"lat":51,"lon":0.008,"hex":"000008","t":"A20N"},
    {"lat":51,"lon":0.009,"hex":"000009","t":"GLID"},
    {"lat":51,"lon":0.010,"hex":"00000a","t":"ZZZZ","category":"A7"},
    {"lat":51,"lon":0.011,"hex":"00000b","category":"A1"}
  ]})"));
  Aircraft typed[11]{};
  assert(parseAircraft(doc["ac"].as<JsonArray>(), typed, 11, Filter{}, 51, 0) == 11);
  const uint8_t want[] = {icons::kShapeFour, icons::kShapeFighter, icons::kShapeTransport,
                          icons::kShapeHeli, icons::kShapeBizjet, icons::kShapeTurboprop,
                          icons::kShapeWide, icons::kShapeJet, icons::kShapeGlider,
                          icons::kShapeHeli, icons::kShapeLight};
  for (const Aircraft& a : typed) assert(a.shape == want[a.hex - 1]);

  // Filters: ground and altitude limits; emergencies and unknown altitudes pass.
  assert(!deserializeJson(doc, R"({"ac":[
    {"lat":51,"lon":0.001,"hex":"000001","alt_baro":"ground"},
    {"lat":51,"lon":0.002,"hex":"000002","alt_baro":800},
    {"lat":51,"lon":0.003,"hex":"000003","alt_baro":12000},
    {"lat":51,"lon":0.004,"hex":"000004","alt_baro":38000},
    {"lat":51,"lon":0.005,"hex":"000005"},
    {"lat":51,"lon":0.006,"hex":"000006","alt_baro":500,"squawk":"7700"},
    {"lat":51,"lon":0.0001,"hex":"000007","alt_baro":"ground","category":"C2","t":"SERV"},
    {"lat":51,"lon":0.0002,"hex":"000008","t":"TWR"}
  ]})"));
  const auto count = [&](const Filter& f, size_t max_out) {
    Aircraft out[8]{};
    return parseAircraft(doc["ac"].as<JsonArray>(), out, max_out, f, 51, 0);
  };
  assert(count(Filter{}, 8) == 5);  // no ground aircraft by default
  Filter ground;
  ground.show_ground = true;
  assert(count(ground, 8) == 6);
  Filter band;
  band.min_alt_ft = 1000;
  band.max_alt_ft = 30000;
  assert(count(band, 8) == 3);  // 12000, unknown, emergency
  assert(count(Filter{}, 2) == 2);
  Aircraft nearest[2]{};
  parseAircraft(doc["ac"].as<JsonArray>(), nearest, 2, Filter{}, 51, 0);
  // The emergency always makes the cut; the nearest other aircraft fills the rest.
  assert((nearest[0].hex == 6) != (nearest[1].hex == 6));
  assert(nearest[0].hex == 2 || nearest[1].hex == 2);

  // Choice: military before the rest, then spread over the area rather than
  // only the nearest (a nearest-only pick would take three of the close four).
  assert(!deserializeJson(doc, R"({"ac":[
    {"lat":51,"lon":0.001,"hex":"000001"},
    {"lat":51,"lon":0.002,"hex":"000002"},
    {"lat":51,"lon":0.003,"hex":"000003"},
    {"lat":51,"lon":0.004,"hex":"000004"},
    {"lat":51.05,"lon":0,"hex":"000005"},
    {"lat":50.9,"lon":0,"hex":"000006","dbFlags":1}
  ]})"));
  Aircraft spread[3]{};
  assert(parseAircraft(doc["ac"].as<JsonArray>(), spread, 3, Filter{}, 51, 0) == 3);
  bool got[7]{};
  for (const Aircraft& a : spread) got[a.hex] = true;
  assert(got[6] && got[1] && got[5]);

  // Units.
  namespace units = ui::units;
  char text[16];
  units::altitudeTag(3500, units::Alt::Feet, text, sizeof(text));
  assert(!strcmp(text, "3500 ft"));
  units::altitudeTag(3500, units::Alt::FlightLevel, text, sizeof(text));
  assert(!strcmp(text, "FL035"));
  units::altitudeTag(3500, units::Alt::Metres, text, sizeof(text));
  assert(!strcmp(text, "1067 m"));
  units::altitudeTag(kAltGround, units::Alt::Metres, text, sizeof(text));
  assert(!strcmp(text, "GND"));
  units::altitudeTag(kAltUnknown, units::Alt::Feet, text, sizeof(text));
  assert(text[0] == '\0');
  units::altitudeCard(36000, units::Alt::Feet, text, sizeof(text));
  assert(!strcmp(text, "36,000 ft"));
  units::altitudeCard(36000, units::Alt::Metres, text, sizeof(text));
  assert(!strcmp(text, "10,973 m"));
  units::altitudeCard(36000, units::Alt::FlightLevel, text, sizeof(text));
  assert(!strcmp(text, "FL360"));
  assert(units::speedFromKnots(100, units::Speed::Knots) == 100);
  assert(units::speedFromKnots(100, units::Speed::Kmh) == 185);
  assert(units::speedFromKnots(100, units::Speed::Mph) == 115);
  assert(units::speedFromKmh(100, units::Speed::Mph) == 62);
  assert(units::speedFromKmh(100, units::Speed::Kmh) == 100);
}
