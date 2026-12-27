#include <cassert>
#include "services/update_notice.h"

using namespace services::update;
int main() {
  Schedule daily;
  assert(daily.due(0));
  daily.complete(100, false);
  assert(!daily.due(60099) && daily.due(60100));
  daily.complete(60100, false);
  assert(!daily.due(180099) && daily.due(180100));
  for (int i = 0; i < 32; ++i) daily.complete(i, false);
  assert(daily.interval == 3600000);
  const uint32_t start = UINT32_MAX - 3;
  daily.complete(start, true);
  assert(!daily.due(start+86399999) && daily.due(start+86400000));
  assert(withinWindow(start+29999,start) && !withinWindow(start+30000,start));

  Notice n;
  RecordCheck check;
  assert(n.parse("1.2.3", ""));
  check.begin(n);
  assert(check.found() && !strcmp(n.lines[0],"No release notes"));
  assert(!n.parse("123456789.123.45", ""));
  assert(!n.parse("1.2.3","RD03NOTES|1.2.3|a|b|c|END"));
  assert(!n.parse("1.2.3","RD03NOTES|1.2.3|1234567890123456789012345|b|c|d|END"));
  const char record[] = "RD03NOTES|1.2.3|123456789012345678901234|b|c|d|END";
  assert(!n.parse("1.2.4",record));
  assert(n.parse("1.2.3",record));
  auto bytes = reinterpret_cast<const uint8_t*>(record);
  for (size_t i = 0; i < strlen(record); ++i) {
    check.begin(n);
    check.feed(bytes,i);
    assert(!check.found());
    check.feed(bytes+i,strlen(record)-i);
    assert(check.found());
  }
  uint8_t header[kHeaderSize]{};
  assert(n.matches(header));
  header[kDigestOffset+31] = 1;
  assert(!n.matches(header));
}
