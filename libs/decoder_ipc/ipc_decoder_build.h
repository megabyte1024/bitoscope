/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>

#include <capnp/message.h>

#include "decoder.capnp.h"

namespace bitoscope::ipc::decoder {

struct Marks {
  uint64_t settled = 0;
  uint64_t told = 0;
};

inline wire::decoder::DecoderEvent::Builder eventRoot(capnp::MessageBuilder& message, uint64_t jobId,
                                                      const Marks& marks) {
  auto root = message.initRoot<wire::decoder::DecoderEvent>();
  root.setJobId(jobId);
  root.setSettled(marks.settled);
  root.setTold(marks.told);
  return root;
}

template <class Annotations, class ValueOf>
void buildAnnotationEvent(capnp::MessageBuilder& message, uint64_t jobId, const Marks& marks,
                          const Annotations& batch, const ValueOf& valueOf) {
  auto out = eventRoot(message, jobId, marks).initAnnotations(static_cast<unsigned>(batch.size()));
  for (unsigned i = 0; i < out.size(); ++i) {
    const auto& a = batch[i];
    auto element = out[i];
    element.setBegin(a.begin);
    element.setEnd(a.end);
    element.setRow(a.row);
    element.setCls(a.cls);
    element.setValue(valueOf(a));
  }
}

template <class Items>
void buildItems(capnp::List<wire::decoder::StreamItem>::Builder out, const Items& items) {
  for (unsigned i = 0; i < out.size(); ++i) {
    const auto& item = items[i];
    auto element = out[i];
    element.setBegin(item.begin);
    element.setEnd(item.end);
    element.setValue(item.value);
    element.setKind(item.kind);
    element.setFlags(item.flags);
  }
}

template <class Items>
void buildItemEvent(capnp::MessageBuilder& message, uint64_t jobId, const Marks& marks, std::string_view output,
                    const Items& items) {
  auto out = eventRoot(message, jobId, marks).initItems();
  if (!output.empty()) {
    auto name = out.initOutput(static_cast<unsigned>(output.size()));
    std::copy(output.begin(), output.end(), name.begin());
  }
  buildItems(out.initItems(static_cast<unsigned>(items.size())), items);
}

}
