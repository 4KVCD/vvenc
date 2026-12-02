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
/** \file     Tg2Probes.cpp
    \brief    DEV probes of the tune-grain-v2 port (SVT-AV1-HDR's film-grain tune, as carried in Tritium)
*/

#include "PsyTimers.h"
#include "Tg2Probes.h"
#include "Tg2QmStore.h"
#include "Buffer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vvenc {

// ---------------------------------------------------------------------------------------------------------------------
// the switches
// ---------------------------------------------------------------------------------------------------------------------

// the number in an environment variable, or valueIfUnset
static double envNumber( const char* name, double valueIfUnset = 0.0 )
{
  const char* text = std::getenv( name );
  return text && *text ? std::atof( text ) : valueIfUnset;
}

static int envInt( const char* name, int valueIfUnset, int minValue, int maxValue )
{
  return std::min( maxValue, std::max( minValue, int( envNumber( name, valueIfUnset ) ) ) );
}

static bool envFlag( const char* name, bool valueIfUnset )
{
  return envNumber( name, valueIfUnset ? 1.0 : 0.0 ) != 0.0;
}

Tg2Recipe Tg2Probes::recipeOfEnvironment()
{
  const char* recipe = std::getenv( "VVENC_TG2_RECIPE" );
  if( recipe && std::strcmp( recipe, "grain" ) == 0 )
  {
    return Tg2Recipe::grain;
  }
  if( recipe && std::strcmp( recipe, "film" ) == 0 )
  {
    return Tg2Recipe::film;
  }
  return Tg2Recipe::none;
}

// The probe values of a recipe: the defaults of the probes' variables
struct Tg2RecipeValues
{
  double acBias;
  int    acBiasFast;
  int    txBias, txBiasLevel;
  int    sharpTx;
  bool   iDeblock;
  double qpCompress;
  int    varBoost, varBoostOctile;
  bool   qm;
  int    qmLumaMin, qmLumaMax, qmChromaMin, qmChromaMax;
  bool   qmRecentre;
  int    noiseNorm, sharpness;
  bool   tpl;
  int    lumaBias;
  bool   noise, uniPred, ifs, noisyAlfOff;
  int    tfStrength;
  bool   tfVq;
  bool   altDlf;
};

// No recipe: every probe off; the level settings are what each probe uses when it is switched on alone.
static const Tg2RecipeValues recipeNone = {
  0.0, 0, 0, 1, 0, false, 0.0, 0, 5, false, 4, 15, 8, 15, true, 0, 0, false, 0, false, false, false, false, -1, false, false };

// grain: SVT-AV1-HDR --tune 6 on Tritium's defaults (Tritium Source/Lib/Globals)
static const Tg2RecipeValues recipeGrain = {
  4.0,            // ac_bias (enc_handle.c 5403)
  1,              // complex_hvs 1 (enc_handle.c 5402): Tritium's first-stage strengths
  2, 2,           // tx_bias as its code runs, at level 2, not tune 6's 1 (enc_handle.c 5404): level 1's deep-layer intra,
                  // small-intra and bi-prediction factors made the background stutter at low rates (crowd run's trees and
                  // flag, Tritium's own --tune 6 too); Brian 2026-12-01 chose level 2 by eye ("no stutter, and it keeps
                  // detail better than tune film and effectively as good as tune grain")
  2,              // sharp_tx 1 and light_rdoq 1 (enc_settings.c 1447, 1449)
  true,           // key-picture loop-filter sharpness (deblocking_filter.c 1480-1482)
  1.0,            // qp_scale_compress_strength (enc_settings.c 1422)
  2, 5,           // variance_boost_strength, variance_octile (enc_settings.c 1412, 1413)
  true, 4, 15, 8, 15,   // min/max_qm_level, min/max_chroma_qm_level (enc_settings.c 1394-1397)
  true,           // the picture's index re-centred after the variance boost (rc_aq.c 303-309)
  1, 1,           // noise_norm_strength, sharpness (enc_settings.c 1443, 1418)
  true,           // TPL (aq_mode 2)
  0,              // luminance_qp_bias (enc_settings.c 1416)
  false, false, false, false,   // the noise-gated controls are dead with the temporal filter off (tune 6)
  -1, false,      // temporal filter off in tune 6: VVenC's MCTF stays off (vvencCfg.cpp)
  false };        // no alt-dlf in Tritium

// film: SVT-AV1-Essential --distortion-bias-preset 2 (Essential Source/Lib/Globals enc_handle.c 5212-5230, 5305-5307 and
// enc_settings.c defaults; design: work/tg2/film_design.md section 5)
static const Tg2RecipeValues recipeFilm = {
  2.0,            // ac_bias 2 (enc_handle.c 5212-5230)
  2,              // complex_hvs 1: Essential's first stage has the full-RD strengths, no TX-bias factor
  2, 2,           // tx_bias 2 (as its code runs)
  2,              // sharp_tx 1; light RDOQ always on (full_loop.c 2021-2033)
  false,          // key-picture sharpness +2 changes no limit under alt-dlf 1 (film_design.md section 9, item 4)
  1.0,            // qp_scale_compress_strength 1 (enc_settings.c 1267)
  2, 4,           // variance_boost_strength 2 (enc_handle.c 5305-5307), variance_octile 4 (enc_settings.c 1260)
  true, 4, 15, 8, 15,   // qm 4-15, chroma qm 8-15 (preset 2's minima)
  false,          // the QM level from base_q_idx as rate control set it (rc_aq.c 221-314: no re-centring)
  1, 1,           // noise_norm_strength 1, sharpness 1 (enc_settings.c 1264)
  true,           // TPL (aq_mode 2, enc_settings.c 1150)
  10,             // luminance_qp_bias 10 (enc_settings.c 1263)
  true, true, true, true,   // tune 0 + noise_adaptive_filtering 4: unipred_bias, ifs, restoration off on noisy pictures
  0, true,        // tf_strength 0, the VQ picture set and decay (enc_handle.c 3444-3496)
  true };         // alt_dlf 1 (enc_handle.c 5229)

static const Tg2RecipeValues& recipeValues( Tg2Recipe recipe )
{
  return recipe == Tg2Recipe::grain ? recipeGrain : recipe == Tg2Recipe::film ? recipeFilm : recipeNone;
}

