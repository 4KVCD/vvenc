// TIMER BUILD ONLY (never committed)
#include "PsyTimers.h"
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <unordered_set>

namespace vvenc { namespace psytimers {

Counter* counters() { static Counter c[NUM_IDS]; return c; }

static std::mutex                   g_mutex;
static std::unordered_set<uint64_t> g_seen;
static uint64_t                     g_orgTiles = 0, g_distinct = 0, g_pictures = 0;

void nextPicture()
{
  std::lock_guard<std::mutex> lock( g_mutex );
  g_seen.clear();
  g_pictures++;
}

void countOrgTiles( const void* orgBlock, std::ptrdiff_t strideBytes, int width, int height, int tile )
{
  std::lock_guard<std::mutex> lock( g_mutex );
  for( int y = 0; y + tile <= height; y += tile )
    for( int x = 0; x + tile <= width; x += tile )
    {
      const uint64_t addr = uint64_t( reinterpret_cast<uintptr_t>( orgBlock ) + y * strideBytes + 2 * x );
      g_orgTiles++;
      if( g_seen.insert( ( addr << 1 ) | ( tile == 8 ? 1 : 0 ) ).second )
        g_distinct++;
    }
}

struct Report
{
  ~Report()
  {
    static const char* names[NUM_IDS] = { "xDeQuantScaled", "xQuantScaled", "xNeedRdoqScaled", "xQuantNearest", "xLastLevelScanPos",
                                          "xRaisableLevels", "m_tg2EnergyGap", "blockSumsShifted8x8", "smoothLaplacianSums",
                                          "sumShifted", "m_unitSums", "buildTg2OrgEnergies", "fallback tiles", "fallback gap" };
    // the cost of an empty timed scope, subtracted per call
    uint64_t overhead = ~0ull;
    for( int i = 0; i < 1000; i++ ) { const uint64_t t0 = stamp(); const uint64_t t1 = stamp(); overhead = std::min( overhead, t1 - t0 ); }
    fprintf( stderr, "PSYTIMERS overhead %llu cycles per call (subtracted)\n", ( unsigned long long ) overhead );
    for( int i = 0; i < NUM_IDS; i++ )
    {
      const uint64_t calls = counters()[i].calls, cycles = counters()[i].cycles;
      const uint64_t net   = cycles > calls * overhead ? cycles - calls * overhead : 0;
      fprintf( stderr, "PSYTIMERS %-20s calls %12llu cycles %14llu per-call %10.1f\n", names[i], ( unsigned long long ) calls,
               ( unsigned long long ) net, calls ? double( net ) / double( calls ) : 0.0 );
    }
    fprintf( stderr, "PSYTIMERS org tiles %llu distinct %llu pictures %llu\n", ( unsigned long long ) g_orgTiles,
             ( unsigned long long ) g_distinct, ( unsigned long long ) g_pictures );
  }
} g_report;

} }
