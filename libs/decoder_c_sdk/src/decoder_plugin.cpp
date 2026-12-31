/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_plugin.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

#include "declared_decoder.h"
#include "decoder_model.h"
#include "decoder_runtime.h"
#include "frame_output.h"
#include "plugin_model.h"
#include "plugin_version.h"
#include "private_stdio.h"

namespace bitoscope::plugin_c_sdk {

namespace dec = ipc::decoder;

namespace {

std::string text(const char* s) { return s != nullptr ? std::string(s) : std::string(); }

bool missing(const void* array, size_t count) { return count > 0 && array == nullptr; }

std::string inQuotes(const std::string& s) { return std::format("\"{}\"", s); }

std::optional<dec::StreamType> streamTypeOfC(int type) {
  switch (type) {
    case BITOSCOPE_STREAM_WORDS:
      return dec::StreamType::words;
    case BITOSCOPE_STREAM_SPI_TRANSFERS:
      return dec::StreamType::spiTransfers;
    case BITOSCOPE_STREAM_PACKETS:
      return dec::StreamType::packets;
    default:
      return std::nullopt;
  }
}

constexpr uint32_t kMostHexDigits = 16;

constexpr const char* kStreamTypes = "BITOSCOPE_STREAM_WORDS, BITOSCOPE_STREAM_SPI_TRANSFERS or BITOSCOPE_STREAM_PACKETS";

bool outsideLimits(const bitoscope_decoder_option& o, const std::string& value) {
  int64_t number = 0;
  const char* end = value.data() + value.size();
  const auto parsed = std::from_chars(value.data(), end, number);
  if (parsed.ec != std::errc() || parsed.ptr != end) return false;
  return (o.has_min != 0 && number < o.min) || (o.has_max != 0 && number > o.max);
}

}

std::expected<void, std::string> checkPluginVersion(std::string_view version) {
  if (version.empty()) {
    return std::unexpected(std::string(
        "decoder plugin has no version: set it with bitoscope_set_decoder_plugin_version() as X.Y.Z (\"1.0.0\")"));
  }
  if (auto parsed = ipc::parsePluginVersion(version); !parsed) {
    return std::unexpected(std::format("decoder plugin's {}", parsed.error()));
  }
  return {};
}

std::expected<dec::DecoderInfo, std::string> declarationOf(const bitoscope_decoder* decoder, size_t size) {
  if (decoder == nullptr) return std::unexpected(std::string("no decoder"));
  bitoscope_decoder d{};
  std::memcpy(&d, decoder, (std::min)(size, sizeof d));

  dec::DecoderInfo info;
  info.name = text(d.name);
  if (info.name.empty()) return std::unexpected(std::string("decoder needs name (host picks decoder by it)"));
  const std::string where = std::format("decoder {}: ", inQuotes(info.name));
  const auto refuse = [&where](std::string why) { return std::unexpected(where + std::move(why)); };
  if (d.decode == nullptr) return refuse("no decode function");
  info.version = text(d.version);
  if (info.version.empty()) return refuse("no version: decoder declares it as X.Y.Z (\"1.0.0\")");
  if (auto parsed = ipc::parsePluginVersion(info.version); !parsed) return refuse(std::move(parsed.error()));
  info.allowsSharedChannels = d.allows_shared_channels != 0;
  info.display = text(d.display);

  if (d.num_channels == 0 && d.num_inputs == 0) {
    return refuse("no channels or inputs: decoder reads at least one of them");
  }
  if (missing(d.channels, d.num_channels)) return refuse("channels missing");
  for (size_t i = 0; i < d.num_channels; ++i) {
    const bitoscope_decoder_channel& c = d.channels[i];
    dec::ChannelSpec channel{text(c.name), text(c.description), c.optional == 0, text(c.display)};
    if (channel.name.empty()) return refuse("channel needs name (user binds it by name)");
    for (const dec::ChannelSpec& other : info.channels) {
      if (other.name == channel.name) return refuse(std::format("channel {} is declared twice",
                                                                inQuotes(channel.name)));
    }
    info.channels.push_back(std::move(channel));
  }

  if (missing(d.inputs, d.num_inputs)) return refuse("inputs missing");
  for (size_t i = 0; i < d.num_inputs; ++i) {
    const bitoscope_decoder_input& in = d.inputs[i];
    dec::InputSpec input;
    input.name = text(in.name);
    if (input.name.empty()) return refuse("input needs name (user binds it by name)");
    const auto type = streamTypeOfC(in.type);
    if (!type) {
      return refuse(std::format("input {} has stream type {}; it is {}", inQuotes(input.name), in.type, kStreamTypes));
    }
    input.description = text(in.description);
    input.type = *type;
    input.width = in.width;
    input.required = in.optional == 0;
    input.display = text(in.display);
    info.inputs.push_back(std::move(input));
  }

  if (missing(d.outputs, d.num_outputs)) return refuse("outputs missing");
  for (size_t i = 0; i < d.num_outputs; ++i) {
    const bitoscope_decoder_output& o = d.outputs[i];
    dec::OutputSpec output;
    output.name = text(o.name);
    if (output.name.empty()) return refuse("output needs name (user binds it by name)");
    const auto type = streamTypeOfC(o.type);
    if (!type) {
      return refuse(std::format("output {} has stream type {}; it is {}", inQuotes(output.name), o.type, kStreamTypes));
    }
    output.description = text(o.description);
    output.type = *type;
    output.width = o.width;
    output.widthOption = text(o.width_option);
    output.requiresChannel = text(o.requires_channel);
    output.display = text(o.display);
    if (o.carries != nullptr) {
      if (*o.carries == '\0') return refuse(std::format("output {} carries protocol with no name",
                                                        inQuotes(output.name)));
      output.carries = o.carries;
    }
    if (o.carries_input != nullptr) {
      if (*o.carries_input == '\0') {
        return refuse(std::format("output {} passes through input with no name", inQuotes(output.name)));
      }
      output.carriesInput = o.carries_input;
    }
    info.outputs.push_back(std::move(output));
  }

  if (missing(d.options, d.num_options)) return refuse("options missing");
  for (size_t i = 0; i < d.num_options; ++i) {
    const bitoscope_decoder_option& o = d.options[i];
    dec::OptionSpec option;
    option.name = text(o.name);
    if (option.name.empty()) return refuse("option needs name");
    const std::string name = inQuotes(option.name);
    for (const dec::OptionSpec& other : info.options) {
      if (other.name == option.name) return refuse(std::format("option {} is declared twice", name));
    }
    if (o.type != BITOSCOPE_OPTION_STRING && o.type != BITOSCOPE_OPTION_INTEGER) {
      return refuse(std::format("option {} has type {}; it is BITOSCOPE_OPTION_STRING or BITOSCOPE_OPTION_INTEGER",
                                name, o.type));
    }
    option.type = o.type == BITOSCOPE_OPTION_INTEGER ? dec::OptionType::integer : dec::OptionType::string;
    option.description = text(o.description);
    option.display = text(o.display);
    option.defaultValue = text(o.default_value);
    if (missing(o.allowed_values, o.num_allowed_values)) {
      return refuse(std::format("option {}'s allowed values missing", name));
    }
    if (missing(o.unsupported_values, o.num_unsupported_values)) {
      return refuse(std::format("option {}'s unsupported values missing", name));
    }
    for (size_t k = 0; k < o.num_allowed_values; ++k) {
      option.allowedValues.push_back({text(o.allowed_values[k].value), text(o.allowed_values[k].display)});
    }
    for (size_t k = 0; k < o.num_unsupported_values; ++k) {
      option.unsupportedValues.push_back(text(o.unsupported_values[k]));
    }
    if ((o.has_min != 0 || o.has_max != 0) && option.type != dec::OptionType::integer) {
      return refuse(std::format("option {} has limits, but only integer option can have them", name));
    }
    if (o.has_min != 0 && o.has_max != 0 && o.min > o.max) {
      return refuse(std::format("option {}'s minimum {} is above its maximum {}", name, o.min, o.max));
    }
    if (!option.allowedValues.empty() &&
        std::ranges::find(option.allowedValues, option.defaultValue, &dec::AllowedValue::value) ==
            option.allowedValues.end()) {
      return refuse(std::format("option {}'s default {} is not one of its values", name,
                                inQuotes(option.defaultValue)));
    }
    if (outsideLimits(o, option.defaultValue)) {
      return refuse(std::format("option {}'s default {} is outside its limits", name, option.defaultValue));
    }
    if (std::ranges::find(option.unsupportedValues, option.defaultValue) != option.unsupportedValues.end()) {
      return refuse(std::format("option {}'s default {} is one of its unsupported values", name,
                                inQuotes(option.defaultValue)));
    }
    option.min = o.has_min != 0 ? dec::Limit{o.min} : dec::Limit{dec::Unbounded{}};
    option.max = o.has_max != 0 ? dec::Limit{o.max} : dec::Limit{dec::Unbounded{}};
    info.options.push_back(std::move(option));
  }
  const auto findOption = [&info](const std::string& name) -> const dec::OptionSpec* {
    for (const dec::OptionSpec& o : info.options) {
      if (o.name == name) return &o;
    }
    return nullptr;
  };

  if (auto checked = decode::checkDeclaration(decode::DeclaredDecoder(info), decode::MixedDeclarations::Allowed); !checked) {
    return std::unexpected(std::move(checked.error()));
  }

  if (missing(d.unsupported_options, d.num_unsupported_options)) return refuse("unsupported options missing");
  for (size_t i = 0; i < d.num_unsupported_options; ++i) {
    std::string id = text(d.unsupported_options[i]);
    if (id.empty()) return refuse("unsupported option needs name");
    if (findOption(id) != nullptr) return refuse(std::format("unsupported option {} is also declared option",
                                                             inQuotes(id)));
    info.unsupportedOptions.push_back(std::move(id));
  }

  if (missing(d.protocols, d.num_protocols)) return refuse("protocols missing");
  for (size_t i = 0; i < d.num_protocols; ++i) {
    std::string id = text(d.protocols[i]);
    if (id.empty()) return refuse("protocol needs name (it names decoder)");
    for (const std::string& other : info.protocols) {
      if (other == id) return refuse(std::format("protocol {} is declared twice", inQuotes(id)));
    }
    info.protocols.push_back(std::move(id));
  }

  if (d.num_classes == 0) return refuse("no annotation classes: decoder that declares none can emit nothing");
  if (missing(d.classes, d.num_classes)) return refuse("annotation classes missing");
  for (size_t i = 0; i < d.num_classes; ++i) {
    const bitoscope_annotation_class& k = d.classes[i];
    const std::string what = std::format("annotation class {}", k.id);
    for (const dec::AnnotationClass& other : info.annotationClasses) {
      if (other.id == k.id) return refuse(std::format("{} is declared twice", what));
    }
    dec::AnnotationClass cls{k.id, text(k.name), dec::NoValue{}};
    const std::string option = text(k.hex_digits_option);
    switch (k.format) {
      case BITOSCOPE_VALUE_NONE:
        break;
      case BITOSCOPE_VALUE_HEX:
        if (k.hex_digits > kMostHexDigits) {
          return refuse(std::format("{} asks for {} hex digits; value has at most {}", what, k.hex_digits, kMostHexDigits));
        }
        cls.format = dec::HexValue{k.hex_digits, option};
        break;
      case BITOSCOPE_VALUE_ADDRESS7:
        cls.format = dec::Address7Value{};
        break;
      case BITOSCOPE_VALUE_N_OF_M:
        cls.format = dec::NOfMValue{};
        break;
      case BITOSCOPE_VALUE_DECIMAL:
        cls.format = dec::DecimalValue{};
        break;
      case BITOSCOPE_VALUE_N_OF_M_BYTES:
        cls.format = dec::NOfMBytesValue{};
        break;
      case BITOSCOPE_VALUE_BYTES:
        cls.format = dec::BytesValue{};
        break;
      case BITOSCOPE_VALUE_TEXT:
        cls.format = dec::BytesValue{true};
        break;
      default:
        return refuse(std::format("{} has format {}; it is BITOSCOPE_VALUE_NONE, BITOSCOPE_VALUE_HEX, "
                                  "BITOSCOPE_VALUE_ADDRESS7, BITOSCOPE_VALUE_N_OF_M, BITOSCOPE_VALUE_DECIMAL, "
                                  "BITOSCOPE_VALUE_N_OF_M_BYTES, BITOSCOPE_VALUE_BYTES or BITOSCOPE_VALUE_TEXT", what,
                                  k.format));
    }
    if (k.role < BITOSCOPE_ROLE_NONE || k.role > BITOSCOPE_ROLE_INFO) {
      return refuse(std::format("{} has role {}; it is one of BITOSCOPE_ROLE_NONE to BITOSCOPE_ROLE_INFO", what,
                                k.role));
    }
    cls.role = static_cast<dec::AnnotationRole>(k.role);
    if (!option.empty()) {
      if (k.format != BITOSCOPE_VALUE_HEX) {
        return refuse(std::format("{} names hex_digits_option {} but is not BITOSCOPE_VALUE_HEX", what,
                                  inQuotes(option)));
      }
      const dec::OptionSpec* spec = findOption(option);
      if (spec == nullptr) {
        return refuse(std::format("{} takes its hex digits from option {}, which decoder does not declare", what,
                                  inQuotes(option)));
      }
      if (spec->type != dec::OptionType::integer) {
        return refuse(std::format("{} takes its hex digits from option {}, which is not integer option", what,
                                  inQuotes(option)));
      }
    }
    if (missing(k.rows, k.num_rows)) return refuse(std::format("{}: rows missing", what));
    cls.rows.assign(k.rows, k.rows + k.num_rows);
    info.annotationClasses.push_back(std::move(cls));
  }

  if (d.num_rows == 0) return refuse("no rows: every annotation is drawn in row decoder declares");
  if (missing(d.rows, d.num_rows)) return refuse("rows missing");
  for (size_t i = 0; i < d.num_rows; ++i) {
    for (const dec::Row& other : info.rows) {
      if (other.id == d.rows[i].id) return refuse(std::format("row {} is declared twice", d.rows[i].id));
    }
    dec::Row row{d.rows[i].id, text(d.rows[i].name), false, text(d.rows[i].requires_channel)};
    if (!row.requiresChannel.empty() &&
        std::ranges::find(info.channels, row.requiresChannel, &dec::ChannelSpec::name) == info.channels.end()) {
      return refuse(std::format("row {} needs channel \"{}\", which decoder does not declare", row.id,
                                row.requiresChannel));
    }
    info.rows.push_back(std::move(row));
  }

  for (const dec::AnnotationClass& cls : info.annotationClasses) {
    for (auto named = cls.rows.begin(); named != cls.rows.end(); ++named) {
      const std::string what = std::format("annotation class {} names row {}", cls.id, *named);
      if (std::ranges::find(info.rows, *named, &dec::Row::id) == info.rows.end()) {
        return refuse(std::format("{}, which decoder does not declare", what));
      }
      if (std::find(cls.rows.begin(), named, *named) != named) return refuse(std::format("{} twice", what));
    }
  }

  if (missing(d.told_late_rows, d.num_told_late_rows)) return refuse("rows told late missing");
  for (const uint32_t late : std::span(d.told_late_rows, d.num_told_late_rows)) {
    const auto row = std::ranges::find(info.rows, late, &dec::Row::id);
    if (row == info.rows.end()) {
      return refuse(std::format("row {} is told late, but decoder does not declare it", late));
    }
    row->toldLate = true;
  }

  if (missing(d.row_sources, d.num_row_sources)) return refuse("row sources missing");
  for (size_t i = 0; i < d.num_row_sources; ++i) {
    const bitoscope_row_source& s = d.row_sources[i];
    const std::string what = std::format("row source of row {}", s.row);
    if (missing(s.source_classes, s.num_source_classes)) return refuse(std::format("{}: source classes missing", what));
    dec::RowSource source{s.row, s.cls, dec::SourceRef{s.source_row, {}}, text(s.enable_option), dec::NoRowRule{}};
    source.source.classes.assign(s.source_classes, s.source_classes + s.num_source_classes);
    switch (s.rule) {
      case BITOSCOPE_ROW_RULE_WORD_LIST:
        source.rule = dec::WordListRule{};
        break;
      case BITOSCOPE_ROW_RULE_BIT_GRID:
        source.rule = dec::BitGridRule{text(s.grid.rate_option), s.grid.offset_bits, text(s.grid.count_option),
                                       text(s.grid.order_option)};
        break;
      case BITOSCOPE_ROW_RULE_CLOCK_EDGES:
        source.rule = dec::ClockEdgesRule{text(s.edges.clock_channel), text(s.edges.data_channel),
                                          text(s.edges.count_option), s.edges.count};
        break;
      default:
        return refuse(std::format("{} has rule {}; it is BITOSCOPE_ROW_RULE_WORD_LIST, BITOSCOPE_ROW_RULE_BIT_GRID or "
                                  "BITOSCOPE_ROW_RULE_CLOCK_EDGES", what, s.rule));
    }
    info.rowSources.push_back(std::move(source));
  }
  if (auto checked = decode::checkRowSources(decode::DeclaredDecoder(info)); !checked) {
    return std::unexpected(std::move(checked.error()));
  }
  return info;
}

namespace {

struct ListedDecoders {
  std::string pluginVersion;
  bitoscope_devices devices;
};

std::expected<ListedDecoders, std::string> listAsDevice(bitoscope_list_decoders_fn list, void* user) {
  if (list == nullptr) return std::unexpected(std::string("bitoscope_run_decoder_plugin() was given no list function"));
  bitoscope_decoders decoders;
  int result = BITOSCOPE_ERROR;
  try {
    result = list(user, &decoders);
  } catch (...) {
    result = BITOSCOPE_ERROR;
  }
  if (result != BITOSCOPE_OK) {
    return std::unexpected(std::format("plugin could not list its decoders (its list function returned {})", result));
  }
  if (auto checked = checkPluginVersion(decoders.pluginVersion); !checked) return std::unexpected(checked.error());
  dec::DecoderFacetInfo info;
  for (const DecoderRegistration& d : decoders.decoders) info.decoders.push_back(d.info);
  info.pluginVersion = decoders.pluginVersion;
  info.runsScripts = decoders.runsScripts;
  auto encoded = dec::encodeInfo(info);
  if (!encoded) {
    return std::unexpected(std::format("decoders' description could not be encoded: {}", encoded.error()));
  }
  auto device = std::make_unique<bitoscope_device>();
  device->id = kDecoderDeviceId;
  device->name = kDecoderDeviceName;
  auto facet = std::make_shared<const DecoderFacetRegistration>(DecoderFacetRegistration{std::move(decoders.decoders)});
  device->facets.push_back(FacetRegistration{
      std::string(dec::kFacetName), kDecoderFacetMajor, kDecoderFacetMinor, 0, {}, std::move(*encoded),
      [facet](const std::vector<ipc::props::PropertyValue>&) {
        return std::unique_ptr<FacetHandler>(std::make_unique<DecoderRuntime>(*facet));
      }});
  ListedDecoders listed{info.pluginVersion, {}};
  listed.devices.devices.push_back(std::move(device));
  return listed;
}

int sendList(FrameOutput& output, const std::expected<ListedDecoders, std::string>& listed) {
  if (!listed) {
    logLine(ipc::LogLevel::error, listed.error());
    return kExitFailed;
  }
  ipc::DeviceList list;
  list.devices = describeDevices(listed->devices);
  list.pluginVersion = listed->pluginVersion;
  if (auto sent = output.send(ipc::PluginMessage{0, std::move(list)}); !sent) {
    logLine(ipc::LogLevel::error, std::format("list of decoders could not be written: {}", sent.error().message));
    return kExitFailed;
  }
  return kExitOk;
}

int serve(ipc::ByteSource& in, FrameOutput& output, const std::expected<ListedDecoders, std::string>& listed,
          const std::string& deviceId) {
  ServedDevice served;
  SessionOptions options;
  if (!listed) {
    served.refusal = listed.error();
  } else if (deviceId != kDecoderDeviceId) {
    served.refusal = std::format("no device with id \"{}\": decoder plugin serves \"{}\"", deviceId, kDecoderDeviceId);
  } else {
    served.device = listed->devices.devices.front().get();
    options.pluginVersion = listed->pluginVersion;
  }
  if (!served.refusal.empty()) logLine(ipc::LogLevel::error, served.refusal);
  return serveDevice(in, output, served, options);
}

}

int runDecoderPlugin(std::span<const std::string> args, ipc::ByteSource& in, ipc::ByteSink& out,
                     bitoscope_list_decoders_fn listDecoders, void* user) {
  const auto mode = parseRunMode(args);
  if (!mode) {
    printUsage();
    return kExitUsage;
  }
  if (mode->kind == RunMode::Kind::interface) return answerInterface(out, InterfaceKind::none);
  FrameOutput output(out);
  const ActiveOutput active(output);
  if (!active.held()) {
    logLine(ipc::LogLevel::error,
            "another plugin SDK session is already active in this process (one SDK loop per process)");
    return kExitFailed;
  }
  if (mode->kind == RunMode::Kind::watch) {
    logLine(ipc::LogLevel::error, "decoder plugin has no devices to watch");
    return kExitFailed;
  }
  const auto listed = listAsDevice(listDecoders, user);
  return mode->kind == RunMode::Kind::list ? sendList(output, listed) : serve(in, output, listed, mode->deviceId);
}

}

