// TIMER BUILD ONLY (never committed): per-call counts and cycles of the tune grain / film SIMD kernels.
#pragma once
#include <atomic>
#include <cstdint>
#include <x86intrin.h>

namespace vvenc { namespace psytimers {

enum Id { DEQ_SCALED, Q_SCALED, NEED_RDOQ_SCALED, Q_NEAREST, LAST_SCAN, RAISABLE, ENERGY_GAP, BLOCK_SUMS8, SMOOTH_LAP,
          SUM_SHIFTED, UNIT_SUMS, TG2_BUILD, FALLBACK_TILES, FALLBACK_GAP, NUM_IDS };

struct Counter { std::atomic<uint64_t> calls{ 0 }, cycles{ 0 }; };
Counter* counters();

// AC bias reuse: org tiles computed, distinct (picture, address, tile size) among them
void countOrgTiles( const void* orgBlock, std::ptrdiff_t strideBytes, int width, int height, int tile );
void nextPicture();

static inline uint64_t stamp() { _mm_lfence(); const uint64_t t = __rdtsc(); _mm_lfence(); return t; }

struct Scope
{
  Id id; uint64_t t0;
  explicit Scope( Id i ) : id( i ), t0( stamp() ) {}
  ~Scope() { Counter& c = counters()[id]; c.calls++; c.cycles += stamp() - t0; }
};

} }

#define PSY_TIMED( id, expr ) ( [&]() { vvenc::psytimers::Scope psyScope( vvenc::psytimers::id ); return expr; }() )
