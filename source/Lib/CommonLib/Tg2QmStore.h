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
/** \file     Tg2QmStore.h
    \brief    the quantizer tables of the scaling lists of the tune-grain-v2 DEV probe VVENC_TG2_QM
*/

#pragma once

#include "DepQuant.h"
#include "Tg2Probes.h"

#include <map>
#include <memory>
#include <mutex>

namespace vvenc {

// The quantizer tables (scales, inverse scales, RDOQ error scales) of every set of scaling lists the stream uses: about
// 12 MB per combination of matrix levels, built by the first picture that needs it. The pictures of an encoder run in
// several threads and take their tables when their coding starts, so the look-up is locked; the tables do not change
// once built.
class Tg2QmStore
{
public:
  // the scaling lists of these matrix levels, and the quantizer that owns their tables (for Quant::adoptScalingListsOf)
  struct Tables
  {
    Tg2ScalingLists           lists;
    std::unique_ptr<DepQuant> owner;
  };
  const Tables& tablesOf( const Tg2QmLevels& levels, const int maxLog2TrDynamicRange[MAX_NUM_CH], const BitDepths& bitDepths );

private:
  std::mutex            m_mutex;
  std::map<int, Tables> m_tablesOfLevels;   // by Tg2QmLevels::key
};

} // namespace vvenc
