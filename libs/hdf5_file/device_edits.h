/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <hdf5.h>

#include "edits_in_file.h"

namespace bitoscope::hdf5 {

capture::EditsInFile editsOf(hid_t device);

}