namespace sdk = bitoscope::plugin_c_sdk;

extern "C" {

int bitoscope_run_decoder_plugin(int argc, char** argv, bitoscope_list_decoders_fn list_decoders, void* user) {
  try {
    std::vector<std::string> args;
    for (int i = 1; argv != nullptr && i < argc; ++i) args.emplace_back(argv[i] != nullptr ? argv[i] : "");
    auto stdio = sdk::takeStdio(2);
    if (!stdio) {
      std::fprintf(stderr, "bitoscope plugin: cannot take stdin and stdout for host: %s\n", stdio.error().c_str());
      return sdk::kExitFailed;
    }
    return sdk::runDecoderPlugin(args, *stdio->in, *stdio->out, list_decoders, user);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "bitoscope plugin: %s\n", e.what());
    return sdk::kExitFailed;
  } catch (...) {
    return sdk::kExitFailed;
  }
}

int bitoscope_add_decoder_sized(bitoscope_decoders* decoders, const bitoscope_decoder* decoder, size_t decoder_size) {
  try {
    if (decoders == nullptr || decoder == nullptr) return BITOSCOPE_ERROR;
    const auto refuse = [decoders](std::string why) {
      std::string line = std::format("bitoscope_add_decoder: {}", std::move(why));
      sdk::logLine(bitoscope::ipc::LogLevel::error, line);
      decoders->refusals.push_back(std::move(line));
      return BITOSCOPE_ERROR;
    };
    auto info = sdk::declarationOf(decoder, decoder_size);
    if (!info) return refuse(std::move(info.error()));
    for (const sdk::DecoderRegistration& d : decoders->decoders) {
      if (d.info.name == info->name) return refuse(std::format("decoder \"{}\" is declared already", info->name));
    }
    bitoscope_decoder d{};
    std::memcpy(&d, decoder, (std::min)(decoder_size, sizeof d));
    decoders->decoders.push_back(sdk::DecoderRegistration{std::move(*info), d.decode, d.check, d.user});
    return BITOSCOPE_OK;
  } catch (...) {
    return BITOSCOPE_ERROR;
  }
}

