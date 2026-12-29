/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace bitoscope::gui_events {

class UnfinishedWrite {
 public:
  UnfinishedWrite();
  ~UnfinishedWrite();
  UnfinishedWrite(const UnfinishedWrite&) = delete;
  UnfinishedWrite& operator=(const UnfinishedWrite&) = delete;
};

bool anyWriteIsUnfinished();

}
