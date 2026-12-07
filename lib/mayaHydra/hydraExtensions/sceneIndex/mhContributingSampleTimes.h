//
// Copyright 2026 Autodesk
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//

#ifndef MAYAHYDRA_CONTRIBUTING_SAMPLE_TIMES_H
#define MAYAHYDRA_CONTRIBUTING_SAMPLE_TIMES_H

#include <mayaHydraLib/mayaHydra.h> 

#include <pxr/imaging/hd/dataSource.h>

#include <cstddef>
#include <vector>

namespace MAYAHYDRA_NS_DEF {

/// The sample times that contribute to [startTime, endTime], for
/// HdSampledDataSource::GetContributingSampleTimesForInterval().
/// Render delegates can ask for different sample times per camera.
/// ex: motion samples [-1, 0, 1]:
///
///   | Camera   | Shutter       | Contributing times |
///   |----------|---------------|--------------------|
///   | camera 1 | [-1, 0]       | -1, 0              |
///   | camera 2 | [0, 1]        | 0, 1               |
///   | camera 3 | [-0.5, 0.5]   | -1, 0, 1           |
///
/// The samples inside the shutter, plus the closest one on each side of it
/// (camera 3), so the value can be interpolated.
template <typename GetTime>
bool MhContributingSampleTimes(
    size_t                                             count,
    GetTime                                            getTime,
    PXR_NS::HdSampledDataSource::Time                  startTime,
    PXR_NS::HdSampledDataSource::Time                  endTime,
    std::vector<PXR_NS::HdSampledDataSource::Time>*    outSampleTimes)
{
    if (count < 2) {
        return false;
    }

    // First contributing sample: the last one at or before startTime, else the first one.
    size_t first = 0;
    for (size_t i = 0; i < count && getTime(i) <= startTime; ++i) {
        first = i;
    }
    // Last contributing sample: the first one at or after endTime, else the last one.
    size_t last = count - 1;
    for (size_t i = count; i-- > first && getTime(i) >= endTime;) {
        last = i;
    }
    if (last <= first) {
        return false;
    }

    if (outSampleTimes) {
        outSampleTimes->clear();
        outSampleTimes->reserve(last - first + 1);
        for (size_t i = first; i <= last; ++i) {
            outSampleTimes->push_back(getTime(i));
        }
    }
    return true;
}

} // namespace MAYAHYDRA_NS_DEF

#endif // MAYAHYDRA_CONTRIBUTING_SAMPLE_TIMES_H
