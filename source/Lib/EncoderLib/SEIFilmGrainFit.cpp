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
#include "EncStage.h"
#include "GOPCfg.h"
#include "CommonLib/Picture.h"
#include "CommonLib/Slice.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
  if( fitsLostGrain )
  {
    m_fit.init( cfg, gopCfg, analyzer );
  }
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

// The display's transfer function: PQ and HLG from the HDR mode; every other mode, a PQ stream tagged only in its VUI
// included, is taken as SDR, as the rest of the encoder takes it.
static FGAnalyzer::DisplayTransfer displayTransfer( vvencHDRMode hdrMode )
{
  switch( hdrMode )
  {
  case VVENC_HDR_PQ:
  case VVENC_HDR_PQ_BT2020:
    return FGAnalyzer::DISPLAY_PQ;
  case VVENC_HDR_HLG:
  case VVENC_HDR_HLG_BT2020:
    return FGAnalyzer::DISPLAY_HLG;
  default:
    return FGAnalyzer::DISPLAY_GAMMA;
  }
}

void FGLostGrainFit::init( const VVEncCfg& cfg, const GOPCfg& gopCfg, const FGAnalyzer& analyzer )
{
  m_encCfg               = &cfg;
  m_analyzer             = &analyzer;
  m_lostGrainLayerWeight = gopCfg.getNumPicsPerTLayer();
  m_lostGrainLatest.resize( m_lostGrainLayerWeight.size() );

  constexpr int NUM_LEVELS = 256, MID_GREY = 128;   // 8 bits
  const FGAnalyzer::DisplayTransfer transfer  = displayTransfer( cfg.m_HdrMode );
  const bool                        fullRange = cfg.m_videoFullRangeFlag;
  m_lumaBands.resize( NUM_LEVELS );
  for( int level = 0; level < NUM_LEVELS; level++ )
  {
    m_lumaBands[ level ] = FGAnalyzer::lostGrainBands( false, cfg.m_SourceWidth, cfg.m_SourceHeight,
                                                       FGAnalyzer::displayLuminance( level, transfer, fullRange ) );
  }
  m_chromaBands = FGAnalyzer::lostGrainBands( cfg.m_internChromaFormat == CHROMA_420, cfg.m_SourceWidth, cfg.m_SourceHeight,
                                              FGAnalyzer::displayLuminance( MID_GREY, transfer, fullRange ) );
}

// The film grain SEIs are fitted to the grain the coding lost: with the improved analysis (--fga 2 and 3), in the final
// pass, when the SEI is written with the pictures (not as one SEI for the whole sequence).
bool FGLostGrainFit::isUsed( const VVEncCfg& cfg, bool finalPass, bool preAnalysis )
{
  return cfg.m_fga >= 2 && cfg.m_fg.m_fgcSEIEnabled && !cfg.m_fg.m_fgcSEIPerPictureSEI
         && finalPass && !preAnalysis;
}

