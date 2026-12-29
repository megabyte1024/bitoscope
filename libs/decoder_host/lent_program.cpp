/*
 * SPDX-License-Identifier: MIT
 */

#include "lent_program.h"

#include <utility>

namespace bitoscope::decoder_host {

LentProgram::LentProgram(DecoderPluginClient& client, DecoderPluginPool::Lease lease, std::stop_token end_program)
    : client_(client), lease_(std::move(lease)), ends_(std::move(end_program), End{&client}) {}

void LentProgram::didNotAnswer() {
  if (lease_) client_.endProgram();
}

}
