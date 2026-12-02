/* -----------------------------------------------------------------------------
The copyright in this software is being made available under the Clear BSD
License, included below. No patent rights, trademark rights and/or
other Intellectual Property Rights other than the copyrights concerning
the Software are granted under this license.

The Clear BSD License

Copyright (c) 2019-2026, Fraunhofer-Gesellschaft zur Förderung der angewandten Forschung e.V. & The VVenC Authors.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted (subject to the limitations in the disclaimer below) provided that
the following conditions are met:

     * Redistributions of source code must retain the above copyright notice,
     this list of conditions and the following disclaimer.

     * Redistributions in binary form must reproduce the above copyright
     notice, this list of conditions and the following disclaimer in the
     documentation and/or other materials provided with the distribution.

     * Neither the name of the copyright holder nor the names of its
     contributors may be used to endorse or promote products derived from this
     software without specific prior written permission.

NO EXPRESS OR IMPLIED LICENSES TO ANY PARTY'S PATENT RIGHTS ARE GRANTED BY
THIS LICENSE. THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
OF SUCH DAMAGE.


------------------------------------------------------------------------------------------- */
/** \file     Tg2Probes.h
    \brief    DEV probes of the tune-grain-v2 port (SVT-AV1-HDR's film-grain tune, as carried in Tritium)
*/

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace vvenc {

class Tg2QmStore;

// DEV probes, never part of a PR: each tool of the port sits behind its own environment variable, read once when the
// encoder's configuration is set up (VVEncCfg::xInitCfgMembers). With no variable set every probe is off and the encoder
// writes the same streams as without this code. The fork's file:line of each tool is given where the tool is coded.
//
// VVENC_TG2_RECIPE sets every probe to one of the ported tunes; a probe's own variable, when set, still decides that
// probe. The recipe also changes the configuration before its checks run (vvencCfg.cpp: tg2ApplyGrainRecipe,
// tg2ApplyFilmRecipe).
//   grain: the fork's film-grain tune, SVT-AV1-HDR --tune 6 on Tritium's defaults (C:/w/ref/tritium)
//   film:  SVT-AV1-Essential --distortion-bias-preset 2 (C:/w/ref/SVT-AV1-Essential)
// The values of each recipe are in Tg2Probes.cpp (recipeValues).
enum class Tg2Recipe { none, grain, film };

struct Tg2Probes
{
  Tg2Recipe recipe  = Tg2Recipe::none;   // VVENC_TG2_RECIPE=grain | film

  double acBias     = 0.0;     // VVENC_TG2_ACBIAS=<strength>: the Hadamard AC-energy gap in every full-RD distortion (0: off; grain 4.0, film 2.0)
  int    acBiasFast = 0;       // VVENC_TG2_ACBIAS_FAST=1: the same term, with Tritium's first-stage strengths, in the SATD lists of intra and merge;
                               //                          2: with the full-RD strengths and no TX-bias factor (Essential's first stage)
  bool   acRate     = false;   // VVENC_TG2_ACRATE=1: the fork's rate credit of the luma AC levels (ablation only)
  int    txBias     = 0;       // VVENC_TG2_TXBIAS=1: the distortion factors of intra / compound / smooth-filter candidates; 2: as the fork's code
                               //                     really runs (uni-predicted CIIP and GPM not biased)
  int    txBiasLevel = 1;      // VVENC_TG2_TXBIAS_LEVEL=<1..3>: the fork's --tx-bias value; 2 keeps only the intra 64x64 factor and the
                               //                                smooth-filter factor, 3 only the latter (grain 2: 1 stutters; film 2)
  int    sharpTx    = 0;       // VVENC_TG2_SHARPTX=1: luma levels decided by distortion alone; 2: also the light chroma rule. Exact
                               //                      without dependent quantization (QuantRDOQ::quant), approximated with it (DepQuant::quant)
  bool   iDeblock   = false;   // VVENC_TG2_IDEBLOCK=1: a lower deblocking beta on I slices at high QP
  bool   altDlf     = false;   // VVENC_TG2_ALTDLF=1: the fork's alt-dlf 1 level range (4-10 luma, 0-2 chroma) as slice deblocking
                               //                    offsets (film 1); VVENC_TG2_IDEBLOCK is ignored with it
  double qpCompress = 0.0;     // VVENC_TG2_QPCOMPRESS=<strength>: the factor ( 1 + 0.125 x strength ) on the picture's quantizer-step
                               //                        ratio of VVENC_TG2_TPL (the fork: 1.0); nothing without that probe
  int    varBoost   = 0;       // VVENC_TG2_VARBOOST=<1..4>: a lower QP for 64x64 blocks of low 8x8 variance (the fork: 2)
  int    varBoostCurve = -1;   // VVENC_TG2_VARBOOST_CURVE=<0|3>: the boost's curve; unset: 3 for PQ video, else 0 (enc_handle.c 5409-5413)
  int    varBoostOctile = 5;   // VVENC_TG2_VARBOOST_OCTILE=<1..8>: the octile of the 8x8 variances the boost reads (grain 5, film 4)
  bool   qm         = false;   // VVENC_TG2_QM=1: AV1's quantization matrices as VVC scaling lists, the level by the picture's QP
  // VVENC_TG2_QM_LUMA_MIN / _LUMA_MAX / _CHROMA_MIN / _CHROMA_MAX=<0..15>: the range of the matrix levels (15: flat)
  int    qmLumaMin = 4,   qmLumaMax   = 15;
  int    qmChromaMin = 8, qmChromaMax = 15;
  bool   qmRecentre = true;    // VVENC_TG2_QM_RECENTRE=0: the matrix level from the picture's own QP, not from the middle of its blocks' range
                               //                          after the variance boost (Tritium re-centres, Essential does not)
  int    noiseNorm  = 0;       // VVENC_TG2_NOISENORM=<1..4>: noise normalization of the luma levels (the fork: 1); without DepQuant only
  int    sharpness  = 0;       // VVENC_TG2_SHARPQ=<1..7>: the plain quantizer's rounding in blocks coded below the QP of the pictures
                               //                       nothing depends on (the fork: 1)
  bool   tpl        = false;   // VVENC_TG2_TPL=1: the picture QP and the 64x64 QP offsets from the CU tree's dependency ratio r0 (needs BIM 1)
  int    lumaBias   = 0;       // VVENC_TG2_LUMABIAS=<0..100>: Essential's luminance QP bias, a lower QP for dark pictures above layer 0 (film 10)
  bool   noise      = false;   // VVENC_TG2_NOISE=1: the fork's noise estimate in MCTF and its "noisy picture" gate (needs MCTF)
  bool   uniPred    = false;   // VVENC_TG2_UNIPRED=1: single-reference candidates cheaper on noisy pictures (needs VVENC_TG2_NOISE)
  bool   ifs        = false;   // VVENC_TG2_IFS=1: the half-sample smoothing filter dearer on noisy pictures (needs VVENC_TG2_NOISE)
  bool   noisyAlfOff = false;  // VVENC_TG2_NOISY_ALF=1: no ALF / CCALF on noisy pictures (needs VVENC_TG2_NOISE)
  int    tfStrength = -1;      // VVENC_TG2_TF=<0..4>: MCTF's sigma from the fork's temporal-filter decay at this --tf-strength; -1: VVenC's
  bool   tfVq       = false;   // VVENC_TG2_TF_VQ=1: MCTF filters only the fork's pictures (inter, layers 0 and 1), the fork's tighter
                               //                    decay on noisy flat pictures
  bool   dump       = false;   // VVENC_TG2_DUMP=1: print one full-RD luma decision of the I picture (IntraSearch::xTg2LumaFracBits) and each
                               //                   picture's QP, quantization-matrix levels and mean block QP offset

  // The quantizer tables of the scaling lists in use (VVENC_TG2_QM), shared by every copy of the configuration: the
  // tables of a level are built once, by the first picture that needs them.
  std::shared_ptr<Tg2QmStore> qmStore;

  bool usesBlockQps() const { return varBoost > 0 || tpl; }

  static Tg2Probes fromEnvironment();
  // VVENC_TG2_RECIPE, readable before the configuration is set up
  static Tg2Recipe recipeOfEnvironment();
};

// AC bias: the strength of a picture (fork: ac_bias.c 177-209)
double tg2EffectiveAcBias    ( double acBias, bool intraSlice, int temporalId );
double tg2EffectiveAcBiasFast( double acBias, bool intraSlice, int temporalId );

// The AV1 quantizer index whose quantizer step is nearest that of a VVC QP: the fork's rules are written in these indices
int tg2Av1QIndexOfVvcQp( int qp );
// the QP difference of the quantizer steps of two AV1 quantizer indices, rounded to whole QPs
int tg2VvcQpDiffOfAv1QIndices( int fromQIndex, int toQIndex );

// I-slice deblocking: the beta offset (in units of 2, zero or negative) that lowers the deblocking beta of a slice coded at
// sliceQp as AV1's loop-filter sharpness 3 lowers its interior limit against sharpness 1; betaOfQp is the beta table
int tg2IntraBetaOffsetDiv2( int sliceQp, int configuredBetaOffsetDiv2, const uint8_t* betaOfQp, int maxQp );

// Deblocking level range (fork: SVT-AV1-Essential alt-dlf 1). The fork's estimate of the luma loop-filter level of a
// 10-bit picture from its quantizer, AV1's levels 0..63 (deblocking_filter.c 1337-1384)
int tg2Av1FilterLevelByQ( int sliceQp, bool keyPicture );
// AV1's interior limit (lim) and edge limit (mblim) of a loop-filter level at a sharpness (deblocking_common.c 568-587)
int tg2Av1InsideLimit( int level, int sharpness );
int tg2Av1EdgeLimit  ( int level, int sharpness );
// A plane's level estimate (chroma: from half the luma guess, deblocking_filter.c 1370) and that level kept within the
// alt-dlf 1 range, 4..10 for luma and 0..2 for chroma (deblocking_filter.c 1235-1240)
struct Tg2AltDlfLevels
{
  int estimate;
  int capped;
};
Tg2AltDlfLevels tg2AltDlfLevels( int sliceQp, bool keyPicture, bool chroma );
struct Tg2DeblockOffsets
{
  int betaDiv2 = 0;
  int tcDiv2   = 0;
  bool operator==( const Tg2DeblockOffsets& other ) const { return betaDiv2 == other.betaDiv2 && tcDiv2 == other.tcDiv2; }
  bool operator!=( const Tg2DeblockOffsets& other ) const { return !( *this == other ); }
};
// The deblocking offsets of one component of a slice coded at sliceQp (keyPicture: an I slice) whose component is coded
// at compQp: beta scaled as AV1's interior limit and tc as its edge limit scale from the estimated level to the level in
// the range. configured: the slice's offsets before the rule, returned where nothing changes. betaOfQp: VVC's beta table,
// maxQp + 1 entries; tcOfQp: its tc table, maxQp + 3 entries.
Tg2DeblockOffsets tg2AltDlfOffsets( int sliceQp, int compQp, bool keyPicture, bool chroma, Tg2DeblockOffsets configured,
                                    const uint8_t* betaOfQp, const uint16_t* tcOfQp, int maxQp );

// Variance boost: the QP decrease (>= 0) of every 64x64 block of a picture, row by row, unitsPerRow blocks per row.
// curve 0: the fork's default, 3: its curve for PQ video.
static constexpr int TG2_BLOCK_QP_UNIT_LOG2 = 6;   // the fork's 64x64 superblock, the unit of its block QPs
// recentredQIndex: the AV1 quantizer index of the picture after the fork has moved it to the middle of the blocks' range
void tg2BuildVarBoostQpDrops( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth, int sliceQp, int strength,
                              int octile, int curve, std::vector<int8_t>& qpDrops, int& unitsPerRow, int& recentredQIndex );

// TPL (fork: rc_crf_cqp.c 281-297): the QP of a picture below the QP of the pictures nothing depends on, from its
// dependency ratio r0 = own distortion / ( own distortion + what later pictures owe it ); never above 0.
// maxTemporalId: the highest temporal layer of the GOP (5 for a GOP of 32, the fork's six layers).
int tg2TplPicQpOffset( double r0, bool intraPicture, int temporalId, int maxTemporalId, double qpCompressStrength );
// TPL (fork: rc_aq.c 479-510, 586-603): the QP offset of a 64x64 block coded at blockQp whose dependency is beta times
// the picture's
int tg2TplBlockQpOffset( int blockQp, double beta, bool intraPicture );
// the highest temporal layer whose blocks get that offset (initial_rc_process.c 745-761)
int tg2TplMaxBlockQpLayer( int maxTemporalId );

// Sharpness (fork: md_config_process.c 103-125): what the plain quantizer adds to its rounding offset, in 1 / 128 of a
// quantizer step, in a block coded below the reference QP; 0 elsewhere
int tg2SharpnessRounding128( int blockQp, int referenceQp, int sharpness );

// Noise normalization (fork: full_loop.c 1888-1925): the least sixteenths of a quantizer step by which raising a level
// has to bring it nearer its coefficient
int tg2NoiseNormThreshold16( int strength );

// ---------------------------------------------------------------------------------------------------------------------
// Tune film (SVT-AV1-Essential): the noise gate, the temporal filter's strength, the luminance QP bias and the biases of
// noisy pictures
// ---------------------------------------------------------------------------------------------------------------------

// The fork's noise estimate of a plane (temporal_filtering.c 3591-3621): the edge-masked Laplacian's mean, in 8-bit sample
// units, 16.16 fixed point; -65536 when the plane has too few smooth samples for an estimate
int tg2NoiseLevelFp16( const int16_t* plane, ptrdiff_t stride, int width, int height, int bitDepth );
// A picture is noisy when the luma estimate is at least this. The fork tests log1p( noise ) in 16.16 >= 16000
// (pd_process.c 3864, svt_aom_noise_log1p_fp16 temporal_filtering.c 571-589): its table of ln( x ) x 65536 in steps of
// 1 / 32 has 14623 and 16242 at the entries 40 and 41 (x = 1.25, 1.28125), the interpolation 14623 + rest x 1619 / 2048
// reaches 16000 from rest 1742, so noise >= 81920 + 1742 - 65536 = 18126 (0.2766 of an 8-bit level). An unreliable
// estimate (-65536) is not noisy.
static constexpr int TG2_NOISY_LEVEL_FP16 = 18126;
// the pictures the fork's temporal filter processes under the recipe: no key pictures (enable_tf_key 0), layers 0 and 1
// only (pd_process.c 4512-4525); the noise is estimated on them alone
bool tg2ForkFiltersPicture( bool intraPicture, int temporalId );
// the temporal filter's luma decay control of a filtered inter picture (temporal_filtering.c 2697-2711; chroma: 6)
int tg2TfDecayControl( int lumaNoiseFp16 );
// the fork's flat-picture limit of its noisy rule (definitions.h 88: VQ_PIC_AVG_VARIANCE_TH)
static constexpr int TG2_VQ_PIC_AVG_VARIANCE = 1000;
// the AV1 quantizer index the fork's temporal filter reads for a picture of a temporal layer (temporal_filtering.c
// 2714-2741), from the configured quantizer's QP; maxTemporalId: the GOP's highest temporal layer
int tg2TfQIndex( int leafQp, bool intraPicture, int temporalId, int maxTemporalId );
// the fork's decay of its filter weights (temporal_filtering.c 2748-2773, 592-606) for a plane's decay control and noise
// estimate, the quantizer index and --tf-strength, in 8-bit squared sample units
double tg2TfDecay( int decayControl, int noiseFp16, int qIndex, int tfStrength );
// MCTF's sigma^2 whose exponent equals the fork's for the same sample difference: VVenC weighs exp( -diff^2 / ( 2 x sw x
// sigmaSq ) ) with diff in internal samples, the fork exp( -E / decay ) with E in 8-bit units (sw: VVenC's own factor)
double tg2TfSigmaSq( double decay, int bitDepth );
// the fork's pic_avg_variance (pic_analysis_process.c 602-620): the mean of the 64x64 blocks' variances, 8-bit samples
int tg2PicAvgVariance( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth );

// The fork's luminance QP bias (rc_crf_cqp.c 544-551): the quantizer index of a picture of the temporal layer with
// the mean 8-bit luma avgLuma8, at strength bias (0..100)
int tg2LumaBiasQIndex( int qIndex, int avgLuma8, int temporalId, int bias );
// the mean of the luma samples in 8-bit units, rounded down
int tg2AvgLuma8( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth );

// The fork's picture_qp, ( base_q_idx + 2 ) >> 2 (0..63), of a slice QP: its tables of noisy pictures are indexed by it
int tg2SvtPictureQp( int sliceQp );
// the cost factor in percent of a single-reference candidate on a noisy picture (md_process.c 29-33: uni_psy_bias)
int tg2UniPredBias100( int svtPictureQp );
// the cost factor in percent of the smooth interpolation filter on a noisy picture (enc_inter_prediction.c 2113-2116)
int tg2SmoothFilterBias100( int svtPictureQp );

// ---------------------------------------------------------------------------------------------------------------------
// Quantization matrices (fork: md_config_process.c 185-188, 304-368; AV1's tables: q_matrices.h)
// ---------------------------------------------------------------------------------------------------------------------

static constexpr int TG2_NUM_AV1_QM_LEVELS = 16;   // AV1's levels 0 (steepest) to 14, and 15: no matrix
static constexpr int TG2_NUM_SCALING_LISTS = 28;   // VVC's scaling lists (H.266 7.3.2.21)
static constexpr int TG2_FIRST_LIST_WITH_DC = 14;  // the lists of 16x16 and larger blocks code their DC entry apart

// The VVC scaling lists made from AV1's matrices of one level and plane type (Tg2QmTables.cpp, generated): row by row,
// rows = vertical frequency; 16 is the neutral entry. The lists of 16x16 and larger blocks are 8x8 with a DC entry.
struct Tg2Av1QmLists
{
  uint8_t list2x2[4];
  uint8_t list4x4[16];
  uint8_t list8x8[64];
  uint8_t list16x16[64];
  uint8_t list32x32[64];
  uint8_t list64x64[64];
  uint8_t dc[3];   // of 16x16, 32x32, 64x64
};
extern const Tg2Av1QmLists g_tg2Av1QmLists[TG2_NUM_AV1_QM_LEVELS - 1][2];

// AV1's matrix levels of a picture
struct Tg2QmLevels
{
  int luma = TG2_NUM_AV1_QM_LEVELS - 1;
  int cb   = TG2_NUM_AV1_QM_LEVELS - 1;
  int cr   = TG2_NUM_AV1_QM_LEVELS - 1;
  bool operator==( const Tg2QmLevels& other ) const { return luma == other.luma && cb == other.cb && cr == other.cr; }
  int  key() const { return ( luma * TG2_NUM_AV1_QM_LEVELS + cb ) * TG2_NUM_AV1_QM_LEVELS + cr; }
};
// from the AV1 quantizer indices of the picture's planes and the level ranges (Tritium: luma 4-15, chroma 8-15)
Tg2QmLevels tg2QmLevelsOfQIndices( int lumaQIndex, int cbQIndex, int crQIndex, int lumaMinLevel, int lumaMaxLevel, int chromaMinLevel, int chromaMaxLevel );

// The 28 scaling lists of a picture as VVC signals them: entries[id] row by row (rows = vertical frequency), 2x2 for the
// ids 0-1, 4x4 for 2-7, 8x8 from 8 on; dc[id - 14] for the ids from 14 on.
struct Tg2ScalingLists
{
  uint8_t entries[TG2_NUM_SCALING_LISTS][64];
  uint8_t dc[TG2_NUM_SCALING_LISTS - TG2_FIRST_LIST_WITH_DC];

  static int matrixSize( int id ) { return id < 2 ? 2 : id < 8 ? 4 : 8; }
  // the entry for the coefficient ( x, y ) of a width x height transform block (H.266 8.7.3)
  int entryOfCoeff( int id, int x, int y, int log2Width, int log2Height ) const;
};
void tg2BuildScalingLists( const Tg2QmLevels& levels, Tg2ScalingLists& lists );

// The scaling-list parameter sets of the stream. VVC has 8 of them, fewer than the level combinations, so an id is
// given the lists of the picture that needs them, in decoding order: a picture reuses an id that holds its lists when
// that parameter set was sent after the last random access point and in a temporal layer not above the picture's (a
// decoder that drops the higher layers still has it); else its lists are sent with it, in the id that holds them
// already or in the one unused the longest.
class Tg2ScalingListApsIds
{
public:
  // the id for a picture in decoding order; send: the parameter set has to be written with this picture
  int assign( const Tg2QmLevels& levels, int temporalId, bool randomAccessPoint, bool& send );

private:
  static constexpr int NUM_IDS = 8;
  struct Slot
  {
    bool        sent       = false;
    Tg2QmLevels levels;
    int         temporalId = 0;
    int64_t     lastUse    = -1;
  };
  Slot    m_slots[NUM_IDS];
  int64_t m_numPictures = 0;
};

} // namespace vvenc