// The grain the coding of a picture lost, for its film grain SEI: per component, what the coding took from the
// original's smoothest flat 64x64 tiles, per band and 8-bit tile mean (the intensity intervals are known only when the
// SEI is written). Runs when the picture is finished, before its reconstruction can be released; only where the
// lost-grain fit uses them (isUsed, xFitToLostGrain): pic.lostGrain, written only here.
// Beside it, the grain those tiles hold, from the original of the picture before it in output order (the link QPA reads
// too, PreProcess::xLinkPrevQpaBufs, made for the fit also without QPA and held until the picture is encoded): of the two
// neighbours it is the one that is always there. The next one may belong to a group of pictures that has not arrived,
// or be coded already with its source lent to new input (EncGOP::xReleasePictures). Not across a scene cut, where the
// difference is of two scenes, and not for the first picture, which is linked to itself. The original two before it, by
// the same link, tells where the one before it repeats part of its grain (FGAnalyzer::lostGrainSpectra): only where both
// are of the picture's scene, so not for the picture after a scene cut either (every picture carries the latest cut
// before it).
void FGLostGrainFit::measure( Picture& pic ) const
{
  const bool startsScene   = pic.m_picShared->fgaSceneCut();
  const bool secondOfScene = pic.m_picShared->fgaLastSceneCutPoc() == pic.poc - 1;
  std::shared_ptr<LostGrainMeasure> lost = std::make_shared<LostGrainMeasure>();
  for( int c = 0; c < getNumberValidComponents( pic.chromaFormat ); c++ )
  {
    const ComponentID compId   = ComponentID( c );
    const CPelBuf     org      = pic.getOrigBuf( compId );
    const CPelBuf     linked   = pic.getOrigBufPrev( compId, PREV_FRAME_1 );
    const CPelBuf     prevOrg  = startsScene || linked.buf == org.buf ? CPelBuf() : linked;
    const CPelBuf     prevOrg2 = !prevOrg.buf || secondOfScene ? CPelBuf() : pic.getOrigBufPrev( compId, PREV_FRAME_2 );
    m_analyzer->lostGrainSpectra( org, pic.getRecoBuf( compId ), prevOrg, prevOrg2,
                                  m_encCfg->m_internalBitDepth[ toChannelType( compId ) ], compId == COMP_Y,
                                  m_encCfg->m_videoFullRangeFlag, lost->spectra[ c ] );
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
// the lost-grain fits (xFitToLostGrain); the picture's own are released. The grain the tiles of the layer's picture
// before held is remembered as it leaves the pool (m_tileGrain), in coding order.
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
    FGAnalyzer::rememberTileGrain( latest.spectra[ c ], m_tileGrain[ c ] );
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

// The intensity interval of the component's message an 8-bit tile mean belongs to: the first one holding it; -1: none.
static int intervalOf( const SeiFgc::CompModel& cm, int mean8 )
{
  for( int i = 0; i < cm.numIntensityIntervals; i++ )
  {
    const SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
    if( mean8 >= iv.intensityIntervalLowerBound && mean8 <= iv.intensityIntervalUpperBound )
    {
      return i;
    }
  }
  return -1;
}

// Adds the tiles and powers of a spectrum to sums (of an intensity interval).
static void addSpectrum( const LostGrainSpectrum& s, LostGrainSpectrum& sums )
{
  for( int b = 0; b < LostGrainSpectrum::BANDS; b++ )
  {
    for( int d = 0; d < LostGrainSpectrum::DIRECTIONS; d++ )
    {
      sums.lost    [ b ][ d ] += s.lost    [ b ][ d ];
      sums.temporal[ b ][ d ] += s.temporal[ b ][ d ];
    }
  }
  sums.quarterTiles         += s.quarterTiles;
  sums.temporalQuarterTiles += s.temporalQuarterTiles;
}

// Fits a message to the grain the coding lost, in sei (the parameter set's): the analyzer measures the source's grain,
// but the coding keeps part of it (the full synthesis would add it twice) and loses the fine grain first (the analyzer's
// cut-offs are those of the source's grain). Per component and intensity interval, the lost grain of the latest written
// picture of each temporal layer in the shot (the current one included), each per tile and weighted by its layer's
// pictures per GOP, so that the pool stands for a GOP's pictures, at most the grain the tiles hold
// (FGAnalyzer::tileGrain: the pool's standing tiles, then those of the pictures coded before outside the pool, then all
// the coding took, and at most that of the least grainy of the pool's pictures); then xFitLostGrain or xFitLostGrainAr,
// limited by state over numPics pictures. The frequency model's scaling factors can come out above the largest one
// signalled (FGAnalyzer::lostGrainLargestScale): the SEI's log2 scale factor is then lowered for them.
void FGLostGrainFit::xFitToLostGrain( int shotStartPoc, ChromaFormat chromaFormat, int numPics, LostGrainState& state, SeiFgc& sei ) const
{
  constexpr int BANDS = LostGrainSpectrum::BANDS, DIRECTIONS = LostGrainSpectrum::DIRECTIONS;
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
    std::vector<FGAnalyzer::LostGrainPower> power( n );
    std::vector<double>                     weight( n, 0.0 ), temporalWeight( n, 0.0 );
    // per interval, the sums of those of the pool's pictures with standing tiles (FGAnalyzer::tileGrain)
    std::vector<std::vector<LostGrainSpectrum>> pictureSums( n );
    for( size_t layer = 0; layer < m_lostGrainLatest.size(); layer++ )
    {
      const LostGrainPicture& latest = m_lostGrainLatest[ layer ];
      if( latest.shotStartPoc != shotStartPoc || latest.spectra[ c ].empty() )
      {
        continue;
      }
      // the picture's sums per interval
      std::vector<LostGrainSpectrum> sums( n );
      for( const LostGrainSpectrum& s : latest.spectra[ c ] )
      {
        const int i = intervalOf( cm, s.mean8 );
        if( i >= 0 )
        {
          addSpectrum( s, sums[ i ] );
        }
      }
      // the picture's mean per tile and per standing tile, weighted by its layer
      const double w = m_lostGrainLayerWeight[ layer ];
      for( int i = 0; i < n; i++ )
      {
        if( sums[ i ].quarterTiles > 0 )
        {
          for( int b = 0; b < BANDS; b++ )
          {
            for( int d = 0; d < DIRECTIONS; d++ )
            {
              power[ i ].lost[ b ][ d ] += w * sums[ i ].lost[ b ][ d ] * 4 / sums[ i ].quarterTiles;
            }
          }
          power[ i ].quarterTiles += sums[ i ].quarterTiles;
          weight[ i ]             += w;
        }
        if( sums[ i ].temporalQuarterTiles > 0 )
        {
          for( int b = 0; b < BANDS; b++ )
          {
            for( int d = 0; d < DIRECTIONS; d++ )
            {
              power[ i ].temporal[ b ][ d ] += w * sums[ i ].temporal[ b ][ d ] * 4 / sums[ i ].temporalQuarterTiles;
            }
          }
          power[ i ].temporalQuarterTiles += sums[ i ].temporalQuarterTiles;
          temporalWeight[ i ]             += w;
          pictureSums[ i ].push_back( sums[ i ] );
        }
      }
    }
    // the grain the tiles of each interval's brightness held in the pictures that left the pool (m_tileGrain)
    std::vector<LostGrainSpectrum> earlier( n );
    for( const LostGrainSpectrum& s : m_tileGrain[ c ] )
    {
      const int i = intervalOf( cm, s.mean8 );
      if( i >= 0 )
      {
        addSpectrum( s, earlier[ i ] );
      }
    }
    // and in the latest pictures of other shots, which are not remembered until a picture of their layer replaces them:
    // at a cut, the last pictures of the shot before are in neither the pool nor m_tileGrain otherwise
    for( const LostGrainPicture& latest : m_lostGrainLatest )
    {
      if( latest.shotStartPoc == shotStartPoc )
      {
        continue;
      }
      for( const LostGrainSpectrum& s : latest.spectra[ c ] )
      {
        const int i = intervalOf( cm, s.mean8 );
        if( i >= 0 )
        {
          addSpectrum( s, earlier[ i ] );
        }
      }
    }
    std::vector<FGAnalyzer::LostGrainBands> bands( n );
    for( int i = 0; i < n; i++ )
    {
      // the means over the pool's pictures (without tiles the sums are 0)
      for( int b = 0; b < BANDS; b++ )
      {
        for( int d = 0; d < DIRECTIONS; d++ )
        {
          power[ i ].lost    [ b ][ d ] /= weight        [ i ] > 0.0 ? weight        [ i ] : 1.0;
          power[ i ].temporal[ b ][ d ] /= temporalWeight[ i ] > 0.0 ? temporalWeight[ i ] : 1.0;
        }
      }
      // at most the grain the tiles hold (FGAnalyzer::tileGrain), in every band and direction
      const FGAnalyzer::TileGrain grain = FGAnalyzer::tileGrain( power[ i ], earlier[ i ], pictureSums[ i ] );
      for( int b = 0; b < BANDS; b++ )
      {
        for( int d = 0; d < DIRECTIONS; d++ )
        {
          power[ i ].lost[ b ][ d ] = std::min( power[ i ].lost[ b ][ d ], grain.power[ b ][ d ] );
        }
      }
      power[ i ].unknownGrainShare = grain.unknownShare;
      const SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
      bands[ i ] = c == COMP_Y ? m_lumaBands[ ( iv.intensityIntervalLowerBound + iv.intensityIntervalUpperBound ) / 2 ] : m_chromaBands;
    }
    const ComponentID compId   = ComponentID( c );
    const int         bitDepth = m_encCfg->m_internalBitDepth[ toChannelType( compId ) ];
    if( arModel )
    {
      xFitLostGrainAr( c, bitDepth, sei.log2ScaleFactor, numPics, power, bands, state, cm );
    }
    else
    {
      xFitLostGrain( c, bitDepth, c != COMP_Y && chromaFormat == CHROMA_420, sei.log2ScaleFactor, numPics, power, bands, state, cm );
    }
    eraseOtherIntervals( state.fitted, c, cm );
  }
  if( sei.filmGrainModelId == 0 )   // the AR model's log2 scale factor is the unit of its filter too: its fit stays in range
  {
    sei.log2ScaleFactor -= FGAnalyzer::lostGrainSignalledScales( sei.log2ScaleFactor, sei.compModel );
  }
}

// A scaling factor in units of the log2 scale factor to, from units of from (rounded): the grain's amplitude is the
// scaling factor over 2^log2ScaleFactor, and every analysis chooses its log2 scale factor anew
// (FGAnalyzer::getSignalledParameters).
static int scaleInUnitsOf( int scale, int from, int to )
{
  return to >= from ? scale << ( to - from ) : ( scale + ( 1 << ( from - to - 1 ) ) ) >> ( from - to );
}

// An interval needs this many pooled tiles to be fitted (a mean of fewer is not reliable), and this many for a fit with
// no value of the interval to rise from to go above the analyzer's grain: from fewer, more grain lost than the source
// has is not credible. The pool counts quarter tiles (LostGrainSpectrum).
static constexpr int MIN_POOLED_TILES   = 12;
static constexpr int MIN_FREE_FIT_TILES = 96;

// An interval that never had a fit (too few flat tiles at its intensity) would keep the analyzer's grain, all of the
// source's grain on top of the grain the coding kept, beside intervals reduced to the grain the coding lost. It takes
// the share of the analyzer's grain that the nearest fitted interval got, but never more than its own grain.
// analyzerScale: the analyzer's scaling factors (at the cut-offs used); hasFit: the intervals with a fit of their own,
// now or before.
static void scaleUnfittedLikeNeighbours( const std::vector<int>& analyzerScale, const std::vector<char>& hasFit, std::vector<int>& scale )
{
  const int n = (int) scale.size();
  for( int i = 0; i < n; i++ )
  {
    if( hasFit[ i ] )
    {
      continue;
    }
    int nearest = -1;
    for( int j = 0; j < n; j++ )
    {
      if( hasFit[ j ] && analyzerScale[ j ] > 0 && ( nearest < 0 || std::abs( j - i ) < std::abs( nearest - i ) ) )
      {
        nearest = j;
      }
    }
    if( nearest >= 0 )
    {
      const int like = (int) std::lround( double( analyzerScale[ i ] ) * scale[ nearest ] / analyzerScale[ nearest ] );
      scale[ i ] = std::min( scale[ i ], like );
    }
  }
}

// The cut-offs are chosen in two steps, with margins in shares of the cost of no grain at all, so that they mean the
// same whatever the grain's power (a share of 0.01 is the band the eye weighs most missing 10 % of its amplitude). The
// eye's cost decides first: the pairs whose seen cost is within LOST_GRAIN_MARGIN of the least are candidates. Among
// them the cost that counts every fitted band decides: the fine grain is kept where that costs the coarse grain little,
// and pairs the eye cannot tell apart do not take turns with the pictures' noise. The current pair stays while its seen
// cost is within LOST_GRAIN_KEEP_MARGIN of the least and no candidate's all-bands cost is lower by LOST_GRAIN_MARGIN.
static constexpr double LOST_GRAIN_MARGIN      = 0.02;
static constexpr double LOST_GRAIN_KEEP_MARGIN = 0.03;

// The tiles-weighted sums of the intervals' fits (FGAnalyzer::LostGrainFit) at every pair of cut-offs.
struct LostGrainCutoffCosts
{
  std::vector<double> seen, allBands;
  double              seenOfNone = 0.0, allBandsOfNone = 0.0;
  explicit LostGrainCutoffCosts( int pairs ) : seen( pairs, 0.0 ), allBands( pairs, 0.0 ) {}
};

// The pair of cut-offs (its index in costs) the component should have; current: the pair it has, below 0: none yet.
static int bestLostGrainCutoffs( const LostGrainCutoffCosts& costs, int current )
{
  const double leastSeen = *std::min_element( costs.seen.begin(), costs.seen.end() );
  int best = -1;   // the candidate of the least all-bands cost, the first of equal ones
  for( int k = 0; k < (int) costs.seen.size(); k++ )
  {
    const bool candidate = costs.seen[ k ] <= leastSeen + LOST_GRAIN_MARGIN * costs.seenOfNone;
    if( candidate && ( best < 0 || costs.allBands[ k ] < costs.allBands[ best ] - 1e-12 ) )
    {
      best = k;
    }
  }
  if( current < 0 )
  {
    return best;
  }
  const bool seenAlike     = costs.seen[ current ] <= leastSeen + LOST_GRAIN_KEEP_MARGIN * costs.seenOfNone;
  const bool clearlyBetter = costs.allBands[ best ] < costs.allBands[ current ] - LOST_GRAIN_MARGIN * costs.allBandsOfNone;
  return seenAlike && !clearlyBetter ? current : best;
}

// One pair of cut-offs for all intensity intervals of the component, whatever the analyzer's: those are the source's
// grain's, which can be finer than the grain the coding lost, and they change with every analysis and from interval to
// interval. The pair is chosen from the set's pool by the tiles-weighted sums of the intervals' fits at every pair
// (FGAnalyzer::lostGrainFit, bestLostGrainCutoffs); so that the synthesized grain does not pulse, it moves at most 1 per
// cut-off from the pair of the last fit (state). The component's first fit sets the pair freely (until then the
// analyzer's cut-offs stay), and a fit with nothing to fit keeps it.
// Then per interval the scaling factor fitted at the pair, never more grain power than FGAnalyzer::LOST_GRAIN_CAP_POWER
// times the analyzer's, divided by the share of the interval's tile grain that is not known
// (FGAnalyzer::lostGrainCapScale); an interval needs MIN_POOLED_TILES pooled tiles to be fitted. At the cut-offs of its
// last value (state; of the interval that overlaps it most) the scaling factor rises at most max(1, s0 / 8) per 8 of
// the numPics pictures the fit is for (s0 the analyzer's scaling factor: the analyzer's level within 64 pictures from
// 0); a lower fit is taken at once (a limit on the way down held the grain above the fit for many pictures, see
// xFitLostGrainAr), and so is a fit at other cut-offs (the last value moved to them at equal power in a 16x16 block is
// not the same grain to the eye). With no last value the fit is free, but above the analyzer's grain only from
// MIN_FREE_FIT_TILES pooled tiles. An interval without a fit keeps its last grain power, and one that never had a fit
// follows its neighbours (scaleUnfittedLikeNeighbours).
void FGLostGrainFit::xFitLostGrain( int c, int bitDepth, bool chroma420, int log2ScaleFactor, int numPics,
                                    const std::vector<FGAnalyzer::LostGrainPower>& power,
                                    const std::vector<FGAnalyzer::LostGrainBands>& bands, LostGrainState& state,
                                    SeiFgc::CompModel& cm ) const
{
  // static: the lambdas below read them without a capture (MSVC C3493). The cut-offs' range, which
  // FGAnalyzer::lostGrainShape clips to as well (2 .. 14).
  static constexpr int MIN_CUTOFF  = 2;
  static constexpr int MAX_CUTOFF  = 14;
  static constexpr int NUM_CUTOFFS = MAX_CUTOFF - MIN_CUTOFF + 1;
  static constexpr int NUM_PAIRS   = NUM_CUTOFFS * NUM_CUTOFFS;
  auto cutoff = []( int x ) { return Clip3( MIN_CUTOFF, MAX_CUTOFF, x ); };
  auto pairOf = []( int h, int w ) { return ( h - MIN_CUTOFF ) * NUM_CUTOFFS + w - MIN_CUTOFF; };
  const int n = cm.numIntensityIntervals;
  std::vector<int> s0( n ), h0( n ), w0( n );   // the analyzer's values
  for( int i = 0; i < n; i++ )
  {
    const std::vector<int>& v = cm.intensityValues[ i ].compModelValue;
    s0[ i ] = v[ 0 ];
    h0[ i ] = v[ 1 ];
    w0[ i ] = v[ 2 ];
  }
  // the scaling factors fitted here can be above the largest one signalled (xFitToLostGrain lowers the SEI's log2 scale
  // factor for them); the values kept for the next fits stay in the analyzer's units
  const int largestScale = FGAnalyzer::lostGrainLargestScale( log2ScaleFactor );

  // Every interval with enough tiles is fitted at every pair ([ interval ][ pair ]), and the costs of a pair are the
  // sums of its fits.
  std::vector<std::vector<FGAnalyzer::LostGrainFit>> fits( n );
  LostGrainCutoffCosts costs( NUM_PAIRS );
  bool anyFit = false;
  for( int i = 0; i < n; i++ )
  {
    if( power[ i ].quarterTiles < 4 * MIN_POOLED_TILES )
    {
      continue;
    }
    const FGAnalyzer::LostGrainTarget target = FGAnalyzer::lostGrainTarget( power[ i ], bands[ i ] );
    fits[ i ].resize( NUM_PAIRS );
    for( int pair = 0; pair < NUM_PAIRS; pair++ )
    {
      const FGAnalyzer::LostGrainShape& shape = m_analyzer->lostGrainShape( chroma420, MIN_CUTOFF + pair / NUM_CUTOFFS, MIN_CUTOFF + pair % NUM_CUTOFFS );
      FGAnalyzer::LostGrainFit& fit = fits[ i ][ pair ];
      fit = FGAnalyzer::lostGrainFit( target, bands[ i ], bitDepth, chroma420, log2ScaleFactor, s0[ i ], h0[ i ], w0[ i ], shape, largestScale );
      costs.seen    [ pair ] += fit.seenCost >= 0 ? fit.seenCost     * power[ i ].quarterTiles : 0.0;
      costs.allBands[ pair ] += fit.seenCost >= 0 ? fit.allBandsCost * power[ i ].quarterTiles : 0.0;
    }
    if( fits[ i ][ 0 ].seenCost >= 0 )   // whether there is anything to fit does not depend on the pair
    {
      anyFit = true;
      costs.seenOfNone     += target.seenCostOfNone     * power[ i ].quarterTiles;
      costs.allBandsOfNone += target.allBandsCostOfNone * power[ i ].quarterTiles;
    }
  }
  const auto last    = state.cutoffs.find( c );
  const bool hasPair = last != state.cutoffs.end();
  int        pairH   = hasPair ? last->second.first  : 0;   // 0: none yet, the analyzer's cut-offs
  int        pairW   = hasPair ? last->second.second : 0;
  if( anyFit )   // a fit with nothing to fit records nothing: the component's first real fit then sets the pair freely
  {
    const int best = bestLostGrainCutoffs( costs, hasPair ? pairOf( pairH, pairW ) : -1 );
    const int bestH = MIN_CUTOFF + best / NUM_CUTOFFS, bestW = MIN_CUTOFF + best % NUM_CUTOFFS;
    pairH = hasPair ? Clip3( pairH - 1, pairH + 1, bestH ) : bestH;
    pairW = hasPair ? Clip3( pairW - 1, pairW + 1, bestW ) : bestW;
    state.cutoffs[ c ] = std::make_pair( pairH, pairW );
  }
  // the most the scaling factor may rise over the numPics pictures of the fit, per s0 / 8 (rounded up, at least 1)
  auto riseLimit = [numPics]( int s ) { return std::max( 1, ( s * numPics + 63 ) / 64 ); };
  std::vector<int>  analyzerScale( n ), scale( n );
  std::vector<char> hasFit( n );
  for( int i = 0; i < n; i++ )
  {
    SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
    const int h = pairH ? pairH : cutoff( h0[ i ] );
    const int w = pairW ? pairW : cutoff( w0[ i ] );
    analyzerScale[ i ] = FGAnalyzer::equalPowerScale( s0[ i ], chroma420, h0[ i ], w0[ i ], h, w );   // the analyzer's power
    const int cap      = FGAnalyzer::lostGrainCapScale( s0[ i ], chroma420, h0[ i ], w0[ i ], h, w, largestScale, power[ i ].unknownGrainShare );
    // the interval's last value moved to the cut-offs at equal power; before its first fit, the analyzer's grain, which is
    // not recorded
    const auto lastFit = mostOverlapping( state.fitted, c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    const bool fitted  = lastFit != state.fitted.end();
    const int  held    = fitted ? FGAnalyzer::equalPowerScale( scaleInUnitsOf( lastFit->second.scale, lastFit->second.log2ScaleFactor, log2ScaleFactor ),
                                                               chroma420, lastFit->second.h, lastFit->second.w, h, w )
                                : analyzerScale[ i ];
    scale[ i ] = held;
    const FGAnalyzer::LostGrainFit* lostFit = fits[ i ].empty() ? nullptr : &fits[ i ][ pairOf( h, w ) ];
    const bool fitsNow = lostFit && lostFit->seenCost >= 0;
    if( fitsNow )
    {
      const int  fit         = lostFit->scale;
      const bool sameCutoffs = fitted && lastFit->second.h == h && lastFit->second.w == w;
      const bool freeFit     = fitted || power[ i ].quarterTiles >= 4 * MIN_FREE_FIT_TILES;
      if( sameCutoffs )
      {
        scale[ i ] = std::min( fit, held + riseLimit( s0[ i ] ) );
      }
      else
      {
        scale[ i ] = freeFit ? fit : std::min( fit, analyzerScale[ i ] );
      }
    }
    scale[ i ]  = std::min( scale[ i ], cap );
    hasFit[ i ] = fitsNow || fitted;
    if( hasFit[ i ] )
    {
      state.fitted[ LostGrainKey( c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound ) ] = { h, w, scale[ i ], log2ScaleFactor };
    }
    iv.compModelValue[ 1 ] = h;
    iv.compModelValue[ 2 ] = w;
  }
  scaleUnfittedLikeNeighbours( analyzerScale, hasFit, scale );
  for( int i = 0; i < n; i++ )
  {
    cm.intensityValues[ i ].compModelValue[ 0 ] = scale[ i ];
  }
}

// The lost-grain fit of the auto-regressive model (--fga 3): the filter stays the analyzer's (one per component), and
// every interval's scaling factor is fitted to the grain the coding lost as the eye sees it (FGAnalyzer::lostGrainFitAr),
// at most FGAnalyzer::LOST_GRAIN_CAP_POWER times the analyzer's grain power. Without it the whole analysed grain was
// synthesized on top of the grain the coding kept. As in xFitLostGrain, an interval needs MIN_POOLED_TILES pooled tiles
// to be fitted, an interval without a fit keeps its last value (the value of the interval that overlaps it most), one
// that never had a fit follows its neighbours, and a first fit goes above the analyzer's only from MIN_FREE_FIT_TILES
// pooled tiles. A fit below the interval's last value (state) is taken at once: a limit on the way down held the grain
// far above what the fit asked for, and it did so for many pictures. On the way up the scaling factor rises at most an
// eighth of its last value per 8 of the numPics pictures of the fit (at least 1, at most s0 / 8 per 8 pictures), so
// that the grain does not pulse; the price is that a value near 0 rises slowly.
void FGLostGrainFit::xFitLostGrainAr( int c, int bitDepth, int log2ScaleFactor, int numPics,
                                      const std::vector<FGAnalyzer::LostGrainPower>& power,
                                      const std::vector<FGAnalyzer::LostGrainBands>& bands, LostGrainState& state,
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
        fitted.second.scale           = (int) std::lround( fitted.second.scale * arGrain.grain.stddevPerScale / newGrain.stddevPerScale );
        fitted.second.log2ScaleFactor = log2ScaleFactor;   // stddevPerScale includes the unit
      }
    }
    arGrain.grain  = newGrain;
    arGrain.filter = filter;
  }
  const FGAnalyzer::ArGrain& grain = arGrain.grain;

  const int n = cm.numIntensityIntervals;
  std::vector<int>  analyzerScale( n ), scale( n );
  std::vector<char> hasFit( n );
  for( int i = 0; i < n; i++ )
  {
    const SeiFgc::CompModelIntensityValues& iv = cm.intensityValues[ i ];
    const int s0 = iv.compModelValue[ 0 ];   // the analyzer's
    const auto last   = mostOverlapping( state.fitted, c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound );
    const bool fitted = last != state.fitted.end();
    analyzerScale[ i ] = s0;
    scale[ i ]         = fitted ? last->second.scale : s0;
    int  fit;
    const bool fits = power[ i ].quarterTiles >= 4 * MIN_POOLED_TILES && FGAnalyzer::lostGrainFitAr( power[ i ], bands[ i ], grain, s0, fit ) >= 0;
    if( fits )
    {
      const int step = std::max( 1, ( std::min( s0, scale[ i ] ) * numPics + 63 ) / 64 );
      if( fitted )
      {
        scale[ i ] = std::min( fit, scale[ i ] + step );
      }
      else   // the first fit is free
      {
        scale[ i ] = power[ i ].quarterTiles >= 4 * MIN_FREE_FIT_TILES ? fit : std::min( fit, s0 );
      }
    }
    scale[ i ]  = std::min( scale[ i ], FGAnalyzer::lostGrainCapScaleAr( s0, power[ i ].unknownGrainShare ) );
    hasFit[ i ] = fits || fitted;
    if( hasFit[ i ] )
    {
      state.fitted[ LostGrainKey( c, iv.intensityIntervalLowerBound, iv.intensityIntervalUpperBound ) ] = { 0, 0, scale[ i ], log2ScaleFactor };
    }
  }
  scaleUnfittedLikeNeighbours( analyzerScale, hasFit, scale );
  for( int i = 0; i < n; i++ )
  {
    cm.intensityValues[ i ].compModelValue[ 0 ] = scale[ i ];
  }
}

} // namespace vvenc

//! \}