int bitoscope_set_decoder_plugin_version(bitoscope_decoders* decoders, const char* version) {
  try {
    if (decoders == nullptr) return BITOSCOPE_ERROR;
    decoders->pluginVersion = version != nullptr ? std::string(version) : std::string();
    return BITOSCOPE_OK;
  } catch (...) {
    return BITOSCOPE_ERROR;
  }
}

int bitoscope_set_decoder_plugin_runs_scripts(bitoscope_decoders* decoders, int runs_scripts) {
  if (decoders == nullptr) return BITOSCOPE_ERROR;
  decoders->runsScripts = runs_scripts != 0;
  return BITOSCOPE_OK;
}

int bitoscope_find_job_channel(const bitoscope_decode_job* job, const char* name, uint32_t* input_channel) {
  if (job == nullptr || name == nullptr || input_channel == nullptr) return BITOSCOPE_ERROR;
  for (size_t i = 0; i < job->num_channels; ++i) {
    if (job->channels[i].name != nullptr && std::strcmp(job->channels[i].name, name) == 0) {
      *input_channel = job->channels[i].input_channel;
      return BITOSCOPE_OK;
    }
  }
  return BITOSCOPE_NONE;
}

int bitoscope_output_wanted(const bitoscope_decode_job* job, const char* name, uint32_t* index) {
  if (job == nullptr || name == nullptr || index == nullptr) return BITOSCOPE_ERROR;
  for (size_t i = 0; job->outputs != nullptr && i < job->num_outputs; ++i) {
    if (job->outputs[i].name != nullptr && std::strcmp(job->outputs[i].name, name) == 0) {
      *index = static_cast<uint32_t>(i);
      return job->outputs[i].wanted != 0 ? BITOSCOPE_OK : BITOSCOPE_NONE;
    }
  }
  return BITOSCOPE_ERROR;
}

