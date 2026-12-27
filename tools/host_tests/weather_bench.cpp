#include "services/weather_sampling.h"
#include <cassert>
#include <cstdio>
using namespace services::weather;
int main() {
  for (int range : {5,10,15,25,50,100,200}) {
    int total = 0, peak = 0, count = 0;
    for (int lat = -84; lat <= 84; lat += 2) {
      for (int lon = -180; lon < 180; lon += 3) {
        Sampling sample;
        if (!project({float(lat),float(lon),range * (4.f/3)}, sample)) return 1;
        int columns = int(floor(double(sample.x[kSide-1])/kTile) -
                          floor(double(sample.x[0])/kTile)) + 1;
        int rows = 0, prev = -1;
        for (int y : sample.y) if (y >= 0 && y/kTile != prev) {
          ++rows;
          prev = y/kTile;
        }
#ifndef BASELINE
        if (range >= 50) assert(sample.zoom <= 6 && columns * rows <= 4);
#endif
        peak = std::max(peak,columns*rows);
        total += columns*rows;
        ++count;
      }
    }
    printf("%d km: %.3f mean, %d peak\n",range,double(total)/count,peak);
  }
}
