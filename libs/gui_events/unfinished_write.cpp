/*
 * SPDX-License-Identifier: MIT
 */

#include "unfinished_write.h"

#include <atomic>

namespace bitoscope::gui_events {

namespace {

std::atomic<int> unfinished{0};

}

UnfinishedWrite::UnfinishedWrite() { ++unfinished; }

UnfinishedWrite::~UnfinishedWrite() { --unfinished; }

bool anyWriteIsUnfinished() { return unfinished > 0; }

}