Tg2Probes Tg2Probes::fromEnvironment()
{
  Tg2Probes probes;
  probes.recipe            = recipeOfEnvironment();
  const Tg2RecipeValues& r = recipeValues( probes.recipe );
  probes.acBias        = std::max( 0.0, envNumber( "VVENC_TG2_ACBIAS", r.acBias ) );
  probes.acBiasFast    = envInt( "VVENC_TG2_ACBIAS_FAST", r.acBiasFast, 0, 2 );
  probes.acRate        = envNumber( "VVENC_TG2_ACRATE" ) != 0.0;
  probes.txBias        = envInt( "VVENC_TG2_TXBIAS", r.txBias, 0, 2 );
  probes.txBiasLevel   = envInt( "VVENC_TG2_TXBIAS_LEVEL", r.txBiasLevel, 1, 3 );
  probes.sharpTx       = envInt( "VVENC_TG2_SHARPTX", r.sharpTx, 0, 2 );
  probes.iDeblock      = envFlag( "VVENC_TG2_IDEBLOCK", r.iDeblock );
  probes.altDlf        = envFlag( "VVENC_TG2_ALTDLF", r.altDlf );
  probes.qpCompress    = std::max( 0.0, envNumber( "VVENC_TG2_QPCOMPRESS", r.qpCompress ) );
  probes.varBoost      = envInt( "VVENC_TG2_VARBOOST", r.varBoost, 0, 4 );
  probes.varBoostCurve = envInt( "VVENC_TG2_VARBOOST_CURVE", -1, -1, 3 );
  probes.varBoostOctile = envInt( "VVENC_TG2_VARBOOST_OCTILE", r.varBoostOctile, 1, 8 );
  probes.qm            = envFlag( "VVENC_TG2_QM", r.qm );
  probes.qmLumaMin     = envInt( "VVENC_TG2_QM_LUMA_MIN",   r.qmLumaMin,   0, TG2_NUM_AV1_QM_LEVELS - 1 );
  probes.qmLumaMax     = envInt( "VVENC_TG2_QM_LUMA_MAX",   r.qmLumaMax,   probes.qmLumaMin, TG2_NUM_AV1_QM_LEVELS - 1 );
  probes.qmChromaMin   = envInt( "VVENC_TG2_QM_CHROMA_MIN", r.qmChromaMin, 0, TG2_NUM_AV1_QM_LEVELS - 1 );
  probes.qmChromaMax   = envInt( "VVENC_TG2_QM_CHROMA_MAX", r.qmChromaMax, probes.qmChromaMin, TG2_NUM_AV1_QM_LEVELS - 1 );
  probes.qmRecentre    = envFlag( "VVENC_TG2_QM_RECENTRE", r.qmRecentre );
  probes.noiseNorm     = envInt( "VVENC_TG2_NOISENORM", r.noiseNorm, 0, 4 );
  probes.sharpness     = envInt( "VVENC_TG2_SHARPQ", r.sharpness, 0, 7 );
  probes.tpl           = envFlag( "VVENC_TG2_TPL", r.tpl );
  probes.lumaBias      = envInt( "VVENC_TG2_LUMABIAS", r.lumaBias, 0, 100 );
  probes.noise         = envFlag( "VVENC_TG2_NOISE", r.noise );
  probes.uniPred       = envFlag( "VVENC_TG2_UNIPRED", r.uniPred );
  probes.ifs           = envFlag( "VVENC_TG2_IFS", r.ifs );
  probes.noisyAlfOff   = envFlag( "VVENC_TG2_NOISY_ALF", r.noisyAlfOff );
  probes.tfStrength    = envInt( "VVENC_TG2_TF", r.tfStrength, -1, 4 );
  probes.tfVq          = envFlag( "VVENC_TG2_TF_VQ", r.tfVq );
  probes.dump          = envNumber( "VVENC_TG2_DUMP" ) != 0.0;
  if( probes.varBoostCurve != 3 && probes.varBoostCurve != -1 )
  {
    probes.varBoostCurve = 0;   // the fork's curves 1 and 2 are not ported
  }
  if( probes.qm )
  {
    probes.qmStore = std::make_shared<Tg2QmStore>();
  }
  return probes;
}

// ---------------------------------------------------------------------------------------------------------------------
// AC bias: strength by picture type (fork: ac_bias.c 177-191 get_effective_ac_bias, 193-209 get_effective_ac_bias_mds0)
// ---------------------------------------------------------------------------------------------------------------------

double tg2EffectiveAcBias( double acBias, bool intraSlice, int temporalId )
{
  if( intraSlice )
  {
    return acBias * 0.3;
  }
  switch( temporalId )
  {
  case 0:  return acBias * 0.6;
  case 1:  return acBias * 0.8;
  case 2:  return acBias * 0.9;
  default: return acBias;
  }
}

