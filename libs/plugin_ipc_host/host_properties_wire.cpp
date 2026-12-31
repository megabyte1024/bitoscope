/*
 * SPDX-License-Identifier: MIT
 */

#include "host_properties_wire.h"

#include <format>
#include <string>
#include <utility>

#include "ipc_capnp_values.h"

namespace bitoscope::ipc::props::detail {

namespace {

namespace w = bitoscope::ipc::wire::props;
using ipc::detail::asText;

Bound read(w::Bound::Reader in) {
  switch (in.which()) {
    case w::Bound::NONE:
      return Unbounded{};
    case w::Bound::VALUE:
      return in.getValue();
  }
  return UnknownMember{static_cast<uint16_t>(in.which())};
}

std::optional<DecodeError> read(w::EnumerationSpec::Reader in, const std::string& id, EnumerationSpec& out) {
  unsigned index = 0;
  for (w::EnumItem::Reader item : in.getItems()) {
    switch (item.which()) {
      case w::EnumItem::NONE:
        return missingField(std::format("{}'s enumeration item {} holds nothing", describedId(id), index));
      case w::EnumItem::NAME:
        out.items.emplace_back(ipc::detail::toString(item.getName()));
        break;
      case w::EnumItem::NUMBER:
        out.items.emplace_back(item.getNumber());
        break;
      default:
        out.items.emplace_back(UnknownMember{static_cast<uint16_t>(item.which())});
        break;
    }
    ++index;
  }
  out.digits = in.getDigits();
  out.defaultIndex = in.getDefaultIndex();
  return std::nullopt;
}

std::optional<DecodeError> read(w::Property::Reader in, Property& out) {
  out.id = ipc::detail::toString(in.getId());
  out.name = ipc::detail::toString(in.getName());
  out.help = ipc::detail::toString(in.getHelp());
  out.changeableDuringCapture = in.getChangeableDuringCapture();
  out.unit = static_cast<Unit>(static_cast<uint16_t>(in.getUnit()));
  auto type = in.getType();
  switch (type.which()) {
    case w::Property::Type::NONE:
      return missingField(std::format("{} has no type (its union is `none`)", describedId(out.id)));
    case w::Property::Type::INTEGER: {
      auto spec = type.getInteger();
      out.type = IntegerSpec{read(spec.getMin()), read(spec.getMax()), spec.getDefaultValue()};
      return std::nullopt;
    }
    case w::Property::Type::DECIMAL: {
      auto spec = type.getDecimal();
      out.type = DecimalSpec{spec.getDigits(), read(spec.getMin()), read(spec.getMax()), spec.getDefaultValue()};
      return std::nullopt;
    }
    case w::Property::Type::BOOLEAN: {
      auto spec = type.getBoolean();
      out.type = BooleanSpec{spec.getDefaultValue(), static_cast<BooleanStyle>(static_cast<uint16_t>(spec.getStyle()))};
      return std::nullopt;
    }
    case w::Property::Type::ENUMERATION: {
      EnumerationSpec spec;
      if (auto error = read(type.getEnumeration(), out.id, spec)) return error;
      out.type = std::move(spec);
      return std::nullopt;
    }
  }
  out.type = UnknownMember{static_cast<uint16_t>(type.which())};
  return std::nullopt;
}

}

void build(w::SetProperties::Builder out, const SetProperties& in) {
  if (!in.facet.empty()) out.setFacet(asText(in.facet));
  if (in.values.empty()) return;
  auto values = out.initValues(static_cast<unsigned>(in.values.size()));
  for (unsigned i = 0; i < values.size(); ++i) {
    const PropertyValue& value = in.values[i];
    if (!value.id.empty()) values[i].setId(asText(value.id));
    if (const auto* integer = std::get_if<int64_t>(&value.value)) {
      values[i].setInteger(*integer);
    } else if (const auto* boolean = std::get_if<bool>(&value.value)) {
      values[i].setBoolean(*boolean);
    } else if (const auto* index = std::get_if<EnumIndex>(&value.value)) {
      values[i].setEnumIndex(index->index);
    }
  }
}

std::optional<DecodeError> read(capnp::List<w::PropertyNode>::Reader in, std::vector<PropertyNode>& out) {
  out.reserve(in.size());
  for (w::PropertyNode::Reader node : in) {
    switch (node.which()) {
      case w::PropertyNode::NONE:
        return missingField("property node holds nothing (its union is `none`)");
      case w::PropertyNode::GROUP: {
        auto group = node.getGroup();
        PropertyGroup value{ipc::detail::toString(group.getName()), {}};
        if (auto error = read(group.getNodes(), value.nodes)) return error;
        out.push_back(PropertyNode{std::move(value)});
        break;
      }
      case w::PropertyNode::PROPERTY: {
        Property value;
        if (auto error = read(node.getProperty(), value)) return error;
        out.push_back(PropertyNode{std::move(value)});
        break;
      }
      default:
        out.push_back(PropertyNode{UnknownMember{static_cast<uint16_t>(node.which())}});
        break;
    }
  }
  return std::nullopt;
}

}
