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
/** \file     SEIFilmGrainFit.h
    \brief    film grain SEI messages of the film grain analysis, fitted to the grain the coding lost (header)
*/

#pragma once

#include "EncCfg.h"
#include "SEIFilmGrainAnalyzer.h"
#include "CommonLib/SEI.h"

#include <limits>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <vector>

//! \ingroup EncoderLib
//! \{

namespace vvenc {

class GOPCfg;
class Slice;
struct Picture;

// ====================================================================================================================

// The grain the coding of a picture lost (FGLostGrainFit::measure), from the picture's end to its SEI: per component,
// FGAnalyzer::lostGrainSpectra (with the grain of its tiles that stand still), in ascending mean8.
struct LostGrainMeasure
{
  std::vector<LostGrainSpectrum> spectra[ MAX_NUM_COMP ];
};

// film grain parameters estimated by the film grain analysis, as signalled in the FGC SEI
struct FilmGrainParam {
  int               log2ScaleFactor = 0;
  SeiFgc::CompModel compModel[ MAX_NUM_COMP ];
  // With the lost-grain fit (--fga 2 and 3, FilmGrainSei::xLostGrainSei): the shot the set belongs to (the start of its
  // first set) and the set's SEI fitted to the grain the coding lost, fitted once (FilmGrainSei::xFreezeLostGrainFit).
  int               shotStartPoc = std::numeric_limits<int>::min();
  bool              fitFrozen    = false;
  SeiFgc            fit;

  FilmGrainParam() = default;
  // The parameters of the analysis, with the grain strength set to strength percent of the analysed grain.
  FilmGrainParam( const FGAnalyzer& fgAnalyzer, double strength )
  {
    fgAnalyzer.getSignalledParameters( strength, log2ScaleFactor, compModel );
    for( auto& cm : compModel )
    {
      // only the signalled intervals and model values, as the SEI writer expects
      cm.intensityValues.resize( cm.numIntensityIntervals );
      for( auto& iv : cm.intensityValues )
      {
        iv.compModelValue.resize( cm.numModelValues );
      }
    }
  }
};

// ====================================================================================================================
// The film grain SEI fitted to the grain the coding lost (--fga 2 and 3): what the grain is. The pictures' measures, the
// pool of the latest written picture per temporal layer, the limits that keep the grain from pulsing, and the fit.
class FGLostGrainFit
{
public:
  // whether the lost-grain fit is used: the one test for it
  static bool isUsed( const VVEncCfg& cfg, bool finalPass, bool preAnalysis );

  void init      ( const VVEncCfg& cfg, const GOPCfg& gopCfg, const FGAnalyzer& analyzer );
  void measure   ( Picture& pic ) const;
  void keep      ( Picture& pic, const Slice& slice, int shotStartPoc );
  void fitSet    ( int shotStartPoc, int firstPoc, bool limitsNext, ChromaFormat chromaFormat, SeiFgc& sei );
  void fitAlone  ( int shotStartPoc, ChromaFormat chromaFormat, SeiFgc& sei );
  bool intraOnly ( int shotStartPoc ) const;
  // whether the last fit that limits the next is of the shot shotStartPoc
  bool limitsShot( int shotStartPoc ) const { return m_lostGrainState.shotStartPoc == shotStartPoc; }

private:
  const VVEncCfg*           m_encCfg   = nullptr;
  const FGAnalyzer*         m_analyzer = nullptr;   ///< the lost grain's spectra and the synthesized grain's shapes
  // Per temporal layer, the spectra of its latest written picture (FGAnalyzer::lostGrainSpectra) with the shot of its
  // parameter set, and the layer's pictures per GOP, its weight in the pool of a fit.
  struct LostGrainPicture
  {
    int                            shotStartPoc = std::numeric_limits<int>::min();
    bool                           intra        = false;
    std::vector<LostGrainSpectrum> spectra[ MAX_NUM_COMP ];
  };
  std::vector<LostGrainPicture> m_lostGrainLatest;
  std::vector<int>              m_lostGrainLayerWeight;
  // Per component, the grain the tiles held per 8-bit tile mean (FGAnalyzer::rememberTileGrain) in the pictures that
  // left the pool (keep), in coding order and across shots: the film's grain where a fit's pool has too few tiles that
  // stand still (FGAnalyzer::tileGrain).
  std::vector<LostGrainSpectrum> m_tileGrain[ MAX_NUM_COMP ];
  // How the bands count in the fit (FGAnalyzer::lostGrainBands), at the display luminance of the interval: for luma per
  // 8-bit level of the interval's middle, for chroma one set (its intervals are of hue: mid grey stands in).
  std::vector<FGAnalyzer::LostGrainBands> m_lumaBands;
  FGAnalyzer::LostGrainBands              m_chromaBands;
  // What a fit is limited by, so that the synthesized grain does not pulse: the shot of the last fit that limits the next
  // (at first the first shot, which starts at min) and the first picture of its parameter set (the next fit's rise limit
  // counts the pictures since), per component and intensity interval its cut-offs and scaling factor (with its unit), per component its
  // pair of cut-offs, and with the auto-regressive model (--fga 3) the grain of the filter last fitted
  // (FGAnalyzer::arGrain is computed once per filter).
  struct LostGrainFitted
  {
    int h, w, scale;
    int log2ScaleFactor;   ///< the unit of scale: the log2 scale factor of the analysis it was fitted at
  };
  using LostGrainKey = std::tuple<int, int, int>;   ///< component, interval lower and upper bound
  struct ArGrainOfFilter
  {
    std::vector<int>    filter;   ///< log2 scale factor, then the model values after the scaling factor
    FGAnalyzer::ArGrain grain;
  };
  struct LostGrainState
  {
    int                                     shotStartPoc = std::numeric_limits<int>::min();
    int                                     setFirstPoc  = std::numeric_limits<int>::min();
    std::map<LostGrainKey, LostGrainFitted> fitted;
    std::map<int, std::pair<int, int>>      cutoffs;   ///< component -> (h, w)
    ArGrainOfFilter                         arGrain[ MAX_NUM_COMP ];
  };
  LostGrainState            m_lostGrainState;