double tg2EffectiveAcBiasFast( double acBias, bool intraSlice, int temporalId )
{
  if( intraSlice )
  {
    return 0.05;   // absolute in the fork, not a factor on the strength
  }
  switch( temporalId )
  {
  case 0:  return acBias * 0.1;
  case 1:  return acBias * 0.2;
  case 2:  return acBias * 0.3;
  case 3:  return acBias * 0.5;
  default: return acBias * 0.7;
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// AV1's quantizer scale: several of the fork's rules are written in AV1 quantizer indices
// ---------------------------------------------------------------------------------------------------------------------

// AV1's 8-bit AC quantizer table (AV1 specification, Ac_Qlookup[0]; fork: inv_transforms.c 3364). An entry is 8 times the
// quantizer step in 8-bit sample units of an orthonormal transform: index 255 (1828 / 8 = 228.5) is the step of VVC QP 51.
static constexpr int AV1_NUM_QINDEX = 256;
static const int16_t av1AcQuant[AV1_NUM_QINDEX] = {
  4,    8,    9,    10,   11,   12,   13,   14,   15,   16,   17,   18,   19,   20,   21,   22,   23,   24,   25,
  26,   27,   28,   29,   30,   31,   32,   33,   34,   35,   36,   37,   38,   39,   40,   41,   42,   43,   44,
  45,   46,   47,   48,   49,   50,   51,   52,   53,   54,   55,   56,   57,   58,   59,   60,   61,   62,   63,
  64,   65,   66,   67,   68,   69,   70,   71,   72,   73,   74,   75,   76,   77,   78,   79,   80,   81,   82,
  83,   84,   85,   86,   87,   88,   89,   90,   91,   92,   93,   94,   95,   96,   97,   98,   99,   100,  101,
  102,  104,  106,  108,  110,  112,  114,  116,  118,  120,  122,  124,  126,  128,  130,  132,  134,  136,  138,
  140,  142,  144,  146,  148,  150,  152,  155,  158,  161,  164,  167,  170,  173,  176,  179,  182,  185,  188,
  191,  194,  197,  200,  203,  207,  211,  215,  219,  223,  227,  231,  235,  239,  243,  247,  251,  255,  260,
  265,  270,  275,  280,  285,  290,  295,  300,  305,  311,  317,  323,  329,  335,  341,  347,  353,  359,  366,
  373,  380,  387,  394,  401,  408,  416,  424,  432,  440,  448,  456,  465,  474,  483,  492,  501,  510,  520,
  530,  540,  550,  560,  571,  582,  593,  604,  615,  627,  639,  651,  663,  676,  689,  702,  715,  729,  743,
  757,  771,  786,  801,  816,  832,  848,  864,  881,  898,  915,  933,  951,  969,  988,  1007, 1026, 1046, 1066,
  1087, 1108, 1129, 1151, 1173, 1196, 1219, 1243, 1267, 1292, 1317, 1343, 1369, 1396, 1423, 1451, 1479, 1508, 1537,
  1567, 1597, 1628, 1660, 1692, 1725, 1759, 1793, 1828,
};

// AV1's 8-bit DC quantizer table (AV1 specification, Dc_Qlookup[0]; fork: inv_transforms.c 3419): the fork's TPL rules
// measure the quantizer step with it
static const int16_t av1DcQuant[AV1_NUM_QINDEX] = {
  4,   8,   8,   9,   10,  11,  12,  12,  13,   14,   15,   16,   17,   18,   19,   19,   20,  21,  22,  23,
  24,  25,  26,  26,  27,  28,  29,  30,  31,   32,   32,   33,   34,   35,   36,   37,   38,  38,  39,  40,
  41,  42,  43,  43,  44,  45,  46,  47,  48,   48,   49,   50,   51,   52,   53,   53,   54,  55,  56,  57,
  57,  58,  59,  60,  61,  62,  62,  63,  64,   65,   66,   66,   67,   68,   69,   70,   70,  71,  72,  73,
  74,  74,  75,  76,  77,  78,  78,  79,  80,   81,   81,   82,   83,   84,   85,   85,   87,  88,  90,  92,
  93,  95,  96,  98,  99,  101, 102, 104, 105,  107,  108,  110,  111,  113,  114,  116,  117, 118, 120, 121,
  123, 125, 127, 129, 131, 134, 136, 138, 140,  142,  144,  146,  148,  150,  152,  154,  156, 158, 161, 164,
  166, 169, 172, 174, 177, 180, 182, 185, 187,  190,  192,  195,  199,  202,  205,  208,  211, 214, 217, 220,
  223, 226, 230, 233, 237, 240, 243, 247, 250,  253,  257,  261,  265,  269,  272,  276,  280, 284, 288, 292,
  296, 300, 304, 309, 313, 317, 322, 326, 330,  335,  340,  344,  349,  354,  359,  364,  369, 374, 379, 384,
  389, 395, 400, 406, 411, 417, 423, 429, 435,  441,  447,  454,  461,  467,  475,  482,  489, 497, 505, 513,
  522, 530, 539, 549, 559, 569, 579, 590, 602,  614,  626,  640,  654,  668,  684,  700,  717, 736, 755, 775,
  796, 819, 843, 869, 896, 925, 955, 988, 1022, 1058, 1098, 1139, 1184, 1232, 1282, 1336,
};

// the quantizer step of a VVC QP in 8-bit sample units (orthonormal transform)
static double vvcQuantStep( int qp )
{
  return std::pow( 2.0, ( qp - 4 ) / 6.0 );
}

int tg2VvcQpDiffOfAv1QIndices( int fromQIndex, int toQIndex )
{
  return int( std::floor( 6.0 * std::log2( double( av1AcQuant[toQIndex] ) / av1AcQuant[fromQIndex] ) + 0.5 ) );
}

// the AV1 quantizer index whose step is nearest (in ratio) to the VVC QP's
int tg2Av1QIndexOfVvcQp( int qp )
{
  const double acQuant = 8.0 * vvcQuantStep( qp );
  int    best     = 0;
  double bestDiff = std::abs( std::log( av1AcQuant[0] / acQuant ) );
  for( int i = 1; i < AV1_NUM_QINDEX; i++ )
  {
    const double diff = std::abs( std::log( av1AcQuant[i] / acQuant ) );
    if( diff < bestDiff )
    {
      best     = i;
      bestDiff = diff;
    }
  }
  return best;
}

// ---------------------------------------------------------------------------------------------------------------------
// TPL: the picture QP and the block QP offsets from the dependency ratio r0 (fork: rc_crf_cqp.c 194-361, rc_aq.c 479-603)
// ---------------------------------------------------------------------------------------------------------------------

// The fork's constant-quality mode gives the pictures nothing depends on the configured quantizer, and every picture
//   qstep ratio = sqrt( r0 ) x weight x ( 1 + 0.125 x qp-scale-compress ),   not above the weight when compress > 0
// of it (rc_crf_cqp.c 281-296), weight 0.75 for I pictures, 0.9 for the lowest temporal layer, 1 for the others
// (rc_process.c 46). With all pictures in the TPL group r0 is used as measured, except that an I picture's is divided by
// a factor of the number of temporal layers, 0.7 with six (svt_av1_tpl_hl_islice_div_factor, rc_process.c 43,
// rc_crf_cqp.c 241). The fork takes the highest quantizer index whose step is not above the target, and never one above
// the configured index (297-304): on VVC's coarser QP scale (a QP is 4 to 5 AV1 indices) the QP nearest the target
// ratio, never above 0.
// Not ported: the weight + 0.1 of a lowest-layer picture whose TPL group is cut short (286-289, the end of a sequence).
int tg2TplPicQpOffset( double r0, bool intraPicture, int temporalId, int maxTemporalId, double qpCompressStrength )
{
  static const double     ISLICE_DIV_FACTOR[6] = { 1, 2, 2, 1, 1, 0.7 };   // by the highest temporal layer
  static constexpr double R0_MIN               = 1e-6;                     // rc_process.c 222: R0_MIN_DIVISOR
  r0 = std::max( R0_MIN, intraPicture ? r0 / ISLICE_DIV_FACTOR[std::min( 5, std::max( 0, maxTemporalId ) )] : r0 );

  const double weight    = intraPicture ? 0.75 : temporalId == 0 ? 0.9 : 1.0;
  double       stepRatio = std::sqrt( r0 ) * weight * ( 1.0 + 0.125 * qpCompressStrength );
  if( qpCompressStrength > 0.0 )
  {
    stepRatio = std::min( weight, stepRatio );
  }
  return std::min( 0, int( std::floor( 6.0 * std::log2( stepRatio ) + 0.5 ) ) );
}

// The fork gives block QP offsets to the temporal layers 0-3 of six, 0-2 of five, 0-1 of four, else to the lowest
// (initial_rc_process.c 745-761)
int tg2TplMaxBlockQpLayer( int maxTemporalId )
{
  return std::max( 0, maxTemporalId - 2 );
}

// The fork's svt_av1_get_deltaq_offset (rc_aq.c 479-510) and its use (586-603): the block's quantizer step / sqrt( beta ),
// or / the fourth root where that lowers the step in an inter picture, found on the DC quantizer table, the index change
// kept within +- 35. beta = ( 1 + the block's dependency ) / ( 1 + the picture's ).
int tg2TplBlockQpOffset( int blockQp, double beta, bool intraPicture )
{
  static constexpr int MAX_QINDEX_CHANGE = 9 * 4 - 1;
  const int    startQIndex = tg2Av1QIndexOfVvcQp( blockQp );
  const int    startQuant  = av1DcQuant[startQIndex];
  const double stepFactor  = !intraPicture && beta > 1.0 ? std::sqrt( std::sqrt( beta ) ) : std::sqrt( beta );
  const int    targetQuant = int( std::rint( startQuant / stepFactor ) );

  int qIndex = startQIndex;
  if( targetQuant < startQuant )
  {
    while( qIndex > 0 && av1DcQuant[--qIndex] > targetQuant ) {}
  }
  else if( targetQuant > startQuant )
  {
    while( qIndex < AV1_NUM_QINDEX - 1 && av1DcQuant[++qIndex] < targetQuant ) {}
  }
  const int change    = std::min( MAX_QINDEX_CHANGE, std::max( -MAX_QINDEX_CHANGE, qIndex - startQIndex ) );
  const int newQIndex = std::min( AV1_NUM_QINDEX - 1, std::max( 1, startQIndex + change ) );
  return tg2VvcQpDiffOfAv1QIndices( startQIndex, newQIndex );
}

// ---------------------------------------------------------------------------------------------------------------------
// Sharpness: the plain quantizer in blocks below the picture's quantizer (fork: md_config_process.c 103-125)
// ---------------------------------------------------------------------------------------------------------------------

// For a quantizer index below the reference index the fork lowers the dead zone of its plain quantizer (quantize_b: zbin)
// by offset / 128 of a quantizer step and raises its rounding (48 / 128) by as much, offset = max( 2 x sharpness, index
// difference ). VVenC's plain quantizer has one rounding offset that is both: it gets the fork's change.
int tg2SharpnessRounding128( int blockQp, int referenceQp, int sharpness )
{
  if( sharpness <= 0 || blockQp >= referenceQp )
  {
    return 0;
  }
  const int qIndexDiff = tg2Av1QIndexOfVvcQp( referenceQp ) - tg2Av1QIndexOfVvcQp( blockQp );
  return std::max( sharpness << 1, qIndexDiff );
}

// ---------------------------------------------------------------------------------------------------------------------
// Noise normalization (fork: full_loop.c 1888-1925)
// ---------------------------------------------------------------------------------------------------------------------

int tg2NoiseNormThreshold16( int strength )
{
  switch( strength )
  {
  case 1:  return 9;
  case 2:  return 8;
  case 3:  return 6;
  default: return 4;
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// AV1's loop-filter level and limits (SVT-AV1-Essential deblocking_filter.c 1337-1384, deblocking_common.c 568-587)
// ---------------------------------------------------------------------------------------------------------------------

static constexpr int AV1_MAX_FILTER_LEVEL = 63;   // MAX_LOOP_FILTER

// The fork's estimate of the luma level from the quantizer before its clamp to 0..63 (svt_av1_pick_filter_level_by_q,
// deblocking_filter.c 1354 and 1365-1368: the 10-bit fit ROUND_POWER_OF_TWO( q x 20723 + 4060632, 20 ), 4 less on key
// pictures; q is the 10-bit AC quantizer, 32 x the step in 8-bit units). VVenC codes 10 bit internally.
static int av1FilterGuessByQ( int sliceQp, bool keyPicture )
{
  const int64_t acQuant10 = int64_t( 32.0 * vvcQuantStep( sliceQp ) + 0.5 );
  return int( ( acQuant10 * 20723 + 4060632 + ( 1 << 19 ) ) >> 20 ) - ( keyPicture ? 4 : 0 );
}

static int clampAv1FilterLevel( int level )
{
  return std::min( AV1_MAX_FILTER_LEVEL, std::max( 0, level ) );   // deblocking_filter.c 1382-1384
}

int tg2Av1FilterLevelByQ( int sliceQp, bool keyPicture )
{
  return clampAv1FilterLevel( av1FilterGuessByQ( sliceQp, keyPicture ) );
}

// svt_aom_update_sharpness (deblocking_common.c 568-587)
int tg2Av1InsideLimit( int level, int sharpness )
{
  int limit = level >> ( ( sharpness > 0 ) + ( sharpness > 4 ) );
  if( sharpness > 0 )
  {
    limit = std::min( limit, 9 - sharpness );
  }
  return std::max( 1, limit );
}

int tg2Av1EdgeLimit( int level, int sharpness )
{
  return 2 * ( level + 2 ) + tg2Av1InsideLimit( level, sharpness );
}

// The deblocking offset (in units of 2 table indices) whose table value is nearest the target, searched from the
// configured offset towards the target (down where the target is below the configured offset's value, else up) to the
// syntax's limit of -12 or 12; on a tie the offset nearer the configured one is kept. valueAt( offset ): the table value.
template<typename ValueAt>
static int nearestDeblockOffsetDiv2( int configuredOffsetDiv2, double target, const ValueAt& valueAt )
{
  static constexpr int MIN_OFFSET_DIV2 = -12, MAX_OFFSET_DIV2 = 12;
  const int step = target < valueAt( configuredOffsetDiv2 ) ? -1 : 1;
  int       best = configuredOffsetDiv2;
  for( int offset = configuredOffsetDiv2 + step; offset >= MIN_OFFSET_DIV2 && offset <= MAX_OFFSET_DIV2; offset += step )
  {
    if( std::abs( valueAt( offset ) - target ) < std::abs( valueAt( best ) - target ) )
    {
      best = offset;
    }
  }
  return best;
}

// ---------------------------------------------------------------------------------------------------------------------
// I-slice deblocking (fork: deblocking_filter.c 1476-1482, deblocking_common.c 568-587)
// ---------------------------------------------------------------------------------------------------------------------

// The fork's tune raises AV1's loop-filter sharpness from 1 to 3 on key pictures. Sharpness only enters the interior
// limit of the filter-on decision, min( level >> 1, 9 - sharpness ): 8 becomes 6, so the limit drops only at filter
// levels of 14 and above (x 6/7 at levels 14 and 15, x 0.75 from 16). VVC's counterpart of that edge-activity limit is
// beta. AV1's level is searched per picture at the slow presets; here it is the fork's own estimate from the quantizer
// for 10-bit key pictures (deblocking_filter.c 1421, 1433: ( q x 20723 + 4060632 ) >> 20, - 4, q the 10-bit AC
// quantizer = 32 x the step in 8-bit units): no change up to QP 30, x 6/7 at QP 31, x 0.75 from QP 32.
int tg2IntraBetaOffsetDiv2( int sliceQp, int configuredBetaOffsetDiv2, const uint8_t* betaOfQp, int maxQp )
{
  const int level       = tg2Av1FilterLevelByQ( sliceQp, true );
  const int limitSharp1 = tg2Av1InsideLimit( level, 1 );
  const int limitSharp3 = tg2Av1InsideLimit( level, 3 );
  if( limitSharp3 == limitSharp1 )
  {
    return 0;
  }
  const auto   betaAt     = [&]( int offsetDiv2 ) { return double( betaOfQp[std::min( maxQp, std::max( 0, sliceQp + 2 * offsetDiv2 ) )] ); };
  const double targetBeta = betaAt( configuredBetaOffsetDiv2 ) * limitSharp3 / limitSharp1;
  // the target is below the configured beta: the search goes down to the syntax's minimum of -12
  return nearestDeblockOffsetDiv2( configuredBetaOffsetDiv2, targetBeta, betaAt ) - configuredBetaOffsetDiv2;
}

// ---------------------------------------------------------------------------------------------------------------------
// Deblocking level range (fork: alt-dlf 1, deblocking_filter.c 1163-1246)
// ---------------------------------------------------------------------------------------------------------------------

// alt-dlf 1's level range (search_filter_level_facade, deblocking_filter.c 1235-1240): the fork searches the level only
// within it, luma never below 4
static constexpr int ALT_DLF_MIN_LUMA_LEVEL   = 4;
static constexpr int ALT_DLF_MAX_LUMA_LEVEL   = 10;
static constexpr int ALT_DLF_MIN_CHROMA_LEVEL = 0;
static constexpr int ALT_DLF_MAX_CHROMA_LEVEL = 2;
// the film recipe's loop-filter sharpness (Essential enc_settings.c 1264); its key pictures' 3 gives the same limits up
// to level 13, above every level of the range
static constexpr int ALT_DLF_SHARPNESS = 1;
// the tc table index of an edge of bS 2 lies this far above bS 1's (VVC's DEFAULT_INTRA_TC_OFFSET, LoopFilter.cpp)
static constexpr int TC_INDEX_OFFSET_BS2 = 2;

Tg2AltDlfLevels tg2AltDlfLevels( int sliceQp, bool keyPicture, bool chroma )
{
  // chroma's estimate is half the luma guess, taken before the guess is clamped (deblocking_filter.c 1370)
  const int guess    = av1FilterGuessByQ( sliceQp, keyPicture );
  const int estimate = clampAv1FilterLevel( chroma ? guess / 2 : guess );
  const int minLevel = chroma ? ALT_DLF_MIN_CHROMA_LEVEL : ALT_DLF_MIN_LUMA_LEVEL;
  const int maxLevel = chroma ? ALT_DLF_MAX_CHROMA_LEVEL : ALT_DLF_MAX_LUMA_LEVEL;
  return { estimate, std::min( maxLevel, std::max( minLevel, estimate ) ) };
}

// VVenC's stock deblocking at the component's QP is taken to stand where the fork's filter stands at its estimated level;
// the fork filters at the level in the range instead. VVC's beta tests the flatness beside an edge, as AV1's interior
// limit does; its tc gates and clips the correction across the edge, where AV1's edge limit gates it: each is scaled by
// the ratio of its AV1 limit at the two levels, and the offset whose table value is nearest is coded.
Tg2DeblockOffsets tg2AltDlfOffsets( int sliceQp, int compQp, bool keyPicture, bool chroma, Tg2DeblockOffsets configured,
                                    const uint8_t* betaOfQp, const uint16_t* tcOfQp, int maxQp )
{
  const Tg2AltDlfLevels levels = tg2AltDlfLevels( sliceQp, keyPicture, chroma );
  // level 0 is AV1's filter switched off: no limits to scale from
  if( levels.capped == levels.estimate || levels.estimate == 0 )
  {
    return configured;
  }
  // the table indices clipped as the filter clips them (LoopFilter.cpp xEdgeFilterLuma / xEdgeFilterChroma); tc at
  // bS 2 on I slices (all their edges), at bS 1 on the others
  const int  tcBsOffset = keyPicture ? TC_INDEX_OFFSET_BS2 : 0;
  const auto betaAt     = [&]( int offsetDiv2 ) { return double( betaOfQp[std::min( maxQp, std::max( 0, compQp + 2 * offsetDiv2 ) )] ); };
  const auto tcAt       = [&]( int offsetDiv2 )
  {
    return double( tcOfQp[std::min( maxQp + TC_INDEX_OFFSET_BS2, std::max( 0, compQp + tcBsOffset + 2 * offsetDiv2 ) )] );
  };

  Tg2DeblockOffsets offsets         = configured;
  const int         insideEstimate  = tg2Av1InsideLimit( levels.estimate, ALT_DLF_SHARPNESS );
  const int         insideCapped    = tg2Av1InsideLimit( levels.capped,   ALT_DLF_SHARPNESS );
  if( insideCapped != insideEstimate )
  {
    const double targetBeta = betaAt( configured.betaDiv2 ) * insideCapped / insideEstimate;
    offsets.betaDiv2        = nearestDeblockOffsetDiv2( configured.betaDiv2, targetBeta, betaAt );
  }
  const double targetTc = tcAt( configured.tcDiv2 ) * tg2Av1EdgeLimit( levels.capped, ALT_DLF_SHARPNESS )
                          / tg2Av1EdgeLimit( levels.estimate, ALT_DLF_SHARPNESS );
  offsets.tcDiv2        = nearestDeblockOffsetDiv2( configured.tcDiv2, targetTc, tcAt );
  return offsets;
}

// ---------------------------------------------------------------------------------------------------------------------
// Variance boost (fork: rc_aq.c 82-217 av1_get_deltaq_sb_variance_boost, octile 5, curves 0 and 3; the 8x8 variances:
// pic_analysis_process.c 337-440)
// ---------------------------------------------------------------------------------------------------------------------

static constexpr int VAR_BOOST_UNIT              = 1 << TG2_BLOCK_QP_UNIT_LOG2;   // the fork's 64x64 superblock
static constexpr int VAR_BOOST_SUBBLOCK          = 8;
static constexpr int VAR_BOOST_SUBBLOCKS_PER_ROW = VAR_BOOST_UNIT / VAR_BOOST_SUBBLOCK;
static constexpr int VAR_BOOST_SUBBLOCKS         = VAR_BOOST_SUBBLOCKS_PER_ROW * VAR_BOOST_SUBBLOCKS_PER_ROW;

// what differs between the fork's default curve and its curve for PQ video (rc_aq.c 71-74, 139-205)
struct VarBoostCurve
{
  double strengths[5];       // the exponent's factor of the strengths 0 to 4
  double minVariance;
  int    maxStepRatio;       // VAR_BOOST_MAX_(PQ_)QSTEP_RATIO_BOOST
  int    maxQIndexBoost;     // VAR_BOOST_MAX_(PQ_)DELTAQ_RANGE
  int    qIndexScaleOffset;  // the boost is x ( index + offset ) / ( 255 + offset ): smaller at low quantizer indices
  bool   darkAttenuation;    // PQ: less boost the darker the block
};
static const VarBoostCurve varBoostCurveDefault = { { 0, 0.4,  0.8, 1.2, 1.8 }, 1.0,  8,  80,  200, false };
static const VarBoostCurve varBoostCurvePq      = { { 0, 0.65, 1.1, 1.6, 2.5 }, 0.25, 14, 120, 2000, true };

// The statistics of the 64x64 block at ( unitX, unitY ) x 64 as the fork measures them: on the 8 most significant bits
// of the samples (its analysis reads the 8-bit plane of a high-bit-depth source), samples outside the picture repeating
// its last column and row (it measures the padded source).
struct VarBoostUnitStats
{
  double variances[VAR_BOOST_SUBBLOCKS];   // of the 8x8 blocks, in raster order (varBoostQIndex reorders them)
  double mean;                             // of the 64x64 block
  double variance;                         // of the 64x64 block
};

// the sums of an 8x8 block at ( x, y ) reaching past the picture's right or bottom edge, which repeat its last column
// and row
static void clampedBlockSums( const int16_t* luma, ptrdiff_t stride, int width, int height, int x, int y, int shiftTo8Bit, int& sum, int& sumSquares )
{
  sum = sumSquares = 0;
  for( int dy = 0; dy < VAR_BOOST_SUBBLOCK; dy++ )
  {
    const int16_t* row = luma + std::min( y + dy, height - 1 ) * stride;
    for( int dx = 0; dx < VAR_BOOST_SUBBLOCK; dx++ )
    {
      const int sample = row[std::min( x + dx, width - 1 )] >> shiftTo8Bit;
      sum        += sample;
      sumSquares += sample * sample;
    }
  }
}

static void measureVarBoostUnit( const int16_t* luma, ptrdiff_t stride, int width, int height, int unitX, int unitY, int bitDepth,
                                 VarBoostUnitStats& stats )
{
  const int    shiftTo8Bit     = bitDepth - 8;
  const double samplesPerBlock = VAR_BOOST_SUBBLOCK * VAR_BOOST_SUBBLOCK;
  const int    unitLeft        = unitX << TG2_BLOCK_QP_UNIT_LOG2;
  const int    unitTop         = unitY << TG2_BLOCK_QP_UNIT_LOG2;
  // the 8x8 blocks inside the picture: one kernel call per row of blocks
  const int    insidePerRow    = std::min( VAR_BOOST_SUBBLOCKS_PER_ROW, std::max( 0, ( width - unitLeft ) / VAR_BOOST_SUBBLOCK ) );
  int          sums[VAR_BOOST_SUBBLOCKS], sumSquares[VAR_BOOST_SUBBLOCKS];
  for( int blockRow = 0; blockRow < VAR_BOOST_SUBBLOCKS_PER_ROW; blockRow++ )
  {
    const int y      = unitTop + VAR_BOOST_SUBBLOCK * blockRow;
    const int first  = blockRow * VAR_BOOST_SUBBLOCKS_PER_ROW;
    const int inside = y + VAR_BOOST_SUBBLOCK <= height ? insidePerRow : 0;
    if( inside > 0 )
    {
      PSY_TIMED( BLOCK_SUMS8, g_pelBufOP.blockSumsShifted8x8( luma + y * stride + unitLeft, stride, inside, shiftTo8Bit, sums + first, sumSquares + first ) );
    }
    for( int col = inside; col < VAR_BOOST_SUBBLOCKS_PER_ROW; col++ )
    {
      clampedBlockSums( luma, stride, width, height, unitLeft + VAR_BOOST_SUBBLOCK * col, y, shiftTo8Bit, sums[first + col], sumSquares[first + col] );
    }
  }

  int64_t unitSum = 0, unitSumSquares = 0;
  for( int i = 0; i < VAR_BOOST_SUBBLOCKS; i++ )
  {
    const double mean = sums[i] / samplesPerBlock;
    stats.variances[i] = sumSquares[i] / samplesPerBlock - mean * mean;
    unitSum        += sums[i];
    unitSumSquares += sumSquares[i];
  }
  const double samplesPerUnit = samplesPerBlock * VAR_BOOST_SUBBLOCKS;
  stats.mean     = unitSum / samplesPerUnit;
  stats.variance = unitSumSquares / samplesPerUnit - stats.mean * stats.mean;
}

// the fork's svt_av1_compute_qdelta_fp (rc_aq.c 40-61): the difference of the first indices whose quantizer reaches each value
static int av1QIndexDelta( int startQuant, double targetQuant )
{
  const auto firstIndexReaching = []( double quant )
  {
    int index = 0;   // the fork's search stops one index short of the last
    while( index < AV1_NUM_QINDEX - 2 && av1AcQuant[index] < quant )
    {
      index++;
    }
    return index;
  };
  return firstIndexReaching( targetQuant ) - firstIndexReaching( startQuant );
}

// the AV1 quantizer index of one 64x64 block after its boost; reorders stats.variances
static int varBoostQIndex( VarBoostUnitStats& stats, int baseQIndex, int strength, int octile, const VarBoostCurve& curve )
{
  // the last 8x8 block of the octile and of its two neighbours in ascending order, weighted 1:2:1; the fork sorts all
  // variances, selecting the three ranks gives the same values
  const int    subblocksPerOctile = VAR_BOOST_SUBBLOCKS / 8;
  const int    midIdx   = octile * subblocksPerOctile - 1;
  const int    lowIdx   = std::max( subblocksPerOctile - 1, midIdx - subblocksPerOctile );
  const int    uppIdx   = std::min( VAR_BOOST_SUBBLOCKS - 1, midIdx + subblocksPerOctile );
  double* const v       = stats.variances;
  std::nth_element( v, v + midIdx, v + VAR_BOOST_SUBBLOCKS );
  if( lowIdx < midIdx )
  {
    std::nth_element( v, v + lowIdx, v + midIdx );
  }
  if( uppIdx > midIdx )
  {
    std::nth_element( v + midIdx + 1, v + uppIdx, v + VAR_BOOST_SUBBLOCKS );
  }
  const double variance = std::max( curve.minVariance, ( v[lowIdx] + 2 * v[midIdx] + v[uppIdx] ) / 4 );

  // no boost at a variance of 256 and above, growing fast below
  double stepRatio = std::pow( 1.018, curve.strengths[strength] * ( -10 * std::log2( variance ) + 80 ) );
  if( curve.darkAttenuation )
  {
    // rc_aq.c 171-181: a block with a mean of up to 25000 / 256 (8-bit samples) keeps a quarter of its boost at black,
    // all of it at that mean, unless the 64x64 block as a whole is of mixed variance
    static constexpr double DARK_MEAN = 25000.0 / 256.0;
    if( stats.mean <= DARK_MEAN && !( stats.variance > 256.0 ) )
    {
      const double attenuation = 0.25 + 0.75 * ( stats.mean * stats.mean ) / ( DARK_MEAN * DARK_MEAN );
      stepRatio = ( stepRatio - 1.0 ) * attenuation + 1.0;
    }
  }
  stepRatio = std::min<double>( curve.maxStepRatio, std::max( 1.0, stepRatio ) );

  // The boost in AV1 quantizer indices, scaled down at low indices and capped. The fork compares quantizers in an 8.8
  // fixed point ( x 64 ) and truncates the target: the same here.
  const int baseQuant   = av1AcQuant[baseQIndex] << 6;
  const int targetQuant = int( baseQuant / stepRatio );
  const int qIndexDelta = av1QIndexDelta( av1AcQuant[baseQIndex], targetQuant / 64.0 );
  const int boost       = std::min( curve.maxQIndexBoost, ( baseQIndex + curve.qIndexScaleOffset ) * -qIndexDelta / ( 255 + curve.qIndexScaleOffset ) );
  return std::min( AV1_NUM_QINDEX - 1, std::max( 1, baseQIndex - boost ) );
}

// A decrease only, and not compensated: the fork lowers each superblock's quantizer index by its boost and then moves
// only the picture's index to the middle of the superblocks' range, a range of at most the largest boost (rc_aq.c
// 289-320); every block keeps its own index. The moved index is what the fork's picture-level rules read
// (recentredQIndex: the quantization-matrix level).
void tg2BuildVarBoostQpDrops( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth, int sliceQp, int strength,
                              int octile, int curve, std::vector<int8_t>& qpDrops, int& unitsPerRow, int& recentredQIndex )
{
  unitsPerRow              = ( width  + VAR_BOOST_UNIT - 1 ) >> TG2_BLOCK_QP_UNIT_LOG2;
  const int unitsPerColumn = ( height + VAR_BOOST_UNIT - 1 ) >> TG2_BLOCK_QP_UNIT_LOG2;
  const int baseQIndex     = tg2Av1QIndexOfVvcQp( sliceQp );
  const VarBoostCurve& boostCurve = curve == 3 ? varBoostCurvePq : varBoostCurveDefault;
  qpDrops.assign( size_t( unitsPerRow ) * unitsPerColumn, 0 );

  VarBoostUnitStats stats;
  int minQIndex = AV1_NUM_QINDEX - 1, maxQIndex = 0;
  for( int unitY = 0; unitY < unitsPerColumn; unitY++ )
  {
    for( int unitX = 0; unitX < unitsPerRow; unitX++ )
    {
      measureVarBoostUnit( luma, stride, width, height, unitX, unitY, bitDepth, stats );
      const int qIndex = varBoostQIndex( stats, baseQIndex, strength, octile, boostCurve );
      minQIndex = std::min( minQIndex, qIndex );
      maxQIndex = std::max( maxQIndex, qIndex );
      // back to VVC: the QP difference of the two quantizer steps
      qpDrops[size_t( unitY ) * unitsPerRow + unitX] = int8_t( std::max( 0, -tg2VvcQpDiffOfAv1QIndices( baseQIndex, qIndex ) ) );
    }
  }
  recentredQIndex = minQIndex + ( std::min( maxQIndex - minQIndex, boostCurve.maxQIndexBoost ) >> 1 );
}

// ---------------------------------------------------------------------------------------------------------------------
// Tune film: noise gate and temporal filter (fork = SVT-AV1-Essential, C:/w/ref/SVT-AV1-Essential, Source/Lib/Codec)
// ---------------------------------------------------------------------------------------------------------------------

// svt_estimate_noise_highbd_fp16_c (temporal_filtering.c 3591-3621), over the interior samples: where the Sobel gradient
// is below EDGE_THRESHOLD (8-bit units) the Laplacian's magnitude is summed; the mean x sqrt( pi / 2 ) / 6 is the noise's
// standard deviation (Immerkaer's estimator). Both measures are rounded to 8-bit units sample by sample, as there.
int tg2NoiseLevelFp16( const int16_t* plane, ptrdiff_t stride, int width, int height, int bitDepth )
{
  static constexpr int     EDGE_THRESHOLD    = 50;      // temporal_filtering.h 19
  static constexpr int64_t SQRT_PI_BY_2_FP16 = 82137;   // temporal_filtering.h 20
  static constexpr int     SMOOTH_THRESHOLD  = 16;      // temporal_filtering.h 21: fewer smooth samples, no estimate
  int64_t sum = 0, num = 0;
  PSY_TIMED( SMOOTH_LAP, g_pelBufOP.smoothLaplacianSums( plane, stride, width, height, bitDepth, EDGE_THRESHOLD, sum, num ) );
  return num < SMOOTH_THRESHOLD ? -65536 : int( ( sum * SQRT_PI_BY_2_FP16 ) / ( 6 * num ) );
}

bool tg2ForkFiltersPicture( bool intraPicture, int temporalId )
{
  return !intraPicture && temporalId <= 1;
}

// The fork's luma decay control is 3, + 1 when filt_to_unfilt_diff x 100 / log1p( noise ) > 150 on a non-I picture
// (temporal_filtering.c 2697-2711). filt_to_unfilt_diff is measured only on a filtered I picture and starts at
// ( uint32_t ) ~0 (pd_process.c 5147); no I picture is filtered under the recipe, so the unsigned product wraps to
// 4294967196 and the ratio, an int, depends on log1p( noise ) in 16.16 alone, ( noise x 2016 ) >> 11 for small noise
// (temporal_filtering.c 571-589): 0 for noise 1 (ratio 0), 1 for noise 2 (ratio -100), from noise 3 on 2 or more (ratio
// above 150). The by-the-book value would stay 3.
int tg2TfDecayControl( int lumaNoiseFp16 )
{
  return lumaNoiseFp16 >= 3 ? 4 : 3;
}

// temporal_filtering.c 2714-2741: the configured quantizer's index less percents[ hierarchical levels <= 4 ][ offset ] %
// of its quantizer (md_process.c 24-26), offset 0 for a key picture, else min( layer + 1, 5 ); found with
// svt_av1_compute_qdelta_fp (av1QIndexDelta). The fork's quantizers are fp8: the target is not rounded to an integer.
int tg2TfQIndex( int leafQp, bool intraPicture, int temporalId, int maxTemporalId )
{
  static const int PERCENTS[2][6] = { { 75, 70, 60, 20, 15, 0 }, { 76, 60, 30, 15, 8, 4 } };
  const int    baseQIndex = tg2Av1QIndexOfVvcQp( leafQp );
  const int    offset     = intraPicture ? 0 : std::min( temporalId + 1, 5 );
  const int    percent    = PERCENTS[maxTemporalId <= 4 ? 1 : 0][offset];
  const double target     = av1AcQuant[baseQIndex] * ( 100 - percent ) / 100.0;
  return baseQIndex + av1QIndexDelta( av1AcQuant[baseQIndex], target );
}

// decay = n^2 x q_decay x 2^( 12 - shift ), shift = 10 + ( 4 - tf_strength ) (temporal_filtering.c 2764-2773, 601-606);
// n = decay control x ( 0.7 + log1p( noise ) ) (592-598, 2757; std::log1p in place of the fork's table, under 1e-4
// apart); q_decay = ( q >= 128 ? q^2 >> 5 : max( 4q, 1 ) ) / 256 (2748-2754, TF_QINDEX_CUTOFF 128)
double tg2TfDecay( int decayControl, int noiseFp16, int qIndex, int tfStrength )
{
  const double n         = decayControl * ( 0.7 + std::log1p( std::max( noiseFp16, 0 ) / 65536.0 ) );
  const int    qDecayFp8 = qIndex >= 128 ? ( qIndex * qIndex ) >> 5 : std::max( qIndex << 2, 1 );
  return n * n * ( qDecayFp8 / 256.0 ) * std::ldexp( 1.0, tfStrength - 2 );
}

// The fork's exponent E / decay against VVenC's diff^2 / ( 2 x sw x sigmaSq ): a 10-bit difference squared is 16 times
// the 8-bit one, so the two are equal for the same difference when 2 x sigmaSq = 16 x decay at 10 bits (sw stays VVenC's)
double tg2TfSigmaSq( double decay, int bitDepth )
{
  return std::ldexp( 8.0 * decay, 2 * ( bitDepth - 10 ) );
}

// compute_picture_spatial_statistics (pic_analysis_process.c 602-620): the 64x64 blocks' variances, integers, averaged
// with an integer division; the blocks on the right and bottom edges padded as measureVarBoostUnit pads them
int tg2PicAvgVariance( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth )
{
  const int unitsPerRow    = ( width  + VAR_BOOST_UNIT - 1 ) >> TG2_BLOCK_QP_UNIT_LOG2;
  const int unitsPerColumn = ( height + VAR_BOOST_UNIT - 1 ) >> TG2_BLOCK_QP_UNIT_LOG2;
  VarBoostUnitStats stats;
  int64_t sum = 0;
  for( int unitY = 0; unitY < unitsPerColumn; unitY++ )
  {
    for( int unitX = 0; unitX < unitsPerRow; unitX++ )
    {
      measureVarBoostUnit( luma, stride, width, height, unitX, unitY, bitDepth, stats );
      sum += int64_t( stats.variance );
    }
  }
  return int( sum / ( int64_t( unitsPerRow ) * unitsPerColumn ) );
}

// ---------------------------------------------------------------------------------------------------------------------
// Tune film: luminance QP bias (rc_crf_cqp.c 544-551) and the biases of noisy pictures
// ---------------------------------------------------------------------------------------------------------------------

// new_qindex += rint( -sqrt( ( 255 - avg_luma ) / ( 1024 / ( layer x 4 x 0.01 x bias ) ) ) x new_qindex / 8 ), clamped;
// layer 0 divides by infinity: no change
int tg2LumaBiasQIndex( int qIndex, int avgLuma8, int temporalId, int bias )
{
  if( temporalId == 0 || bias == 0 )
  {
    return qIndex;
  }
  const double change = std::rint( -std::sqrt( ( 255 - avgLuma8 ) / ( 1024.0 / ( temporalId * 4 * ( 0.01 * bias ) ) ) ) * ( qIndex / 8.0 ) );
  return std::min( AV1_NUM_QINDEX - 1, std::max( 1, qIndex + int( change ) ) );
}

// The fork averages its 1 / 16 decimated plane (pic_analysis_process.c 531-593); every sample here, under one level apart
int tg2AvgLuma8( const int16_t* luma, ptrdiff_t stride, int width, int height, int bitDepth )
{
  return int( PSY_TIMED( SUM_SHIFTED, g_pelBufOP.sumShifted( luma, stride, width, height, bitDepth - 8 ) ) / ( int64_t( width ) * height ) );
}

int tg2SvtPictureQp( int sliceQp )
{
  return std::min( 63, std::max( 0, ( tg2Av1QIndexOfVvcQp( sliceQp ) + 2 ) >> 2 ) );
}

// uni_psy_bias (md_process.c 29-33): 85 for picture_qp 0-15, 95 for 16-47, 100 from 48
int tg2UniPredBias100( int svtPictureQp )
{
  return svtPictureQp < 16 ? 85 : svtPictureQp < 48 ? 95 : 100;
}

// ifs_smooth_bias (enc_inter_prediction.c 2113-2116): 130, 120, 110, 100 for picture_qp 0-15, 16-31, 32-47, 48-63
int tg2SmoothFilterBias100( int svtPictureQp )
{
  return svtPictureQp < 16 ? 130 : svtPictureQp < 32 ? 120 : svtPictureQp < 48 ? 110 : 100;
}

// ---------------------------------------------------------------------------------------------------------------------
// Quantization matrices
// ---------------------------------------------------------------------------------------------------------------------

// the fork's aom_get_qmlevel (md_config_process.c 185-188): the quantizer indices spread evenly over the levels
static int av1QmLevel( int qIndex, int firstLevel, int lastLevel )
{
  return std::min( lastLevel, std::max( firstLevel, firstLevel + ( qIndex * ( lastLevel + 1 - firstLevel ) ) / AV1_NUM_QINDEX ) );
}

// The fork takes the luma level from the picture's quantizer index and each chroma level from that plane's index
// (md_config_process.c 338-366), within the configured level ranges. In VVC the chroma planes are quantized at their own
// QPs (the chroma QP table and offsets): the caller passes the index of each plane's QP.
Tg2QmLevels tg2QmLevelsOfQIndices( int lumaQIndex, int cbQIndex, int crQIndex, int lumaMinLevel, int lumaMaxLevel, int chromaMinLevel, int chromaMaxLevel )
{
  const auto inRange = []( int qIndex ) { return std::min( AV1_NUM_QINDEX - 1, std::max( 0, qIndex ) ); };
  Tg2QmLevels levels;
  levels.luma = av1QmLevel( inRange( lumaQIndex ), lumaMinLevel,   lumaMaxLevel );
  levels.cb   = av1QmLevel( inRange( cbQIndex ),   chromaMinLevel, chromaMaxLevel );
  levels.cr   = av1QmLevel( inRange( crQIndex ),   chromaMinLevel, chromaMaxLevel );
  return levels;
}

int Tg2ScalingLists::entryOfCoeff( int id, int x, int y, int log2Width, int log2Height ) const
{
  if( id >= TG2_FIRST_LIST_WITH_DC && x == 0 && y == 0 )
  {
    return dc[id - TG2_FIRST_LIST_WITH_DC];
  }
  const int size     = matrixSize( id );
  const int log2Size = size == 2 ? 1 : size == 4 ? 2 : 3;
  const int column   = ( x << log2Size ) >> log2Width;
  const int row      = ( y << log2Size ) >> log2Height;
  return entries[id][row * size + column];
}

// VVC's list ids (H.266 Table 38): by the block's longer side, then intra before inter, then the component. 2x2 blocks
// are inter chroma only (ids 0, 1); a 64-sample side has lists for luma only (26, 27), chroma takes its 32x32 lists.
// AV1 has one matrix per plane type and size for intra and inter blocks alike, and none below 4x4 (the 2x2 lists are
// its 4x4 chroma matrix, halved in resolution).
void tg2BuildScalingLists( const Tg2QmLevels& levels, Tg2ScalingLists& lists )
{
  static constexpr int NEUTRAL = 16;
  std::memset( lists.entries, NEUTRAL, sizeof( lists.entries ) );
  std::memset( lists.dc,      NEUTRAL, sizeof( lists.dc ) );

  const int levelOfComp[3] = { levels.luma, levels.cb, levels.cr };
  for( int comp = 0; comp < 3; comp++ )
  {
    if( levelOfComp[comp] >= TG2_NUM_AV1_QM_LEVELS - 1 )
    {
      continue;   // AV1's last level: no matrix
    }
    const Tg2Av1QmLists& av1 = g_tg2Av1QmLists[levelOfComp[comp]][comp > 0 ? 1 : 0];
    for( int inter = 0; inter < 2; inter++ )
    {
      const int idInClass = 3 * inter + comp;
      if( comp > 0 && inter )
      {
        std::memcpy( lists.entries[comp - 1], av1.list2x2, sizeof( av1.list2x2 ) );
      }
      std::memcpy( lists.entries[2 + idInClass],  av1.list4x4,   sizeof( av1.list4x4 ) );
      std::memcpy( lists.entries[8 + idInClass],  av1.list8x8,   sizeof( av1.list8x8 ) );
      std::memcpy( lists.entries[14 + idInClass], av1.list16x16, sizeof( av1.list16x16 ) );
      std::memcpy( lists.entries[20 + idInClass], av1.list32x32, sizeof( av1.list32x32 ) );
      lists.dc[idInClass]     = av1.dc[0];
      lists.dc[6 + idInClass] = av1.dc[1];
      if( comp == 0 )
      {
        std::memcpy( lists.entries[26 + inter], av1.list64x64, sizeof( av1.list64x64 ) );
        lists.dc[12 + inter] = av1.dc[2];
      }
    }
  }
}

int Tg2ScalingListApsIds::assign( const Tg2QmLevels& levels, int temporalId, bool randomAccessPoint, bool& send )
{
  if( randomAccessPoint )
  {
    for( Slot& slot : m_slots )
    {
      slot.sent = false;   // a decoder that starts here has none of the earlier parameter sets
    }
  }
  int id = -1;
  for( int i = 0; i < NUM_IDS && id < 0; i++ )
  {
    if( m_slots[i].sent && m_slots[i].levels == levels )
    {
      id = i;
    }
  }
  send = id < 0 || m_slots[id].temporalId > temporalId;
  if( id < 0 )
  {
    id = 0;
    for( int i = 1; i < NUM_IDS; i++ )
    {
      const bool unusedBefore = !m_slots[i].sent && m_slots[id].sent;
      const bool olderUse     = m_slots[i].sent == m_slots[id].sent && m_slots[i].lastUse < m_slots[id].lastUse;
      if( unusedBefore || olderUse )
      {
        id = i;
      }
    }
  }
  Slot& slot = m_slots[id];
  if( send )
  {
    slot.sent       = true;
    slot.levels     = levels;
    slot.temporalId = temporalId;
  }
  slot.lastUse = m_numPictures++;
  return id;
}

} // namespace vvenc
