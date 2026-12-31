/*
 * SPDX-License-Identifier: MIT
 */

#include "declared_decoder.h"

#include <utility>
#include <variant>

namespace bitoscope::decode {

namespace dec = ipc::decoder;

namespace {

std::optional<int64_t> limitOf(const dec::Limit& limit) {
  if (const auto* value = std::get_if<int64_t>(&limit)) return *value;
  return std::nullopt;
}

ValueFormat valueFormatOf(const dec::ValueFormat& in) {
  ValueFormat out;
  if (const auto* hex = std::get_if<dec::HexValue>(&in)) {
    out.kind = ValueFormatKind::Hex;
    out.hex_min_digits = hex->digits;
    out.hex_digits_option = hex->digitsOption;
  } else if (std::holds_alternative<dec::Address7Value>(in)) {
    out.kind = ValueFormatKind::Address7;
  } else if (std::holds_alternative<dec::NOfMValue>(in)) {
    out.kind = ValueFormatKind::NOfM;
  } else if (std::holds_alternative<dec::DecimalValue>(in)) {
    out.kind = ValueFormatKind::Decimal;
  } else if (std::holds_alternative<dec::NOfMBytesValue>(in)) {
    out.kind = ValueFormatKind::NOfMBytes;
  } else if (const auto* bytes = std::get_if<dec::BytesValue>(&in)) {
    out.kind = ValueFormatKind::Bytes;
    out.bytes_are_text = bytes->text;
  }
  return out;
}

}

std::optional<StreamType> streamTypeOf(dec::StreamType type) {
  switch (type) {
    case dec::StreamType::words:
      return StreamType::Words;
    case dec::StreamType::spiTransfers:
      return StreamType::SpiTransfers;
    case dec::StreamType::packets:
      return StreamType::Packets;
    default:
      return std::nullopt;
  }
}

DeclaredDecoder::DeclaredDecoder(dec::DecoderInfo info) : info_(std::move(info)) {}

std::string DeclaredDecoder::name() const { return info_.name; }

std::string DeclaredDecoder::display() const { return info_.display; }

std::vector<ChannelSpec> DeclaredDecoder::channels() const {
  std::vector<ChannelSpec> out;
  for (const dec::ChannelSpec& c : info_.channels) out.push_back({c.name, c.description, c.required, c.display});
  return out;
}

std::vector<OptionSpec> DeclaredDecoder::options() const {
  std::vector<OptionSpec> out;
  for (const dec::OptionSpec& o : info_.options) {
    std::vector<AllowedValue> allowed;
    for (const dec::AllowedValue& v : o.allowedValues) allowed.push_back({v.value, v.display});
    out.push_back({o.name, o.description,
                   o.type == dec::OptionType::integer ? OptionType::Integer : OptionType::String,
                   o.defaultValue, std::move(allowed), limitOf(o.min), limitOf(o.max), o.unsupportedValues, o.display});
  }
  return out;
}

std::vector<std::string> DeclaredDecoder::unsupportedOptions() const { return info_.unsupportedOptions; }

std::vector<std::string> DeclaredDecoder::protocols() const { return info_.protocols; }

bool DeclaredDecoder::allowsSharedChannels() const { return info_.allowsSharedChannels; }

std::vector<AnnotationClass> DeclaredDecoder::annotationClasses() const {
  std::vector<AnnotationClass> out;
  for (const dec::AnnotationClass& k : info_.annotationClasses) {
    out.push_back({k.id, k.name, valueFormatOf(k.format), static_cast<AnnotationRole>(k.role), k.rows});
  }
  return out;
}

std::vector<AnnotationRow> DeclaredDecoder::rows() const {
  std::vector<AnnotationRow> out;
  for (const dec::Row& r : info_.rows) out.push_back({r.id, r.name, r.requiresChannel, r.toldLate});
  return out;
}

std::vector<RowSource> DeclaredDecoder::rowSources() const {
  std::vector<RowSource> out;
  for (const dec::RowSource& s : info_.rowSources) {
    RowSource r{s.row, s.cls, s.source.row, s.source.classes, s.enableOption, RowSource::Unknown{}};
    if (std::holds_alternative<dec::WordListRule>(s.rule)) {
      r.rule = RowSource::WordList{};
    } else if (const auto* grid = std::get_if<dec::BitGridRule>(&s.rule)) {
      r.rule = RowSource::BitGrid{grid->rateOption, grid->offsetBits, grid->countOption, grid->orderOption};
    } else if (const auto* edges = std::get_if<dec::ClockEdgesRule>(&s.rule)) {
      r.rule = RowSource::ClockEdges{edges->clockChannel, edges->dataChannel, edges->countOption, edges->count};
    }
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<OutputSpec> DeclaredDecoder::outputs() const {
  std::vector<OutputSpec> out;
  for (const dec::OutputSpec& o : info_.outputs) {
    const auto type = streamTypeOf(o.type);
    if (!type) continue;
    OutputSpec spec{o.name, o.description, *type, o.width, o.widthOption, o.requiresChannel, o.display};
    if (!o.carries.empty()) spec.carries = o.carries;
    if (!o.carriesInput.empty()) spec.carries_input = o.carriesInput;
    out.push_back(std::move(spec));
  }
  return out;
}

std::vector<InputSpec> DeclaredDecoder::inputs() const {
  std::vector<InputSpec> out;
  for (const dec::InputSpec& i : info_.inputs) {
    const auto type = streamTypeOf(i.type);
    if (!type) continue;
    out.push_back({i.name, i.description, *type, i.width, i.required, i.display});
  }
  return out;
}

}