  void xFitToLostGrain               ( int shotStartPoc, ChromaFormat chromaFormat, int numPics, LostGrainState& state,
                                       SeiFgc& sei ) const;
  static void xFitLostGrainAr        ( int c, int bitDepth, int log2ScaleFactor, int numPics,
                                       const std::vector<FGAnalyzer::LostGrainPower>& power,
                                       const std::vector<FGAnalyzer::LostGrainBands>& bands, LostGrainState& state,
                                       SeiFgc::CompModel& cm );
  void xFitLostGrain                 ( int c, int bitDepth, bool chroma420, int log2ScaleFactor, int numPics,
                                       const std::vector<FGAnalyzer::LostGrainPower>& power,
                                       const std::vector<FGAnalyzer::LostGrainBands>& bands, LostGrainState& state,
                                       SeiFgc::CompModel& cm ) const;
};

// ====================================================================================================================
// The film grain SEI messages (--fga): when a message is written. The parameter sets of the analyses, the messages
// written, the rules of the specification and, with the lost-grain fit (FGLostGrainFit), when a set's message is fitted
// and which access units wait for it.
class FilmGrainSei
{
public:
  // baseSei: the configuration's message (SEIEncoder::initSeiFgc); fitsLostGrain: FGLostGrainFit::isUsed; analyses: the
  // encoder analyses the film grain (the final pass, not the pre-analysis)
  void init         ( const VVEncCfg& cfg, const GOPCfg& gopCfg, const FGAnalyzer& analyzer, const SeiFgc& baseSei,
                      bool fitsLostGrain, bool analyses );
  void measure      ( Picture& pic ) const;
  void addParameters( const FilmGrainParam& analysed, int analysisStartPoc, bool newShot );
  bool accessUnit   ( Picture& pic, const Slice& slice, SeiFgc& sei );

private:
  const VVEncCfg*           m_encCfg        = nullptr;
  SeiFgc                    m_baseSei;                   ///< the configuration's message, which every message starts from
  bool                      m_fitsLostGrain = false;
  bool                      m_analyses      = false;
  FGLostGrainFit            m_fit;
  // The film grain parameter sets by the POC from which they apply in output order: an analysis applies from the
  // picture after the previously analysed one, or from a scene cut between them, but never before the picture after
  // the last written one. A set is kept while a picture not written yet may need it (addParameters).
  std::map<int, FilmGrainParam> m_fgcByStartPoc;
  // The lowest POC whose access unit is not written yet, and the written POCs above it; in the pass that analyses.
  int                       m_fgcFirstUnwrittenPoc = 0;
  std::set<int>             m_fgcWrittenAfterUnwritten;
  bool                      m_fgcCompSignalled[ MAX_NUM_COMP ] = { false, false, false };   ///< components present in a parameter set so far
  // The latest access units written in the current coded layer video sequence (more than two GOPs), with the film
  // grain characteristics in effect for each, and whether a RASL picture carried a film grain SEI since the last other
  // picture; to decide where the SEI is needed.
  static constexpr size_t   FGC_SEI_HISTORY = 160;
  std::map<int, SeiFgc>     m_fgcWritten;
  bool                      m_fgcRaslSeiPending = false;
  // Access units written before the first picture of their parameter set in output order, whose film grain
  // characteristics are those of the set's lost-grain fit, not fitted yet (xLostGrainSei): their m_fgcWritten entries
  // are filled when it is.
  std::set<int>             m_fgcDeferred;

  const FilmGrainParam& xFilmGrainParametersAt( int poc ) const;
  FilmGrainParam& xFilmGrainParametersAt( int poc );
  SeiFgc xFilmGrainSei                ( const FilmGrainParam& param, ChromaFormat chromaFormat ) const;
  bool xFilmGrainSeiNeeded           ( const Slice& slice, SeiFgc& sei, ChromaFormat chromaFormat );
  void xMarkFilmGrainPocWritten      ( int poc );
  bool xLostGrainSei                 ( int poc, bool required, ChromaFormat chromaFormat, SeiFgc& sei );
  void xFreezeLostGrainFit           ( int poc, ChromaFormat chromaFormat );
};

} // namespace vvenc

//! \}

