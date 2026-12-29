/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <mutex>

namespace bitoscope::hdf5 {

std::recursive_mutex& libraryMutex();

}
