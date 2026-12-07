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
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER
IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.


------------------------------------------------------------------------------------------- */


/** \file     SEIFilmGrainFit.cpp
    \brief    film grain SEI messages of the film grain analysis, fitted to the grain the coding lost
*/

#include "SEIFilmGrainFit.h"
#include "GOPCfg.h"
#include "CommonLib/Picture.h"
#include "CommonLib/Slice.h"

#include <algorithm>
#include <cmath>
#include <limits>

//! \ingroup EncoderLib
//! \{

namespace vvenc {

// True when the two film grain characteristics SEI messages would be written with the same syntax element values.
static bool sameFilmGrainCharacteristics( const SeiFgc& a, const SeiFgc& b )
{
  if( a.fgcCancelFlag || b.fgcCancelFlag )
  {
    return a.fgcCancelFlag == b.fgcCancelFlag;
  }
  if( a.filmGrainModelId != b.filmGrainModelId || a.separateColourDescriptionPresent != b.separateColourDescriptionPresent
      || a.blendingModeId != b.blendingModeId || a.log2ScaleFactor != b.log2ScaleFactor || a.fgcPersistenceFlag != b.fgcPersistenceFlag )
  {
    return false;
  }
  if( a.separateColourDescriptionPresent
      && ( a.filmGrainBitDepthLumaMinus8 != b.filmGrainBitDepthLumaMinus8 || a.filmGrainBitDepthChromaMinus8 != b.filmGrainBitDepthChromaMinus8
           || a.filmGrainFullRangeFlag != b.filmGrainFullRangeFlag || a.filmGrainColourPrimaries != b.filmGrainColourPrimaries
           || a.filmGrainTransferCharacteristics != b.filmGrainTransferCharacteristics || a.filmGrainMatrixCoeffs != b.filmGrainMatrixCoeffs ) )
  {
    return false;
  }
  for( int c = 0; c < MAX_NUM_COMP; c++ )
  {
    const SeiFgc::CompModel& ca = a.compModel[ c ];
    const SeiFgc::CompModel& cb = b.compModel[ c ];
    // as in SEIWriter: a component is written as present only with intervals and model values
    const bool presentA = ca.presentFlag && ca.numIntensityIntervals > 0 && ca.numModelValues > 0;
    const bool presentB = cb.presentFlag && cb.numIntensityIntervals > 0 && cb.numModelValues > 0;
    if( presentA != presentB )
    {
      return false;
    }
    if( !presentA )
    {
      continue;
    }
    if( ca.numIntensityIntervals != cb.numIntensityIntervals || ca.numModelValues != cb.numModelValues )
    {
      return false;
    }
    for( int i = 0; i < ca.numIntensityIntervals; i++ )
    {
      const SeiFgc::CompModelIntensityValues& va = ca.intensityValues[ i ];
      const SeiFgc::CompModelIntensityValues& vb = cb.intensityValues[ i ];
      if( va.intensityIntervalLowerBound != vb.intensityIntervalLowerBound || va.intensityIntervalUpperBound != vb.intensityIntervalUpperBound
          || !std::equal( va.compModelValue.begin(), va.compModelValue.begin() + ca.numModelValues, vb.compModelValue.begin() ) )
      {
        return false;
      }
    }
  }
  return true;
}

// ====================================================================================================================
// FilmGrainSei: when a message is written
// ====================================================================================================================

void FilmGrainSei::init( const VVEncCfg& cfg, const GOPCfg& gopCfg, const FGAnalyzer& analyzer, const SeiFgc& baseSei,
                         bool fitsLostGrain, bool analyses )
{
  m_encCfg        = &cfg;
  m_baseSei       = baseSei;
  m_fitsLostGrain = fitsLostGrain;
  m_analyses      = analyses;
  m_fgcByStartPoc[ std::numeric_limits<int>::min() ] = FilmGrainParam( analyzer, cfg.m_fgaStrength );   // no grain, until the first analysis measures it
  m_fit.init( cfg, gopCfg, analyzer );
}

// Runs in the finish task of a picture (several at once): changes only the picture.
void FilmGrainSei::measure( Picture& pic ) const
{
  if( m_fitsLostGrain )
  {
    m_fit.measure( pic );
  }
}

// Adds the parameter set of a finished analysis. vvdec keeps synthesizing the grain of a component that a later SEI
// marks as absent (fixed by its pull request 414, open in October 2026), so once a component had grain, a parameter set
// without it signals one interval with scaling factor 0 instead.
void FilmGrainSei::addParameters( const FilmGrainParam& analysed, int analysisStartPoc, bool newShot )
{
  FilmGrainParam param = analysed;
  for( int c = 0; c < MAX_NUM_COMP; c++ )
  {
    SeiFgc::CompModel& cm = param.compModel[ c ];
    if( !cm.presentFlag && m_fgcCompSignalled[ c ] )
    {
      cm.presentFlag           = true;
      cm.numIntensityIntervals = 1;
      cm.numModelValues        = 1;
      cm.intensityValues.resize( 1 );
      cm.intensityValues[ 0 ].intensityIntervalLowerBound = 0;
      cm.intensityValues[ 0 ].intensityIntervalUpperBound = 255;
      cm.intensityValues[ 0 ].compModelValue.assign( 1, 0 );
    }
    m_fgcCompSignalled[ c ] = m_fgcCompSignalled[ c ] || cm.presentFlag;
  }
  // A set cannot apply to pictures whose access units are written already, so that xFilmGrainSeiNeeded, which compares
  // a picture's set with the previous picture's, sees every change. In low delay (coding order = output order) the
  // analysed picture is the last coded of its GOP and its set would otherwise start among the written pictures before
  // it, compare equal with itself and never be signalled. In random access the analysed picture is coded before the
  // rest of its GOP, so its set already starts after every written picture; the one exception, an IDR without leading
  // pictures (idr_no_radl), coded after the pictures before it in output order, carries the message anyway.
  int startPoc = analysisStartPoc;
  if( !m_fgcWritten.empty() )
  {
    startPoc = std::max( startPoc, m_fgcWritten.rbegin()->first + 1 );
  }
#if _DEBUG
  for( auto it = m_fgcByStartPoc.lower_bound( startPoc ); it != m_fgcByStartPoc.end(); ++it )
  {
    CHECKD( it->second.fitFrozen, "a parameter set whose lost-grain fit is in a written access unit was replaced" );
  }
#endif
  m_fgcByStartPoc.erase( m_fgcByStartPoc.lower_bound( startPoc ), m_fgcByStartPoc.end() );
  // a set's shot starts at its own start, or at the start of the shot of the set before it
  param.shotStartPoc = newShot || m_fgcByStartPoc.empty() ? startPoc : m_fgcByStartPoc.rbegin()->second.shotStartPoc;
  m_fgcByStartPoc[ startPoc ] = param;
  // A picture not written yet reads its own set and, for xFilmGrainSeiNeeded, the set of the POC before it. Every such
  // picture is at or above the lowest unwritten POC, so the oldest set is no longer needed once the next one starts
  // below that POC. One access unit can carry the analyses of many scene cuts, so the number kept is not bounded by
  // the GOP's analyses.
  while( m_fgcByStartPoc.size() > 1 && std::next( m_fgcByStartPoc.begin() )->first < m_fgcFirstUnwrittenPoc )
  {
    m_fgcByStartPoc.erase( m_fgcByStartPoc.begin() );
  }
}

const FilmGrainParam& FilmGrainSei::xFilmGrainParametersAt( int poc ) const
{
  const auto next = m_fgcByStartPoc.upper_bound( poc );
  CHECK( next == m_fgcByStartPoc.begin(), "the film grain parameter set of a picture not written yet was dropped" );
  return std::prev( next )->second;
}

FilmGrainParam& FilmGrainSei::xFilmGrainParametersAt( int poc )
{
  return const_cast<FilmGrainParam&>( static_cast<const FilmGrainSei*>( this )->xFilmGrainParametersAt( poc ) );
}

// The film grain SEI of a parameter set; the components the configuration marks absent stay absent.
SeiFgc FilmGrainSei::xFilmGrainSei( const FilmGrainParam& param, ChromaFormat chromaFormat ) const
{
  SeiFgc sei = m_baseSei;
  sei.log2ScaleFactor = param.log2ScaleFactor;
  for( int c = 0; c < getNumberValidComponents( chromaFormat ); c++ )
  {
    if( sei.compModel[ c ].presentFlag )
    {
      sei.compModel[ c ] = param.compModel[ c ];
    }
  }
  return sei;
}

// A persistent film grain SEI message applies to its picture and the following pictures in output order, up to the next
// picture with a message, so repeating it in every access unit (45-60 bytes, 2-3.5% of a low rate encode) is not needed:
// a picture needs it when the picture before it in output order signals other parameters. Random access points, where
// decoding can start, always get the message, and so does a picture with no picture before it written yet in this coded
// layer video sequence (the leading pictures of an IDR, of which the first in output order is not known in coding
// order). Decoding from a CRA, vvdec skips its RASL pictures but applies their messages to the next decoded picture, so
// the first picture after RASL pictures with a message gets one as well.
// The parameters of the picture before are those of its parameter set, also when it isn't written yet. With the
// lost-grain fit (--fga 2 and 3) a picture's message becomes the fitted one of its set (xLostGrainSei), or its
// own fit where the message is required after a scene cut, before its shot's first fit; a picture written before its
// set's first picture in output order, with no message required, has the set's characteristics, as the picture before.
bool FilmGrainSei::xFilmGrainSeiNeeded( const Slice& slice, SeiFgc& sei, ChromaFormat chromaFormat )
{
  if( slice.isIDRorBLA() )
  {
    m_fgcWritten.clear();   // a new coded layer video sequence, where no earlier message persists
    m_fgcDeferred.clear();
  }
  const bool rasl         = slice.nalUnitType == VVENC_NAL_UNIT_CODED_SLICE_RASL;
  const bool randomAccess = slice.isIRAP() || slice.picHeader->gdrPic;
  const bool firstWritten = m_fgcWritten.lower_bound( slice.poc ) == m_fgcWritten.begin();
  const bool afterRasl    = !rasl && m_fgcRaslSeiPending;
  const bool required     = !sei.fgcPersistenceFlag || randomAccess || firstWritten || afterRasl;
  const auto before       = m_fgcWritten.find( slice.poc - 1 );
  bool changed  = false;
  bool deferred = false;
  if( m_fitsLostGrain )
  {
    // the picture before: its own message, or its set's fit (written before its set's first picture, or not written).
    // Its set, when it is another one, is fitted before this picture's, so that the fits stay in output order (a scene
    // cut's first picture coded before the picture before it would otherwise restart the limits for the old shot's set).
    const bool own = before != m_fgcWritten.end() && !m_fgcDeferred.count( slice.poc - 1 );
    if( !required && !own && &xFilmGrainParametersAt( slice.poc - 1 ) != &xFilmGrainParametersAt( slice.poc ) )
    {
      xFreezeLostGrainFit( slice.poc - 1, chromaFormat );
    }
    deferred = !xLostGrainSei( slice.poc, required, chromaFormat, sei );
    if( !deferred && !required )
    {
      changed = !sameFilmGrainCharacteristics( own ? before->second : xFilmGrainParametersAt( slice.poc - 1 ).fit, sei );
    }
  }
  else
  {
    const SeiFgc beforeSei = xFilmGrainSei( xFilmGrainParametersAt( slice.poc - 1 ), chromaFormat );
#if DEBUG_EXTRA_CHECKS
    // a parameter set never applies to pictures written before it was added (addParameters)
    CHECK( before != m_fgcWritten.end() && !sameFilmGrainCharacteristics( before->second, beforeSei ),
           "the film grain parameters of a written picture changed" );
#endif
    changed = !sameFilmGrainCharacteristics( beforeSei, sei );
  }
  const bool needed       = required || changed;

  // in effect for this picture: its own message, or the same characteristics as the picture before (once its set is
  // fitted, for a deferred one)
  m_fgcWritten[ slice.poc ] = sei;
  if( deferred )
  {
    m_fgcDeferred.insert( slice.poc );
  }
  while( m_fgcWritten.size() > FGC_SEI_HISTORY )
  {
    m_fgcDeferred.erase( m_fgcWritten.begin()->first );
    m_fgcWritten.erase( m_fgcWritten.begin() );
  }
  m_fgcRaslSeiPending = rasl && ( m_fgcRaslSeiPending || needed );
  return needed;
}

// Keeps the lowest POC whose access unit is not written yet, for addParameters. Access units are written in
// coding order, which in random access writes some pictures before lower POCs; those wait in a set until every POC
// below them is written. POCs never restart and the first written picture is POC 0.
void FilmGrainSei::xMarkFilmGrainPocWritten( int poc )
{
  m_fgcWrittenAfterUnwritten.insert( poc );
  while( !m_fgcWrittenAfterUnwritten.empty() && *m_fgcWrittenAfterUnwritten.begin() == m_fgcFirstUnwrittenPoc )
  {
    m_fgcWrittenAfterUnwritten.erase( m_fgcWrittenAfterUnwritten.begin() );
    m_fgcFirstUnwrittenPoc++;
  }
}

// The film grain SEI of a picture with the lost-grain fit (--fga 2 and 3), replacing sei, its parameter set's message:
// each parameter set gets one message fitted to the grain the coding lost (xFreezeLostGrainFit), when its first picture
// in output order is written (written in coding order, the pictures of a random access GOP are pooled, one per temporal
// layer, by then). A picture written before it whose message is required (a random access point, the first picture
// after RASL pictures, ...) fits the set at once, from the pictures written so far, when the last fit that limits the
// next is of the same shot, and always in the first shot (nothing before it to stay consistent with): a random access
// point, usually the last picture of its set in output order, then has the same message as the rest of its set, at the
// price of a fit pooled from the GOP before. After a scene cut, before such a fit of the new shot (a cut in the GOP of a
// random access point coded before the cut's pictures), it gets its own fit instead, free of the limits, which limits
// no later fit. One whose message is not required has the characteristics of the picture before it (of the same set):
// returns false, the set is fitted later. One written after a picture of its set with its own fit has the set's fit at
// once.
bool FilmGrainSei::xLostGrainSei( int poc, bool required, ChromaFormat chromaFormat, SeiFgc& sei )
{
  const auto       set      = std::prev( m_fgcByStartPoc.upper_bound( poc ) );
  FilmGrainParam&  param    = set->second;
  const int        firstPoc = std::max( set->first, 0 );   // POCs start at 0
  if( !param.fitFrozen && !required && poc != firstPoc )
  {
    const auto before = m_fgcWritten.find( poc - 1 );   // of the same set
    if( before == m_fgcWritten.end() || m_fgcDeferred.count( poc - 1 ) )
    {
      return false;
    }
  }
  if( param.fitFrozen || !required || poc == firstPoc || m_fit.limitsShot( param.shotStartPoc ) )
  {
    xFreezeLostGrainFit( poc, chromaFormat );
    sei = param.fit;
    return true;
  }
  m_fit.fitAlone( param.shotStartPoc, chromaFormat, sei );   // the picture's own fit, in a new shot
  return true;
}

// Fits the message of the parameter set of poc once (FilmGrainParam::fit), and gives the access units written with the
// set's characteristics before it was fitted their message. In a new shot the limits restart (from the first fit in the
// shot that limits the next one: until then, a required message in the shot gets its own fit). A fit limits the next
// one only when the set before it is fitted (a random access point can fit its set before the earlier sets of its GOP,
// with FgaMaxTempDepth), and two kinds of fit not at all, as the next one would rise slowly from their low values: one
// pooled from intra pictures alone (the first of a shot that starts at a random access point; intra pictures lose
// little grain), and the fits of the sets of a shot's first two pictures (the analyses at a scene cut, the first
// one-sided: in a GOP with a cut, the fit of the cut picture's set held the next set at about half its fit).
void FilmGrainSei::xFreezeLostGrainFit( int poc, ChromaFormat chromaFormat )
{
  const auto      set   = std::prev( m_fgcByStartPoc.upper_bound( poc ) );
  FilmGrainParam& param = set->second;
  if( param.fitFrozen )
  {
    return;
  }
  const bool intraOnly  = m_fit.intraOnly( param.shotStartPoc );
  const bool shotStart  = set->first < param.shotStartPoc + 2;   // the first shot starts at INT_MIN
  const bool inOrder    = set == m_fgcByStartPoc.begin() || std::prev( set )->second.fitFrozen;
  const bool limitsNext = inOrder && !intraOnly && !shotStart;
  const int  firstPoc   = std::max( set->first, 0 );
  param.fit = xFilmGrainSei( param, chromaFormat );
  m_fit.fitSet( param.shotStartPoc, firstPoc, limitsNext, chromaFormat, param.fit );
  param.fitFrozen = true;

  const auto next = std::next( set );
  for( auto it = m_fgcDeferred.lower_bound( set->first ); it != m_fgcDeferred.end() && ( next == m_fgcByStartPoc.end() || *it < next->first ); )
  {
    m_fgcWritten[ *it ] = param.fit;
    it = m_fgcDeferred.erase( it );
  }
}

// The film grain SEI of an access unit, written in coding order, in sei; returns whether the access unit carries it.
bool FilmGrainSei::accessUnit( Picture& pic, const Slice& slice, SeiFgc& sei )
{
  sei = xFilmGrainSei( xFilmGrainParametersAt( slice.poc ), pic.chromaFormat );
  // With the improved analysis (--fga 2 and 3), the messages are fitted to the grain the coding lost, one per
  // parameter set (xLostGrainSei).
  if( m_fitsLostGrain )
  {
    m_fit.keep( pic, slice, xFilmGrainParametersAt( pic.poc ).shotStartPoc );
  }
  const bool needed = xFilmGrainSeiNeeded( slice, sei, pic.chromaFormat );
  if( m_analyses )
  {
    xMarkFilmGrainPocWritten( slice.poc );
  }
  return needed;
}

// ====================================================================================================================
// FGLostGrainFit: what the grain is
// ====================================================================================================================

void FGLostGrainFit::init( const VVEncCfg& cfg, const GOPCfg& gopCfg, const FGAnalyzer& analyzer )
{
  m_encCfg               = &cfg;
  m_analyzer             = &analyzer;
  m_lostGrainLayerWeight = gopCfg.getNumPicsPerTLayer();
  m_lostGrainLatest.resize( m_lostGrainLayerWeight.size() );
}

// The film grain SEIs are fitted to the grain the coding lost: with the improved analysis (--fga 2 and 3), in the final
// pass, when the SEI is written with the pictures (not as one SEI for the whole sequence).
bool FGLostGrainFit::isUsed( const VVEncCfg& cfg, bool finalPass, bool preAnalysis )
{
  return cfg.m_fga >= 2 && cfg.m_fg.m_fgcSEIEnabled && !cfg.m_fg.m_fgcSEIPerPictureSEI
         && finalPass && !preAnalysis;
}

// The grain the coding of a picture lost, for its film grain SEI: per component, the summed 16x16 DCT spectra of the
// original's smoothest blocks and of the reconstruction, per 8-bit block mean (the intensity intervals are known only when the
// SEI is written). Runs when the picture is finished, before its reconstruction can be released; only where the
// lost-grain fit uses them (isUsed, xFitToLostGrain): pic.lostGrain, written only here.
void FGLostGrainFit::measure( Picture& pic ) const
{
  std::shared_ptr<LostGrainMeasure> lost = std::make_shared<LostGrainMeasure>();
  for( int c = 0; c < getNumberValidComponents( pic.chromaFormat ); c++ )
  {
    const ComponentID compId = ComponentID( c );
    m_analyzer->lostGrainSpectra( pic.getOrigBuf( compId ), pic.getRecoBuf( compId ),
                                  m_encCfg->m_internalBitDepth[ toChannelType( compId ) ], lost->spectra[ c ] );
  }
  pic.lostGrain = std::move( lost );
}

// Drops the fitted values of this component whose intensity interval the SEI no longer has (a new analysis can change
// the intervals), so the map stays small.
template<typename LostGrainMap>
static void eraseOtherIntervals( LostGrainMap& map, int c, const SeiFgc::CompModel& cm )
{
  for( auto it = map.begin(); it != map.end(); )
  {
    bool keep = std::get<0>( it->first ) != c;
    for( int i = 0; !keep && i < cm.numIntensityIntervals; i++ )
    {
      keep = std::get<1>( it->first ) == cm.intensityValues[ i ].intensityIntervalLowerBound
             && std::get<2>( it->first ) == cm.intensityValues[ i ].intensityIntervalUpperBound;
    }
    it = keep ? std::next( it ) : map.erase( it );
  }
}

// The fitted value of component c whose intensity interval overlaps [lower, upper] most (a new analysis can move the
// intervals' bounds), or the map's end.
template<typename LostGrainMap>
static typename LostGrainMap::iterator mostOverlapping( LostGrainMap& map, int c, int lower, int upper )
{
  auto best        = map.end();
  int  bestOverlap = 0;
  for( auto it = map.lower_bound( std::make_tuple( c, std::numeric_limits<int>::min(), std::numeric_limits<int>::min() ) );
       it != map.end() && std::get<0>( it->first ) == c; ++it )
  {
    const int overlap = std::min( upper, std::get<2>( it->first ) ) - std::max( lower, std::get<1>( it->first ) ) + 1;
    if( overlap > bestOverlap )
    {
      best        = it;
      bestOverlap = overlap;
    }
  }
  return best;
}

// Both cut-offs are signalled (numModelValues 3), so that the fit can move them; missing values get their defaults
// (horizontal 8, vertical = horizontal).
static void signalBothCutoffs( SeiFgc::CompModel& cm )
{
  if( cm.numModelValues >= 3 )
  {
    return;
  }
  for( int i = 0; i < cm.numIntensityIntervals; i++ )
  {
    std::vector<int>& v = cm.intensityValues[ i ].compModelValue;
    if( v.size() < 3 )
    {
      v.resize( 3 );
    }
    if( cm.numModelValues < 2 )
    {
      v[ 1 ] = 8;
    }
    v[ 2 ] = v[ 1 ];
  }
  cm.numModelValues = 3;
}

// Keeps the spectra of a written picture as the latest of its temporal layer, with the shot of its parameter set, for
// the lost-grain fits (xFitToLostGrain); the picture's own are released.
void FGLostGrainFit::keep( Picture& pic, const Slice& slice, int shotStartPoc )
{
  if( slice.TLayer >= m_lostGrainLatest.size() )
  {
    m_lostGrainLatest.resize( slice.TLayer + 1 );
    m_lostGrainLayerWeight.resize( slice.TLayer + 1, 1 );
  }
  LostGrainPicture& latest = m_lostGrainLatest[ slice.TLayer ];
  latest.shotStartPoc = shotStartPoc;
  latest.intra        = slice.isIntra();
  for( int c = 0; c < MAX_NUM_COMP; c++ )
  {
    // none from a picture without a measure
    latest.spectra[ c ] = pic.lostGrain ? std::move( pic.lostGrain->spectra[ c ] ) : std::vector<LostGrainSpectrum>();
  }
  pic.lostGrain.reset();
}

// Whether the latest written pictures of the shot shotStartPoc are intra pictures alone (such a fit limits no later
// one, FilmGrainSei::xFreezeLostGrainFit).
bool FGLostGrainFit::intraOnly( int shotStartPoc ) const
{
  bool intra = true;
  for( const LostGrainPicture& latest : m_lostGrainLatest )
  {
    // layers with no picture written yet do not count
    intra = intra && ( latest.shotStartPoc != shotStartPoc || latest.intra || latest.spectra[ COMP_Y ].empty() );
  }
  return intra;
}

// Fits sei, the message of a parameter set of the shot shotStartPoc whose first picture is firstPoc, limited by the last
// fit that limits the next (FilmGrainSei::xFreezeLostGrainFit). With limitsNext it becomes that fit; else the limits are
// read from a copy, which is dropped. In a new shot the limits restart.
void FGLostGrainFit::fitSet( int shotStartPoc, int firstPoc, bool limitsNext, ChromaFormat chromaFormat, SeiFgc& sei )
{
  LostGrainState  copy;
  LostGrainState& state = limitsNext ? m_lostGrainState : copy;
  if( !limitsNext )
  {
    copy = m_lostGrainState;
  }
  if( state.shotStartPoc != shotStartPoc )
  {
    state              = LostGrainState();
    state.shotStartPoc = shotStartPoc;
  }
  // the pictures since the first of the set last fitted (sets can be fitted out of output order: at least 1)
  const int numPics = state.setFirstPoc == std::numeric_limits<int>::min() ? 1 : std::max( 1, firstPoc - state.setFirstPoc );
  xFitToLostGrain( shotStartPoc, chromaFormat, numPics, state, sei );
  state.setFirstPoc = firstPoc;
}

// The own fit of a picture whose message is required after a scene cut, before the first fit of its shot that limits
// the next (FilmGrainSei::xLostGrainSei): free of the limits, and limits nothing.
void FGLostGrainFit::fitAlone( int shotStartPoc, ChromaFormat chromaFormat, SeiFgc& sei )
{
  LostGrainState state;
  state.shotStartPoc = shotStartPoc;
  xFitToLostGrain( shotStartPoc, chromaFormat, 1, state, sei );
}

// Fits a message to the grain the coding lost, in sei (the parameter set's): the analyzer measures the source's grain,
// but the coding keeps part of it (the full synthesis would add it twice) and loses the fine band first (the analyzer's
// cut-offs are those of the source's grain). Per component and intensity interval, the spectra of the latest written
// picture of each temporal layer in the shot (the current one included), each per block and weighted by its layer's
// pictures per GOP, so that the pool stands for a GOP's pictures; then xFitLostGrain or xFitLostGrainAr, limited by
// state over numPics pictures.
void FGLostGrainFit::xFitToLostGrain( int shotStartPoc, ChromaFormat chromaFormat, int numPics, LostGrainState& state, SeiFgc& sei ) const
{
  constexpr int N = 16 * 16;
  struct Sums
  {
    double orig[ N ] = {};
    double reco[ N ] = {};
    int    blocks    = 0;
  };
  for( int c = 0; c < getNumberValidComponents( chromaFormat ); c++ )
  {
    SeiFgc::CompModel& cm = sei.compModel[ c ];
    if( !cm.presentFlag || cm.numIntensityIntervals == 0 )
    {
      continue;
    }
    const bool arModel = sei.filmGrainModelId == 1;
    if( !arModel )
    {
      signalBothCutoffs( cm );
    }
    const int n = cm.numIntensityIntervals;
    std::vector<Sums>   pooled( n );
    std::vector<double> weight( n, 0.0 );
    for( size_t layer = 0; layer < m_lostGrainLatest.size(); layer++ )
    {
      const LostGrainPicture& latest = m_lostGrainLatest[ layer ];
      if( latest.shotStartPoc != shotStartPoc || latest.spectra[ c ].empty() )
      {
        continue;
      }
      // the picture's sums per interval: a block mean belongs to the first interval holding it
      std::vector<Sums> sums( n );
      for( const LostGrainSpectrum& s : latest.spectra[ c ] )
      {
        for( int i = 0; i < n; i++ )
        {
          const SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
          if( s.mean8 >= iv.intensityIntervalLowerBound && s.mean8 <= iv.intensityIntervalUpperBound )
          {
            for( int k = 0; k < N; k++ )
            {
              sums[ i ].orig[ k ] += s.orig[ k ];
              sums[ i ].reco[ k ] += s.reco[ k ];
            }
            sums[ i ].blocks += s.blocks;
            break;
          }
        }
      }
      const double w = m_lostGrainLayerWeight[ layer ];
      for( int i = 0; i < n; i++ )
      {
        if( sums[ i ].blocks > 0 )
        {
          for( int k = 0; k < N; k++ )
          {
            pooled[ i ].orig[ k ] += w * sums[ i ].orig[ k ] / sums[ i ].blocks;
            pooled[ i ].reco[ k ] += w * sums[ i ].reco[ k ] / sums[ i ].blocks;
          }
          pooled[ i ].blocks += sums[ i ].blocks;
          weight[ i ]        += w;
        }
      }
    }
    // the weighted mean per block, scaled to all pooled blocks (FGAnalyzer::lostGrainPower divides by them), then reduced
    // to the fit's mean power per frequency group
    std::vector<FGAnalyzer::LostGrainPower> power( n );
    for( int i = 0; i < n; i++ )
    {
      if( weight[ i ] > 0.0 )
      {
        const double perWeight = pooled[ i ].blocks / weight[ i ];
        for( int k = 0; k < N; k++ )
        {
          pooled[ i ].orig[ k ] *= perWeight;
          pooled[ i ].reco[ k ] *= perWeight;
        }
      }
      power[ i ] = FGAnalyzer::lostGrainPower( pooled[ i ].orig, pooled[ i ].reco, pooled[ i ].blocks );
    }
    const ComponentID compId   = ComponentID( c );
    const int         bitDepth = m_encCfg->m_internalBitDepth[ toChannelType( compId ) ];
    if( arModel )
    {
      xFitLostGrainAr( c, bitDepth, sei.log2ScaleFactor, numPics, power, state, cm );
    }
    else
    {
      xFitLostGrain( c, bitDepth, c != COMP_Y && chromaFormat == CHROMA_420, sei.log2ScaleFactor, numPics, power, state, cm );
    }
    eraseOtherIntervals( state.fitted, c, cm );
  }
}

// An interval needs this many pooled blocks to be fitted (xFitLostGrain), and this many for a fit with no value of
// the interval to rise from to go above the analyzer's grain: from fewer, more grain lost than the source has is not
// credible (a one-picture set after a scene cut fitted 125 from 32 blocks where the analyzer measured 86).
static constexpr int MIN_POOLED_BLOCKS   = 32;
static constexpr int MIN_FREE_FIT_BLOCKS = 256;

// One shift (dh, dw) of every interval's cut-offs, the same for all intervals of the component (so the synthesis's limit on
// different cut-off pairs still holds), chosen by the blocks-weighted sum of the intervals' FGAnalyzer::lostGrainFit costs.
// Luma shifts only toward finer grain (dh, dw >= 0): the coding loses luma grain from the fine end first. Chroma also shifts
// toward coarser grain: the coding can lose nearly all of it, and the analyzer's chroma cut-offs can be finer than the
// chroma grain (Top Gun, 4K HDR: cut-offs 7 / 6 put 49 % of the synthesized U grain at u + v 13-30, where the coding lost
// 7 % of its U grain, and 10 % at 3-5, where it lost 44 %). Shifts are tried as 0, 1, -1, 2, -2, ... so that the smallest
// wins a tie. Then per interval the scaling factor fitted at the shifted cut-offs, never more grain
// power than FGAnalyzer::LOST_GRAIN_CAP_POWER times the analyzer's. An interval needs MIN_POOLED_BLOCKS pooled blocks
// to be fitted. So that the synthesized grain does not pulse, per fit (state: the last one) the shift moves at most 1 and
// the scaling factor rises at most max(1, s0 / 8) per 8 of the numPics pictures the fit is for (s0 the analyzer's scaling
// factor; the analyzer's level within 64 pictures from 0) from its last value (of the interval that overlaps it most)
// moved to the new cut-offs at equal power; a lower fit is taken at once (a limit on the way down held the grain above
// the fit for many pictures, see xFitLostGrainAr). With no last value the fit is free, but above the analyzer's grain
// only from MIN_FREE_FIT_BLOCKS pooled blocks. A fit with nothing to fit keeps the shift, an interval without a fit keeps
// its last grain power (at first the analyzer's).
void FGLostGrainFit::xFitLostGrain( int c, int bitDepth, bool chroma420, int log2ScaleFactor, int numPics,
                                    const std::vector<FGAnalyzer::LostGrainPower>& power, LostGrainState& state,
                                    SeiFgc::CompModel& cm )
{
  constexpr int MAX_SHIFT         = 12;
  // static: the lambdas below read them without a capture (MSVC C3493). The cut-offs' range, which
  // FGAnalyzer::lostGrainShape clips to as well (2 .. 14).
  static constexpr int MIN_CUTOFF = 2;
  static constexpr int MAX_CUTOFF = 14;
  const int n = cm.numIntensityIntervals;
  std::vector<int> s0( n ), h0( n ), w0( n );   // the analyzer's values
  for( int i = 0; i < n; i++ )
  {
    const std::vector<int>& v = cm.intensityValues[ i ].compModelValue;
    s0[ i ] = v[ 0 ];
    h0[ i ] = v[ 1 ];
    w0[ i ] = v[ 2 ];
  }
  const bool coarser   = c != COMP_Y;
  const int  numShifts = coarser ? 2 * MAX_SHIFT + 1 : MAX_SHIFT + 1;
  auto shiftAt = [coarser]( int k ) { return coarser ? ( k & 1 ? ( k + 1 ) / 2 : -k / 2 ) : k; };
  auto cutoff  = [coarser]( int x ) { return coarser ? Clip3( MIN_CUTOFF, MAX_CUTOFF, x ) : std::min( MAX_CUTOFF, x ); };

  // Many shifts give an interval the same clipped cut-offs, so every interval is fitted once per distinct pair, when a
  // shift first asks for it, and the grain's shape at a pair is computed once for all intervals.
  static constexpr int NUM_CUTOFFS = MAX_CUTOFF - MIN_CUTOFF + 1;
  struct Fit
  {
    double cost  = 0.0;
    int    scale = 0;
    bool   known = false;
  };
  struct IntervalFits
  {
    Fit at[ NUM_CUTOFFS ][ NUM_CUTOFFS ];
  };
  std::vector<IntervalFits>  intervalFits( n );
  FGAnalyzer::LostGrainShape shapes    [ NUM_CUTOFFS ][ NUM_CUTOFFS ];
  bool                       shapeKnown[ NUM_CUTOFFS ][ NUM_CUTOFFS ] = {};
  auto fitAt = [&]( int i, int h, int w ) -> const Fit&
  {
    const int hIdx = Clip3( MIN_CUTOFF, MAX_CUTOFF, h ) - MIN_CUTOFF;
    const int wIdx = Clip3( MIN_CUTOFF, MAX_CUTOFF, w ) - MIN_CUTOFF;
    Fit& fit = intervalFits[ i ].at[ hIdx ][ wIdx ];
    if( !fit.known )
    {
      if( !shapeKnown[ hIdx ][ wIdx ] )
      {
        shapes    [ hIdx ][ wIdx ] = FGAnalyzer::lostGrainShape( chroma420, hIdx + MIN_CUTOFF, wIdx + MIN_CUTOFF );
        shapeKnown[ hIdx ][ wIdx ] = true;
      }
      fit.cost  = FGAnalyzer::lostGrainFit( power[ i ], bitDepth, chroma420, log2ScaleFactor, s0[ i ], h0[ i ], w0[ i ],
                                            shapes[ hIdx ][ wIdx ], fit.scale );
      fit.known = true;
    }
    return fit;
  };

  double bestCost = -1.0;
  int    bestH = 0, bestW = 0;
  for( int kh = 0; kh < numShifts; kh++ )
  {
    const int dh = shiftAt( kh );
    for( int kw = 0; kw < numShifts; kw++ )
    {
      const int dw = shiftAt( kw );
      double total  = 0.0;
      bool   fitted = false;
      for( int i = 0; i < n; i++ )
      {
        if( power[ i ].blocks < MIN_POOLED_BLOCKS )
        {
          continue;
        }
        const double cost = fitAt( i, cutoff( h0[ i ] + dh ), cutoff( w0[ i ] + dw ) ).cost;
        if( cost >= 0 )
        {
          total += cost * power[ i ].blocks;
          fitted = true;
        }
      }
      if( fitted && ( bestCost < 0 || total < bestCost - 1e-12 ) )
      {
        bestCost = total;
        bestH    = dh;
        bestW    = dw;
      }
    }
  }
  const auto lastShift = state.shift.find( c );
  int dh = bestH, dw = bestW;
  if( lastShift != state.shift.end() )
  {
    const int lastH = lastShift->second.first, lastW = lastShift->second.second;
    dh = bestCost < 0 ? lastH : Clip3( lastH - 1, lastH + 1, bestH );
    dw = bestCost < 0 ? lastW : Clip3( lastW - 1, lastW + 1, bestW );
  }
  if( bestCost >= 0 )   // a fit with nothing to fit records no shift: the first real fit is then free, not 1 per fit from 0
  {
    state.shift[ c ] = std::make_pair( dh, dw );
  }
  // the most the scaling factor may rise over the numPics pictures of the fit, per s0 / 8 (rounded up, at least 1)
  auto riseLimit = [numPics]( int s ) { return std::max( 1, ( s * numPics + 63 ) / 64 ); };
  for( int i = 0; i < n; i++ )
  {
    SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
    const int h = cutoff( h0[ i ] + dh ), w = cutoff( w0[ i ] + dw );
    const int analyzerScale = FGAnalyzer::equalPowerScale( s0[ i ], chroma420, h0[ i ], w0[ i ], h, w );   // the analyzer's power
    const int cap           = FGAnalyzer::lostGrainCapScale( s0[ i ], chroma420, h0[ i ], w0[ i ], h, w );
    const LostGrainKey key( c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    // the interval's last value moved to the new cut-offs at equal power; before its first fit, the analyzer's grain, which
    // is not recorded: the first fit is then free (above the analyzer's only from MIN_FREE_FIT_BLOCKS blocks) instead of
    // rising from the analyzer's by the limit per fit
    const auto last   = mostOverlapping( state.fitted, c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    const bool fitted = last != state.fitted.end();
    const int  held   = fitted ? FGAnalyzer::equalPowerScale( last->second.scale, chroma420, last->second.h, last->second.w, h, w ) : analyzerScale;
    int  scale = held;
    const Fit* lostFit = power[ i ].blocks >= MIN_POOLED_BLOCKS ? &fitAt( i, h, w ) : nullptr;
    const bool fits    = lostFit && lostFit->cost >= 0;
    if( fits )
    {
      const int fit = lostFit->scale;
      scale = fitted                                       ? std::min( fit, held + riseLimit( s0[ i ] ) )
              : power[ i ].blocks >= MIN_FREE_FIT_BLOCKS ? fit
                                                           : std::min( fit, analyzerScale );
    }
    scale = std::min( scale, cap );
    iv.compModelValue[ 0 ] = scale;
    iv.compModelValue[ 1 ] = h;
    iv.compModelValue[ 2 ] = w;
    if( fits || fitted )
    {
      state.fitted[ key ] = { h, w, scale };
    }
  }
}

// The lost-grain fit of the auto-regressive model (--fga 3): the filter stays the analyzer's (one per component; fitting
// its shape to the lost grain as well gained little: on Top Gun's sky the bands u + v 3-5 / 6-8 / 9-12 / 13-30 of
// reconstruction plus synthesis reached 0.22 / 0.38 / 1.39 / 1.21 of the original's power against 0.21 / 0.31 / 1.32 /
// 1.33), and every interval's scaling factor is fitted to the grain the coding lost (FGAnalyzer::lostGrainFitAr), at most
// FGAnalyzer::LOST_GRAIN_CAP_POWER times the analyzer's grain power. Without it the whole analysed grain was synthesized
// on top of the grain the coding kept. As in xFitLostGrain, an interval needs MIN_POOLED_BLOCKS pooled blocks to be
// fitted, an interval without a fit keeps its last value (at first the analyzer's; the value of the interval that
// overlaps it most), and a first fit goes above the analyzer's only from MIN_FREE_FIT_BLOCKS pooled blocks. A fit below
// the interval's last value (state) is taken at once: a limit on the way down held the grain far above what the fit
// asked for, and it did so for many pictures (gangster_chase: after one fit of 112 the fits fell to 84 and 48, the value
// only to 105 and 97, and that picture had 1.96 times the source's finest band between neighbours at 1.0). On the way up the scaling factor
// rises at most an eighth of its last value per 8 of the numPics pictures of the fit (at least 1, at most s0 / 8 per 8
// pictures), so that the grain does not pulse; the price is that a value near 0 rises slowly.
void FGLostGrainFit::xFitLostGrainAr( int c, int bitDepth, int log2ScaleFactor, int numPics,
                                      const std::vector<FGAnalyzer::LostGrainPower>& power, LostGrainState& state,
                                      SeiFgc::CompModel& cm )
{
  if( cm.numIntensityIntervals == 0 )
  {
    return;
  }
  // the grain of the component's filter, computed anew only when the filter changed
  const std::vector<int>& first = cm.intensityValues[ 0 ].compModelValue;
  std::vector<int> filter( first.begin() + 1, first.end() );
  filter.insert( filter.begin(), log2ScaleFactor );
  ArGrainOfFilter& arGrain = state.arGrain[ c ];
  if( arGrain.filter != filter )
  {
    const FGAnalyzer::ArGrain newGrain = FGAnalyzer::arGrain( first, log2ScaleFactor, bitDepth, c == COMP_Y );
    // the scaling factors last fitted are in units of the old filter's grain: keep their grain level, so that a new
    // analysis does not make the grain jump
    for( auto& fitted : state.fitted )
    {
      if( std::get<0>( fitted.first ) == c && !arGrain.filter.empty() && newGrain.stddevPerScale > 0.0 )
      {
        fitted.second.scale = (int) std::lround( fitted.second.scale * arGrain.grain.stddevPerScale / newGrain.stddevPerScale );
      }
    }
    arGrain.grain  = newGrain;
    arGrain.filter = filter;
  }
  const FGAnalyzer::ArGrain& grain = arGrain.grain;

  for( int i = 0; i < cm.numIntensityIntervals; i++ )
  {
    SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
    const int s0 = iv.compModelValue[ 0 ];   // the analyzer's
    const LostGrainKey key( c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    const auto last   = mostOverlapping( state.fitted, c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    const bool fitted = last != state.fitted.end();
    int  scale = fitted ? last->second.scale : s0;
    int  fit;
    const bool fits = power[ i ].blocks >= MIN_POOLED_BLOCKS && FGAnalyzer::lostGrainFitAr( power[ i ], grain, s0, fit ) >= 0;
    if( fits )
    {
      const int step = std::max( 1, ( std::min( s0, scale ) * numPics + 63 ) / 64 );
      scale = fitted                                       ? std::min( fit, scale + step )
              : power[ i ].blocks >= MIN_FREE_FIT_BLOCKS ? fit   // the first fit is free
                                                           : std::min( fit, s0 );
    }
    scale = std::min( scale, FGAnalyzer::lostGrainCapScaleAr( s0 ) );
    iv.compModelValue[ 0 ] = scale;
    if( fits || fitted )
    {
      state.fitted[ key ] = { 0, 0, scale };
    }
  }
}

} // namespace vvenc

//! \}

