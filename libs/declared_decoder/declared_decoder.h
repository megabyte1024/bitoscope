/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "decoder.h"
#include "ipc_decoder.h"

namespace bitoscope::decode {

std::optional<StreamType> streamTypeOf(ipc::decoder::StreamType type);

class DeclaredDecoder : public Decoder {
 public:
  explicit DeclaredDecoder(ipc::decoder::DecoderInfo info);

  std::string name() const override;
  std::string display() const override;
  std::vector<ChannelSpec> channels() const override;
  std::vector<OptionSpec> options() const override;
  std::vector<std::string> unsupportedOptions() const override;
  std::vector<std::string> protocols() const override;
  bool allowsSharedChannels() const override;
  std::vector<AnnotationClass> annotationClasses() const override;
  std::vector<AnnotationRow> rows() const override;
  std::vector<RowSource> rowSources() const override;
  std::vector<OutputSpec> outputs() const override;
  std::vector<InputSpec> inputs() const override;

  const ipc::decoder::DecoderInfo& info() const { return info_; }

 private:
  ipc::decoder::DecoderInfo info_;
};

}