const char* bitoscope_find_job_option(const bitoscope_decode_job* job, const char* name) {
  if (job == nullptr || name == nullptr) return nullptr;
  for (size_t i = 0; i < job->num_options; ++i) {
    if (job->options[i].name != nullptr && std::strcmp(job->options[i].name, name) == 0) return job->options[i].value;
  }
  return nullptr;
}

int bitoscope_find_job_option_int(const bitoscope_decode_job* job, const char* name, int64_t* value) {
  if (value == nullptr) return BITOSCOPE_ERROR;
  const char* text = bitoscope_find_job_option(job, name);
  if (text == nullptr) return job == nullptr || name == nullptr ? BITOSCOPE_ERROR : BITOSCOPE_NONE;
  int64_t parsed = 0;
  const char* end = text + std::strlen(text);
  const auto r = std::from_chars(text, end, parsed);
  if (text == end || r.ec != std::errc() || r.ptr != end) return BITOSCOPE_ERROR;
  *value = parsed;
  return BITOSCOPE_OK;
}

int bitoscope_input_bound(const bitoscope_decode_job* job, const char* name, uint32_t* index) {
  if (job == nullptr || name == nullptr || index == nullptr) return BITOSCOPE_ERROR;
  for (size_t i = 0; job->inputs != nullptr && i < job->num_inputs; ++i) {
    if (job->inputs[i].name != nullptr && std::strcmp(job->inputs[i].name, name) == 0) {
      *index = static_cast<uint32_t>(i);
      return job->inputs[i].bound != 0 ? BITOSCOPE_OK : BITOSCOPE_NONE;
    }
  }
  return BITOSCOPE_ERROR;
}

}
