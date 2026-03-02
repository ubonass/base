/*
 *  Copyright (c) 2018 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

#include "timestamp.h"

#include <string>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"

namespace aegix::base {

std::string ToString(Timestamp value) {
  // Handle special infinity cases
  if (value.IsPlusInfinity()) {
    return "+inf ms";
  }
  
  if (value.IsMinusInfinity()) {
    return "-inf ms";
  }

  // Choose appropriate unit based on the time value
  if (value.us() == 0 || (value.us() % 1000) != 0) {
    // Microseconds: when value is 0 or not divisible by 1000
    return absl::StrCat(value.us(), " us");
  }

  if (value.ms() % 1000 != 0) {
    // Milliseconds: when value is not divisible by 1000
    return absl::StrCat(value.ms(), " ms");
  }

  // Seconds: for all other cases
  return absl::StrCat(value.seconds(), " s");
}

}  // namespace aegix::base
