/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_args.h"

#include <algorithm>
#include <format>
#include <array>
#include <bit>
#include <charconv>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

#include "block_clearing.h"
#include "numbers_as_text.h"

namespace bitoscope::cli {

using display_text::withThousands;

namespace {

constexpr std::string_view kUsageText =
    "Usage:\n"
    "  bitoscope_cli                   List decoder plugins with their decoders, and drivers\n"
    "                                  in driver directory with devices and facets each one\n"
    "                                  finds (--list-devices: one driver's). Program that\n"
    "                                  cannot start is named with its reason: exit code 1.\n"
    "  bitoscope_cli ACTION [options]  Start driver, drive one of its devices, then exit.\n"
    "\n"
    "Driver: executable in driver directory (default: drivers/ next to bitoscope_cli),\n"
    "started by bitoscope_cli for one device and ended when bitoscope_cli exits.\n"
    "\n"
    "Actions:\n"
    "  --list-devices    List devices one driver finds, each with its id and facets; with no\n"
    "                    --driver, every driver's. Device that cannot be used now shows\n"
    "                    \"unavailable: <reason>\"; name that is not device's own is marked\n"
    "                    \"(generic name)\". Opens no device.\n"
    "  --list-properties Show one device's property groups and properties: displayed name, id,\n"
    "                    type, unit, digits, limits and default, whether each can change during\n"
    "                    capture, enumeration choices and its help text; for logic analyzers\n"
    "                    also their channel total, their sample rates, rate ceilings by number of\n"
    "                    channels and by which channels are used, and their channel presets.\n"
    "                    --driver and --device pick device, as for commands; with several found\n"
    "                    and none named, bitoscope_cli refuses and lists them. Opens no device.\n"
    "  --watch-devices   Report devices as they are plugged in and unplugged: devices found\n"
    "                    first, then one line for each that appears, changes (name, serial\n"
    "                    number, availability) or is lost, until Ctrl+C. While watching, it\n"
    "                    asks drivers to look again every 2 s.\n"
    "                    With no --driver, every driver that can watch (one that cannot is named,\n"
    "                    with its devices now). Opens no device. When one driver's watch ends by\n"
    "                    itself, every watch stops: one line says which and why, exit code 1.\n"
    "      --duration-s S    Watch for S seconds (default: until Ctrl+C)\n"
    "  --start-capture   Start logic-analyzer capture and print live summary. Runs until\n"
    "                    --duration-s elapses, Ctrl+C, or capture ends by itself (--limit),\n"
    "                    then stops capture. Exit code 1 when capture fails, gives no\n"
    "                    sample, or ends before --limit.\n"
    "      --rate-hz N       Sample rate in whole hertz (required)\n"
    "      --channel-mask MASK  Channel bitmask, decimal or 0x hex (required)\n"
    "      --limit N         Driver stops after N samples; 0 = until stopped (default 0)\n"
    "      --buffered        Capture on device, publish at end (default: streaming)\n"
    "      --duration-s S    Capture for S seconds (default: until Ctrl+C)\n"
    "      --configure K=V   Device setting: K is id of one of device's properties, V\n"
    "                        value in that property's unit, with or without prefix, e.g.\n"
    "                        threshold=1.6, threshold=1.6V or threshold=1600mV; repeatable.\n"
    "                        Checked before device is touched: unknown id, value\n"
    "                        outside property's limits or finer than its digits is\n"
    "                        refused (exit code 1). All of them are set in one request before\n"
    "                        capture starts\n"
    "      --ring-mib N      As for --samples/--time below (default 256)\n"
    "  --samples N | --time T   Acquire bounded capture into memory (no action\n"
    "                    flag). -o saves capture as HDF5 after it has finished; -P decodes\n"
    "                    it (UART, SPI, I\xC2\xB2"
    "C) once it has.\n"
    "      --samples N       Length in samples; bare number, or k, m, g (x1000 each)\n"
    "      --time T          Length as time; bare number is ms, or 2s / 500ms. Rounded up\n"
    "                        to whole samples. Give --samples OR --time, not both\n"
    "      --repeat N        Make N captures, one after another, with same settings; 0 = until\n"
    "                        Ctrl+C. -o flash.h5 writes flash_0001.h5, flash_0002.h5 and so\n"
    "                        on, counting on from highest number in folder; no file is\n"
    "                        replaced. -P prints line 'capture N' before each. Failed capture\n"
    "                        is followed by next one after 1 s; 10 failures in succession,\n"
    "                        lost device, refused start or file that cannot be written end\n"
    "                        run. Ctrl+C drops running capture and keeps files written.\n"
    "                        Exit code 1: any\n"
    "                        failure, or Ctrl+C before N captures (with 0: before first);\n"
    "                        otherwise 3 if any capture was short for memory; otherwise 0\n"
    "      -c, --config K=V[:K=V...]  samplerate=RATE (required; 1000000, 1m, 200kHz) and any\n"
    "                        device settings, as for --configure above: property's id and\n"
    "                        value in its unit, e.g. -c samplerate=1m:threshold=1600mV. Checked\n"
    "                        before device is touched\n"
    "      -C, --channels LIST   Channels, e.g. 0-3 or 1=CLK,2-4,7 (required; 0-31)\n"
    "      -o, --output-file F   Save capture to F (HDF5). Refuses existing file, or\n"
    "                        missing directory, before device is touched; nothing is overwritten\n"
    "      -O, --output-format hdf5[:gzip=N]   Output format; gzip level 0-9\n"
    "      -P, --protocol-decoders SPEC   e.g. uart:rx=D1:baudrate=115200; repeatable.\n"
    "                        Each channel is -C name or number. It is checked before driver\n"
    "                        starts (its decoder plugin is started, its listed decoders read,\n"
    "                        its own CHECK run against capture), and refused with exit code 2;\n"
    "                        every annotation is printed, once capture is in its file. Line starts\n"
    "                        with id of decoder, followed by row (RX, TX, MOSI, MISO) when decoder\n"
    "                        can have such annotation in several rows. File keeps setup only, never\n"
    "                        decoded results: decoders run again on open. Results of decoder and\n"
    "                        what stacked decoders hand on may take half of free memory (at least\n"
    "                        256 MiB; environment variable BITOSCOPE_DECODER_BUDGET_MIB names\n"
    "                        other limit); decoder that needs more fails, prints nothing, and\n"
    "                        capture stays saved. Decoders stack: give one id= and bind\n"
    "                        input of upper decoder to its output, e.g. -P uart:id=link:rx=D1\n"
    "                        -P cobs:in=link.rx (each -P's lines start with its id). Decoder may\n"
    "                        be designed for certain lower decoders only; listing names them\n"
    "                        (\"designed for SPI\") and binding to any other output is\n"
    "                        refused before device is touched\n"
    "      -A, --annotation-classes ID:CLASS[,CLASS...]   Print only these annotation classes of\n"
    "                        decoder with this id (-P's id=, else its name); repeatable, e.g.\n"
    "                        -A uart:start,framing_error. Class is its name in lower case with\n"
    "                        underscores, its role (\"data\", \"bit\") for one with no name, or\n"
    "                        its number. Class decoder does not declare\n"
    "                        is refused before device is touched, and\n"
    "                        message lists what it does declare. Decoder with no -A prints all.\n"
    "                        Requires -P\n"
    "      --decoder-plugin NAME   Decoder plugin every -P of this run is decoded through;\n"
    "                        executable in decoder directory. Default: decoders_lowlevel and\n"
    "                        decoders_luajit together, so decoders chain across them\n"
    "                        Requires -P or decoded step of --trigger-file (usage error without:\n"
    "                        there is no decoder to run)\n"
    "      --decoder-dir DIR   Where decoder plugins are (default: decoders/ next to\n"
    "                        bitoscope_cli, apart from drivers' directory); also with no action\n"
    "      --decoder-script-dir DIR   Extra *.lua decoder scripts for scripting decoder plugin\n"
    "                        (decoders_luajit), loaded next to its built-in ones. With default set\n"
    "                        it goes to decoders_luajit, which runs scripts; refused with decoder\n"
    "                        plugin that runs no scripts.\n"
    "                        Requires -P or decoded step of --trigger-file (usage error without:\n"
    "                        there is no decoder to run)\n"
    "                    Exit code 0: whole requested length arrived with no hole. Exit code 3:\n"
    "                    memory for capture filled first (its budget, or free RAM that other\n"
    "                    programs took meanwhile) and what was acquired was KEPT - whole,\n"
    "                    contiguous run from sample 0, shorter than asked for, and saved file\n"
    "                    says so (see --on-memory-full). Exit code 1: anything else (hole,\n"
    "                    Ctrl+C, stall, --trigger or --trigger-file that never fires) and nothing\n"
    "                    is saved.\n"
    "                    Ctrl+C always discards capture, whatever --on-memory-full says, also\n"
    "                    while it is saved or decoded: file of this capture is removed.\n"
    "                    Requests larger than uncompressed memory budget warn and start\n"
    "                    anyway; warning carries floor, not estimate. Without trigger,\n"
    "                    memory is taken as capture grows, so floor holds unless other\n"
    "                    programs take memory meanwhile (--memory whole: it always holds).\n"
    "      --on-memory-full keep|discard   What to do with capture whose memory fills before\n"
    "                        reaching requested length (default keep). keep saves what was acquired,\n"
    "                        labels file with requested and stored counts, and exits 3;\n"
    "                        discard saves nothing and exits 1. It applies to memory exhaustion\n"
    "                        alone - hole, Ctrl+C, stall or rejected chunk still discard\n"
    "                        everything whatever it says\n"
    "      --memory whole|chunked   chunked (default): memory is taken as capture grows, or, with\n"
    "                        trigger, before start. whole: all of it before start\n"
    "      --reserve SIZE    RAM to leave free, e.g. 2GiB; 0 = none\n"
    "      --memory-budget SIZE   Most RAM capture may take, e.g. 512MiB\n"
    "      --ring-mib N      Largest size in MiB of shared-memory ring that drivers with one\n"
    "                        write capture into (default 256): multiple of 4 and at least 8.\n"
    "                        Ring is smaller when capture is short or little memory is free;\n"
    "                        it is memory too: budget holds it back\n"
    "      --pack-workers N  Threads that compress capture (default: one per 200 MB/s of\n"
    "                        capture data plus one, at least 2, at most hardware threads\n"
    "                        less two); 2 when memory has no room for capture beside more;\n"
    "                        0 compresses on thread that receives it\n"
    "      --quiet           No live status line. Without it, while capture runs and stderr\n"
    "                        is terminal, one line there shows samples captured, memory\n"
    "                        and ring in use (or how long armed trigger has waited),\n"
    "                        redrawn 4 times per second and replaced by summary at end.\n"
    "                        Redirected stderr never gets it\n"
    "      --start-retries N   Times to start over when capture loses its start: samples lost\n"
    "                        before its first chunk, no data at all within inactivity\n"
    "                        timeout (5 s), or driver fails or ends it before its first chunk\n"
    "                        (retried at once); default 2 (3 attempts in all), 0 = never. Nothing\n"
    "                        is kept from failed attempt. Hole or stall later in\n"
    "                        capture is never retried\n"
    "      --trigger SPEC    Arm software trigger. SPEC is CHANNEL=CONDITION[,CHANNEL=CONDITION...],\n"
    "                        e.g. 0=r,2=f. CHANNEL is -C/--channels device channel number;\n"
    "                        CONDITION is r (rising), f (falling), e (either edge), 0 (low) or\n"
    "                        1 (high). Edges on several channels: any of them. Levels: all\n"
    "                        of them, at that edge\n"
    "      --trigger-file FILE   Arm software trigger described by trigger file in JSON, in place of\n"
    "                        --trigger; --trigger-schema prints its format. FILE is read and\n"
    "                        checked against -C and sample rate before device is touched; FILE\n"
    "                        that is refused, also by decoder it names: exit code 2. When\n"
    "                        trigger of several steps does not fire, one line says how often each\n"
    "                        step was seen. Decoded steps (\"decoded\" in FILE) run their\n"
    "                        decoders, found as for -P, while trigger waits; decoder that cannot\n"
    "                        keep up ends capture, and nothing is saved\n"
    "      --trigger-line NAME=CHANNEL   Put line NAME of --trigger-file on CHANNEL (0-31) in place\n"
    "                        of channel that FILE gives; repeatable, once per line\n"
    "      --capture-ratio N   Percent of capture that sits before trigger, 0-100\n"
    "                        (default 0). Only valid with --trigger or --trigger-file\n"
    "      --pre-samples N   Samples before trigger; bare number, or k, m, g (x1000 each),\n"
    "                        same grammar as --samples\n"
    "      --pre-time T      Time before trigger; bare number is ms, or 2s / 500ms, same\n"
    "                        grammar as --time. With --time, each side is rounded up on its own,\n"
    "                        so file can be one sample longer than --time alone.\n"
    "                        At most one of --pre-samples, --pre-time and --capture-ratio; each\n"
    "                        requires --trigger or --trigger-file. Saved capture holds exactly\n"
    "                        requested length, with trigger right after pre-trigger samples.\n"
    "                        Pre-trigger equal to whole length becomes length - 1, so file\n"
    "                        ends on trigger sample (run says so). Pre-trigger longer than\n"
    "                        length is refused\n"
    "      --trigger-timeout S   Seconds to wait for trigger before giving up; 0 (default)\n"
    "                        waits forever, same as pressing Ctrl+C when it elapses. Only valid\n"
    "                        with --trigger or --trigger-file\n"
    "  --stop            Send STOP to device's logic analyzer. Only bitoscope_cli that\n"
    "                    started capture drives that device's driver: stop another one's capture\n"
    "                    with Ctrl+C there.\n"
    "  --pwm-start       Start PWM outputs on signal generator. Outputs\n"
    "                    stay on after bitoscope_cli exits, until --pwm-stop (or device is\n"
    "                    unplugged).\n"
    "      --ports MASK      Port bitmask, decimal or 0x hex (required)\n"
    "      --freq-hz N       Frequency in whole hertz (required)\n"
    "      --duty PERCENT    Duty cycle, 0-100 (default 50)\n"
    "  --pwm-stop        Stop PWM outputs.\n"
    "      --ports MASK      Port bitmask (required)\n"
    "  --flash-firmware FILE  Flash firmware FILE onto device. Its driver checks file first, and says how\n"
    "                    long update takes: do not unplug device meanwhile. Ctrl+C stops update at\n"
    "                    once where device can still capture afterwards. Elsewhere first Ctrl+C warns\n"
    "                    that analyzer cannot capture until update completes; second Ctrl+C within\n"
    "                    5 s stops update anyway.\n"
    "                    Ends with capture check; exit code 0 only when update and check passed.\n"
    "      --model MODEL     Model of device in bootloader, where it is unknown; without this option\n"
    "                    models to choose from are named\n"
    "      --confirm-unknown-file   Flash file that driver does not know\n"
    "      --confirm-other-model    Flash file named for other model (may damage device)\n"
    "  --start-program   Leave bootloader: start device's program.\n"
    "  --check-driver EXE  Check driver executable EXE before it ships: its device lists, watch\n"
    "                    and opening, then captures from first available device at its lowest\n"
    "                    rate of at least 1 MHz: 1, 63, 64, 65 and 1'000'003 samples, first N\n"
    "                    channels for every N, top channel alone, every other channel, STOP\n"
    "                    during capture. Driver that lists boolean property test_pattern (when\n"
    "                    on, physical channel c carries bit c of sample number) has every\n"
    "                    captured bit compared too. Prints PASS, FAIL with what went wrong, or\n"
    "                    SKIP with why, for each rule. Exit code 0 when driver conforms: no rule\n"
    "                    fails and every rule that is not optional was tried, which takes\n"
    "                    available device; otherwise 1. No other option applies.\n"
    "  --open FILE       Search saved capture FILE for trigger and print each match: sample number,\n"
    "                    time (from trigger of capture that has one, else from first sample), and\n"
    "                    how often each step was seen. Starts no driver. Takes --trigger or\n"
    "                    --trigger-file (with --trigger-line, as for acquisition), else trigger\n"
    "                    that FILE keeps from its capture; channels are device channels that\n"
    "                    capture holds. Decoder of decoded step runs over FILE (found as for -P,\n"
    "                    with --decoder-dir and so on). Prints at most 100 matches. Ctrl+C stops\n"
    "                    search. Exit code 0: at least one match; 1: none, FILE cannot be read or\n"
    "                    decoder fails; 2: command line, device choice or trigger is refused,\n"
    "                    also when decoder refuses capture or its settings\n"
    "      --matches-to FILE.csv   Write every match to FILE.csv (header number,sample,time_s,width_s).\n"
    "                        Existing file is refused\n"
    "      --open-device N   Device of FILE to search, counted from 1; needed only when FILE holds\n"
    "                        several\n"
    "  --trigger-schema  Print JSON Schema of trigger files: keys, what each means, examples. No\n"
    "                    driver is started. No other option applies.\n"
    "\n"
    "Options for any action:\n"
    "  --driver NAME     Driver to start: its executable's name in driver directory, without\n"
    "                    extension (e.g. demo). Default: sole driver there\n"
    "  --device ID       Device to drive: id that --list-devices prints (e.g. demo-0, bus1-15).\n"
    "                    Default: sole device that driver finds; with several found and none\n"
    "                    named, bitoscope_cli refuses and lists them. Not for --list-devices\n"
    "  --driver-dir DIR  Where drivers are (default: drivers/ next to bitoscope_cli); also with\n"
    "                    no action\n"
    "  --wait-s S        How long driver may take to start: its device list and its handshake\n"
    "                    (default 30, at least 1); also with no action\n"
    "  -h, --help        Show this text\n"
    "\n"
    "Numbers are whole. Their digits may be grouped with apostrophes, as printed ones are\n"
    "(in quotes for shell: \"1'000'000\"); comma is refused.\n"
    "\n"
    "Exit codes:\n"
    "  0  Done: command finished, or acquisition delivered its whole requested length\n"
    "  1  Failed: anything that went wrong after command line was understood, output that\n"
    "     could not be written included; failed acquisition saves nothing\n"
    "  2  Command line was refused (usage error); nothing was started\n"
    "  3  Acquisition's memory filled first and short capture was kept (--on-memory-full)\n";

namespace args_detail {

std::expected<uint64_t, std::string> parseWholeOrHex(std::string_view option, std::string_view text) {
  if (!text.starts_with("0x") && !text.starts_with("0X")) return parseWholeNumber(option, text);
  const std::string_view digits = text.substr(2);
  constexpr int kHexadecimal = 16;
  uint64_t value = 0;
  const char* end = digits.data() + digits.size();
  const auto [ptr, ec] = std::from_chars(digits.data(), end, value, kHexadecimal);
  if (ec != std::errc{} || ptr != end) {
    return std::unexpected(std::format("{}: '{}' is not hexadecimal number of at most 64 bits", option, text));
  }
  return value;
}

constexpr unsigned bit(Action a) { return 1u << static_cast<unsigned>(a); }

constexpr unsigned kAcquire = bit(Action::Acquire);

constexpr unsigned kAnyAction = bit(Action::StartCapture) | bit(Action::Stop) | kAcquire |
                                       bit(Action::PwmStart) | bit(Action::PwmStop) | bit(Action::FlashFirmware) |
                                       bit(Action::StartProgram);
constexpr unsigned kDriverAction =
    kAnyAction | bit(Action::ListDevices) | bit(Action::WatchDevices) | bit(Action::ListProperties);
constexpr unsigned kDriverDirAction = kDriverAction | bit(Action::Listen);
constexpr unsigned kDeviceAction = kAnyAction | bit(Action::ListProperties);
constexpr unsigned kDecoderDirAction = kAcquire | bit(Action::Listen) | bit(Action::ListDevices) | bit(Action::Open);
constexpr unsigned kTriggerAction = kAcquire | bit(Action::Open);

std::string_view canonicalFlag(std::string_view flag) {
  if (flag == "-c") return "--config";
  if (flag == "-C") return "--channels";
  if (flag == "-o") return "--output-file";
  if (flag == "-O") return "--output-format";
  if (flag == "-P") return "--protocol-decoders";
  if (flag == "-A") return "--annotation-classes";
  return flag;
}

struct Given {
  std::string_view flag;
  std::string_view text;
};

using Taken = std::expected<void, std::string>;
using TakeValue = Taken (*)(const Given& given, CliOptions& opts);

Taken takeConfigList(const Given& given, CliOptions& opts) {
  const std::string_view text = given.text;
  bool have_rate = false;
  size_t begin = 0;
  while (true) {
    const size_t colon = text.find(':', begin);
    const std::string_view item =
        text.substr(begin, colon == std::string_view::npos ? std::string_view::npos : colon - begin);
    const size_t equals = item.find('=');
    if (equals == std::string_view::npos) {
      return std::unexpected(std::format("--config: '{}' is not key=value", item));
    }
    const std::string_view key = item.substr(0, equals);
    const std::string_view value = item.substr(equals + 1);
    if (key.empty()) {
      return std::unexpected(std::format("--config: '{}' has no key before '='", item));
    }
    if (value.empty()) {
      return std::unexpected(std::format("--config: '{}' has no value after '='", item));
    }
    if (key == "samplerate") {
      if (have_rate) {
        return std::unexpected("--config: samplerate was given more than once");
      }
      have_rate = true;
      const auto rate = parseSampleRate(value);
      if (!rate.has_value()) {
        return std::unexpected(std::format("--config: {}", rate.error()));
      }
      opts.sample_rate_milli_hz = *rate;
    } else if (!opts.configure.emplace(std::string(key), std::string(value)).second) {
      return std::unexpected(std::format("--config: key '{}' was given more than once", key));
    }
    if (colon == std::string_view::npos) break;
    begin = colon + 1;
  }
  if (!have_rate) {
    return std::unexpected("--config: samplerate is required (for example -c samplerate=1m)");
  }
  return {};
}

Taken takeOutputFormat(const Given& given, CliOptions& opts) {
  const std::string_view text = given.text;
  const size_t colon = text.find(':');
  const std::string_view format = text.substr(0, colon);
  if (format != "hdf5") {
    return std::unexpected(std::format("--output-format: '{}' is not supported; only hdf5 is supported", format));
  }
  if (colon == std::string_view::npos) {
    return {};
  }
  const std::string_view options = text.substr(colon + 1);
  constexpr std::string_view kGzip = "gzip=";
  if (!options.starts_with(kGzip)) {
    return std::unexpected(std::format("--output-format: '{}' is not hdf5 option; its only option is gzip=N", options));
  }
  const auto level = parseWholeNumber("--output-format", options.substr(kGzip.size()));
  if (!level.has_value() || *level > 9) {
    return std::unexpected("--output-format: gzip level must be whole number from 0 to 9");
  }
  opts.gzip_level = static_cast<uint32_t>(*level);
  return {};
}

constexpr uint64_t kMaxSecondsAddableToTimePoint = std::numeric_limits<int32_t>::max();
constexpr uint64_t kMaxStartRetries = 100;

std::unexpected<std::string> tooLarge(const Given& given, std::string_view why) {
  return std::unexpected(std::format("{}: {} is too large - {}", given.flag, given.text, why));
}

std::unexpected<std::string> mustBeAboveZero(const Given& given) {
  return std::unexpected(std::format("{} must be greater than zero", given.flag));
}

std::expected<uint64_t, std::string> secondsOf(const Given& given) {
  const auto seconds = parseWholeOrHex(given.flag, given.text);
  if (seconds && *seconds > kMaxSecondsAddableToTimePoint) {
    return tooLarge(given, std::format("at most {} seconds", withThousands(kMaxSecondsAddableToTimePoint)));
  }
  return seconds;
}

std::expected<uint64_t, std::string> bytesOf(const Given& given) {
  return parseSize(given.text).transform_error([&](const std::string& why) {
    return std::format("{}: {}", given.flag, why);
  });
}

template <typename Value>
Value& fieldOf(CliOptions& opts, Value CliOptions::* field) {
  return opts.*field;
}

template <typename Value>
Value& fieldOf(CliOptions& opts, Value TriggerOptions::* field) {
  if (!opts.trigger) opts.trigger.emplace();
  return (*opts.trigger).*field;
}

template <auto Parse, auto Field>
Taken takeParsed(const Given& given, CliOptions& opts) {
  return Parse(given.text).transform([&](auto value) { fieldOf(opts, Field) = value; });
}

template <auto Field>
Taken takeText(const Given& given, CliOptions& opts) {
  opts.*Field = std::string(given.text);
  return {};
}

constexpr std::string_view kFileName = "file name";
constexpr std::string_view kFirmwareFile = "firmware file";
constexpr std::string_view kAnalyzerModel = "model of analyzer";
constexpr std::string_view kDeviceId = "device id";
constexpr std::string_view kDirectory = "directory";
constexpr std::string_view kPluginName = "name, for example decoders_luajit";

template <auto Field, const std::string_view& What>
Taken takeNamed(const Given& given, CliOptions& opts) {
  if (given.text.empty()) return std::unexpected(std::format("{} needs {}", given.flag, What));
  return takeText<Field>(given, opts);
}

template <auto Field, uint64_t Most = std::numeric_limits<uint64_t>::max()>
Taken takeCount(const Given& given, CliOptions& opts) {
  const auto count = parseWholeOrHex(given.flag, given.text);
  if (!count) return std::unexpected(count.error());
  if (*count > Most) return tooLarge(given, std::format("at most {}", withThousands(Most)));
  opts.*Field = static_cast<std::remove_reference_t<decltype(opts.*Field)>>(*count);
  return {};
}

template <auto Field>
Taken takeHertz(const Given& given, CliOptions& opts) {
  const auto hertz = parseWholeOrHex(given.flag, given.text);
  if (!hertz) return std::unexpected(hertz.error());
  if (*hertz == 0) return mustBeAboveZero(given);
  if (*hertz > detail::kMaxWholeHz) {
    return tooLarge(given, std::format("wire carries millihertz, so at most {} Hz",
                                       withThousands(detail::kMaxWholeHz)));
  }
  opts.*Field = *hertz;
  return {};
}

template <auto Field>
Taken takeMask(const Given& given, CliOptions& opts) {
  const auto mask = parseWholeOrHex(given.flag, given.text);
  if (!mask) return std::unexpected(mask.error());
  if (*mask == 0) return std::unexpected(std::format("{} must select at least one bit", given.flag));
  if (*mask > std::numeric_limits<uint32_t>::max()) return tooLarge(given, "mask is at most 32 bits");
  opts.*Field = static_cast<uint32_t>(*mask);
  return {};
}

Taken takeDuration(const Given& given, CliOptions& opts) {
  return secondsOf(given).transform([&](uint64_t seconds) { opts.duration = std::chrono::seconds(seconds); });
}

Taken takeWait(const Given& given, CliOptions& opts) {
  const auto seconds = secondsOf(given);
  if (seconds && *seconds == 0) return mustBeAboveZero(given);
  return seconds.transform([&](uint64_t wait) { opts.wait = std::chrono::seconds(wait); });
}

Taken takeTriggerTimeout(const Given& given, CliOptions& opts) {
  return secondsOf(given).transform([&](uint64_t seconds) { fieldOf(opts, &TriggerOptions::timeout_s) = seconds; });
}

Taken takeOpenDevice(const Given& given, CliOptions& opts) {
  const auto number = parseWholeOrHex(given.flag, given.text);
  if (number && *number == 0) return std::unexpected(std::format("{}: devices are counted from 1", given.flag));
  return number.transform([&](uint64_t device) { opts.open_device = device; });
}

Taken takeDuty(const Given& given, CliOptions& opts) {
  const auto percent = parseWholeOrHex(given.flag, given.text);
  if (percent && *percent > 100) {
    return std::unexpected(std::format("{}: {} is not percentage (0-100)", given.flag, given.text));
  }
  return percent.transform([&](uint64_t duty) { opts.duty_percent = static_cast<uint32_t>(duty); });
}

Taken takeRingMib(const Given& given, CliOptions& opts) {
  const auto mib = parseWholeOrHex(given.flag, given.text);
  if (!mib) return std::unexpected(mib.error());
  if (auto geometry = acquisition::ringGeometryForMiB(*mib); !geometry) {
    return std::unexpected(std::format("{}: {}", given.flag, geometry.error()));
  }
  opts.ring_mib = *mib;
  return {};
}

Taken takeReserve(const Given& given, CliOptions& opts) {
  return bytesOf(given).transform([&](uint64_t bytes) { opts.reserve_bytes = bytes; });
}

Taken takeMemoryBudget(const Given& given, CliOptions& opts) {
  const auto budget = bytesOf(given);
  if (budget && *budget == 0) return mustBeAboveZero(given);
  return budget.transform([&](uint64_t bytes) { opts.memory_budget_bytes = bytes; });
}

Taken takeMemory(const Given& given, CliOptions& opts) {
  if (given.text != "whole" && given.text != "chunked") {
    return std::unexpected(std::format("{}: '{}' is not strategy; use whole or chunked", given.flag, given.text));
  }
  opts.memory = given.text == "whole" ? MemoryStrategy::Whole : MemoryStrategy::Chunked;
  return {};
}

Taken takeOnMemoryFull(const Given& given, CliOptions& opts) {
  if (given.text != "keep" && given.text != "discard") {
    return std::unexpected(std::format("{}: '{}' is not choice; use keep or discard", given.flag, given.text));
  }
  opts.on_memory_full = given.text == "keep" ? OnMemoryFull::Keep : OnMemoryFull::Discard;
  return {};
}

Taken takeChannels(const Given& given, CliOptions& opts) {
  auto list = parseChannelList(given.text);
  if (!list) return std::unexpected(std::format("{}: {}", given.flag, list.error()));
  opts.channel_mask = list->mask;
  opts.channels = std::move(list->channels);
  return {};
}

Taken takeDecoder(const Given& given, CliOptions& opts) {
  if (given.text.empty()) {
    return std::unexpected(std::format("{} needs decoder, for example uart:rx=D0", given.flag));
  }
  if (given.text.contains(',')) {
    return std::unexpected(std::format("{}: '{}': comma does not stack decoders; give each decoder its own -P and bind "
                                       "upper one's input with in=ID.OUTPUT, e.g. -P uart:id=link:rx=D1 -P "
                                       "cobs:in=link.rx", given.flag, given.text));
  }
  opts.decoders.emplace_back(given.text);
  return {};
}

Taken takeAnnotationClasses(const Given& given, CliOptions& opts) {
  const size_t colon = given.text.find(':');
  if (colon == std::string_view::npos || colon == 0 || colon + 1 == given.text.size()) {
    return std::unexpected(std::format("{} needs ID:CLASS[,CLASS...], for example uart:start,framing_error",
                                       given.flag));
  }
  opts.annotation_classes.emplace_back(given.text);
  return {};
}

Taken takeTrigger(const Given& given, CliOptions& opts) {
  auto matches = parseTriggerSpec(given.text);
  if (!matches) return std::unexpected(matches.error());
  fieldOf(opts, &TriggerOptions::matches) = std::move(*matches);
  opts.trigger->spec = std::string(given.text);
  return {};
}

Taken takeTriggerFile(const Given& given, CliOptions& opts) {
  if (!opts.trigger) opts.trigger.emplace();
  return takeNamed<&CliOptions::trigger_file, kFileName>(given, opts);
}

Taken takeTriggerLine(const Given& given, CliOptions& opts) {
  auto line = parseTriggerLine(given.text);
  if (!line) return std::unexpected(line.error());
  if (std::ranges::contains(opts.trigger_lines, line->name, &TriggerLine::name)) {
    return std::unexpected(std::format("{}: line '{}' was given more than once", given.flag, line->name));
  }
  opts.trigger_lines.push_back(std::move(*line));
  return {};
}

Taken takeConfigure(const Given& given, CliOptions& opts) {
  const auto refused = [&](std::string_view why) {
    return std::unexpected(std::format("{}: '{}' {}", given.flag, given.text, why));
  };
  const size_t equals = given.text.find('=');
  if (equals == std::string_view::npos) return refused("is not key=value");
  const std::string_view key = given.text.substr(0, equals);
  const std::string_view value = given.text.substr(equals + 1);
  if (key.empty()) return refused("has no key before '='");
  if (value.empty()) return refused("has no value after '='");
  if (!opts.configure.emplace(std::string(key), std::string(value)).second) {
    return std::unexpected(std::format("{}: key '{}' was given more than once", given.flag, key));
  }
  return {};
}

using Switch = bool CliOptions::*;

struct OptionSpec {
  std::string_view flag;
  std::variant<Switch, TakeValue> take;
  unsigned actions;
  bool repeatable = false;
};

constexpr bool kRepeatable = true;

constexpr std::array<OptionSpec, 48> kOptions = {{
    {"--open", takeNamed<&CliOptions::open_file, kFileName>, bit(Action::Open)},
    {"--matches-to", takeNamed<&CliOptions::matches_to, kFileName>, bit(Action::Open)},
    {"--open-device", takeOpenDevice, bit(Action::Open)},
    {"--check-driver", takeText<&CliOptions::check_driver>, bit(Action::CheckDriver)},
    {"--driver", takeText<&CliOptions::driver>, kDriverAction},
    {"--device", takeNamed<&CliOptions::device, kDeviceId>, kDeviceAction},
    {"--driver-dir", takeNamed<&CliOptions::driver_dir, kDirectory>, kDriverDirAction},
    {"--wait-s", takeWait, kDriverDirAction},
    {"--rate-hz", takeHertz<&CliOptions::rate_hz>, bit(Action::StartCapture)},
    {"--channel-mask", takeMask<&CliOptions::channel_mask>, bit(Action::StartCapture)},
    {"--limit", takeCount<&CliOptions::sample_limit>, bit(Action::StartCapture)},
    {"--buffered", &CliOptions::buffered, bit(Action::StartCapture)},
    {"--duration-s", takeDuration, bit(Action::StartCapture) | bit(Action::WatchDevices)},
    {"--configure", takeConfigure, bit(Action::StartCapture), kRepeatable},
    {"--flash-firmware", takeNamed<&CliOptions::firmware_file, kFirmwareFile>, bit(Action::FlashFirmware)},
    {"--model", takeNamed<&CliOptions::firmware_model, kAnalyzerModel>, bit(Action::FlashFirmware)},
    {"--confirm-unknown-file", &CliOptions::confirm_unknown_file, bit(Action::FlashFirmware)},
    {"--confirm-other-model", &CliOptions::confirm_other_model, bit(Action::FlashFirmware)},
    {"--ports", takeMask<&CliOptions::port_mask>, bit(Action::PwmStart) | bit(Action::PwmStop)},
    {"--freq-hz", takeHertz<&CliOptions::freq_hz>, bit(Action::PwmStart)},
    {"--duty", takeDuty, bit(Action::PwmStart)},
    {"--samples", takeParsed<parseSampleCount, &CliOptions::total_samples>, kAcquire},
    {"--time", takeParsed<parseDurationMs, &CliOptions::time_ms>, kAcquire},
    {"--repeat", takeParsed<parseRepeatCount, &CliOptions::repeat>, kAcquire},
    {"--config", takeConfigList, kAcquire},
    {"--channels", takeChannels, kAcquire},
    {"--output-file", takeNamed<&CliOptions::output_file, kFileName>, kAcquire},
    {"--output-format", takeOutputFormat, kAcquire},
    {"--protocol-decoders", takeDecoder, kAcquire, kRepeatable},
    {"--annotation-classes", takeAnnotationClasses, kAcquire, kRepeatable},
    {"--decoder-plugin", takeNamed<&CliOptions::decoder_plugin, kPluginName>, kTriggerAction},
    {"--decoder-dir", takeNamed<&CliOptions::decoder_dir, kDirectory>, kDecoderDirAction},
    {"--decoder-script-dir", takeNamed<&CliOptions::decoder_script_dir, kDirectory>, kTriggerAction},
    {"--memory", takeMemory, kAcquire},
    {"--reserve", takeReserve, kAcquire},
    {"--memory-budget", takeMemoryBudget, kAcquire},
    {"--start-retries", takeCount<&CliOptions::start_retries, kMaxStartRetries>, kAcquire},
    {"--on-memory-full", takeOnMemoryFull, kAcquire},
    {"--trigger", takeTrigger, kTriggerAction},
    {"--trigger-file", takeTriggerFile, kTriggerAction},
    {"--trigger-line", takeTriggerLine, kTriggerAction, kRepeatable},
    {"--capture-ratio", takeParsed<parseCaptureRatio, &TriggerOptions::capture_ratio_percent>, kAcquire},
    {"--trigger-timeout", takeTriggerTimeout, kAcquire},
    {"--pre-samples", takeParsed<parsePreSampleCount, &TriggerOptions::pre_samples>, kAcquire},
    {"--pre-time", takeParsed<parsePreDurationMs, &TriggerOptions::pre_time_ms>, kAcquire},
    {"--ring-mib", takeRingMib, kAcquire | bit(Action::StartCapture)},
    {"--pack-workers", takeCount<&CliOptions::pack_workers, acquisition::kMaxPackWorkers>, kAcquire},
    {"--quiet", &CliOptions::quiet, kAcquire},
}};

constexpr bool isNamedInHelp(std::string_view flag) {
  for (size_t at = kUsageText.find(flag); at != std::string_view::npos; at = kUsageText.find(flag, at + 1)) {
    const char next = kUsageText[at + flag.size()];
    if (next != '-' && (next < 'a' || next > 'z')) return true;
  }
  return false;
}

template <size_t Row>
constexpr bool kRowIsNamedInHelp = isNamedInHelp(kOptions[Row].flag);

template <size_t... Row>
constexpr bool everyRowIsNamedInHelp(std::index_sequence<Row...>) {
  return (kRowIsNamedInHelp<Row> && ...);
}

static_assert(everyRowIsNamedInHelp(std::make_index_sequence<kOptions.size()>{}), "help leaves out option of table");

struct ActionSpec {
  Action action;
  std::string_view shown;
  std::string_view own_flag{};
  std::array<std::string_view, 2> asked_by_option{};
  std::array<std::string_view, 2> requires_options{};
};

constexpr std::array<ActionSpec, 13> kActions = {{
    {Action::StartCapture, "--start-capture", "--start-capture", {}, {"--rate-hz", "--channel-mask"}},
    {Action::Stop, "--stop", "--stop"},
    {Action::PwmStart, "--pwm-start", "--pwm-start", {}, {"--ports", "--freq-hz"}},
    {Action::PwmStop, "--pwm-stop", "--pwm-stop", {}, {"--ports"}},
    {Action::StartProgram, "--start-program", "--start-program"},
    {Action::ListDevices, "--list-devices", "--list-devices"},
    {Action::WatchDevices, "--watch-devices", "--watch-devices"},
    {Action::ListProperties, "--list-properties", "--list-properties"},
    {Action::TriggerSchema, "--trigger-schema", "--trigger-schema"},
    {Action::CheckDriver, "--check-driver", {}, {"--check-driver"}},
    {Action::FlashFirmware, "--flash-firmware", {}, {"--flash-firmware"}},
    {Action::Open, "--open", {}, {"--open"}},
    {Action::Acquire, "--samples/--time", {}, {"--samples", "--time"}},
}};

constexpr const ActionSpec* rowOf(Action action) {
  const auto row = std::ranges::find(kActions, action, &ActionSpec::action);
  return row == kActions.end() ? nullptr : &*row;
}

constexpr bool everyActionHasRow() {
  for (int number = 0; number <= static_cast<int>(kLastAction); ++number) {
    const auto action = static_cast<Action>(number);
    const bool chosen_without_row = action == Action::Listen || action == Action::Help;
    if (!chosen_without_row && rowOf(action) == nullptr) return false;
  }
  return true;
}
static_assert(everyActionHasRow(), "table leaves out action");

const ActionSpec* actionWithFlag(std::string_view flag) {
  const auto row = std::ranges::find(kActions, flag, &ActionSpec::own_flag);
  return flag.empty() || row == kActions.end() ? nullptr : &*row;
}

std::optional<Action> actionAskedByOption(std::span<const std::string_view> args) {
  const auto given = [&](std::string_view option) { return !option.empty() && std::ranges::contains(args, option); };
  const auto row = std::ranges::find_if(
      kActions, [&](const ActionSpec& spec) { return std::ranges::any_of(spec.asked_by_option, given); });
  return row == kActions.end() ? std::nullopt : std::optional(row->action);
}

std::string_view shownAs(Action action) {
  const ActionSpec* const row = rowOf(action);
  return row == nullptr ? std::string_view() : row->shown;
}

class GivenOptions {
 public:
  void add(std::string_view flag) { flags_.push_back(flag); }
  bool has(std::string_view flag) const { return std::ranges::contains(flags_, flag); }

 private:
  std::vector<std::string_view> flags_;
};

std::optional<std::string> whyNotSupported(std::string_view flag, std::optional<Action> action) {
  if (flag == "--channels" && action == Action::StartCapture) {
    return "--channels no longer takes bitmask; use --channel-mask MASK (for example --channel-mask 0x0F)";
  }
  if (flag == "--frames") {
    return "--frames is not supported: one acquisition is one frame here. Give --samples or --time for its length";
  }
  if (flag == "--continuous") {
    return "--continuous is not supported: memory for capture is sized from its length, so give --samples or --time";
  }
  return std::nullopt;
}

std::expected<const OptionSpec*, std::string> optionFor(std::string_view flag, std::optional<Action> action) {
  if (auto why = whyNotSupported(flag, action)) return std::unexpected(std::move(*why));
  const auto spec = std::ranges::find(kOptions, flag, &OptionSpec::flag);
  if (spec == kOptions.end()) {
    return std::unexpected(std::format("{}{}", flag.starts_with('-') ? "unknown option: " : "unexpected argument: ", flag));
  }
  if ((spec->actions & bit(action.value_or(Action::Listen))) != 0) return &*spec;
  if (action) return std::unexpected(std::format("{} does not apply to {}", flag, shownAs(*action)));
  return std::unexpected(std::format("{} needs action (--samples/--time, --start-capture, --stop, --pwm-start, "
                                     "--pwm-stop, --flash-firmware, --start-program, --open or --list-devices); "
                                     "without one, bitoscope_cli lists every driver in driver directory", flag));
}

std::expected<GivenOptions, std::string> takeOptions(std::span<const std::string_view> args, std::optional<Action> action,
                                                     CliOptions& opts) {
  GivenOptions given;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string_view flag = canonicalFlag(args[i]);
    if (actionWithFlag(flag) != nullptr) continue;
    const auto spec = optionFor(flag, action);
    if (!spec) return std::unexpected(spec.error());
    if (!(*spec)->repeatable && given.has(flag)) return std::unexpected(std::format("{} was given more than once", flag));
    given.add(flag);
    if (const auto* given_switch = std::get_if<Switch>(&(*spec)->take)) {
      opts.*(*given_switch) = true;
      continue;
    }
    const bool value_follows = i + 1 < args.size() && !args[i + 1].starts_with("--") &&
                               !(action == Action::Acquire && args[i + 1].starts_with('-'));
    if (!value_follows) return std::unexpected(std::format("{} needs value", flag));
    if (auto taken = std::get<TakeValue>((*spec)->take)({flag, args[++i]}, opts); !taken) {
      return std::unexpected(std::move(taken.error()));
    }
  }
  return given;
}

Taken checkRequiredOptions(Action action, const GivenOptions& given) {
  const ActionSpec* const row = rowOf(action);
  if (row == nullptr) return {};
  for (const std::string_view option : row->requires_options) {
    if (!option.empty() && !given.has(option)) return std::unexpected(std::format("{} requires {}", row->shown, option));
  }
  return {};
}

Taken checkTriggerSource(const GivenOptions& given) {
  if (given.has("--trigger") && given.has("--trigger-file")) {
    return std::unexpected("give either --trigger or --trigger-file, not both");
  }
  if (given.has("--trigger-line") && !given.has("--trigger-file")) {
    return std::unexpected("--trigger-line requires --trigger-file");
  }
  return {};
}

Taken checkPreTrigger(const GivenOptions& given) {
  std::vector<std::string_view> sizes;
  for (const std::string_view flag : {"--capture-ratio", "--pre-samples", "--pre-time"}) {
    if (given.has(flag)) sizes.push_back(flag);
  }
  if (sizes.size() < 2) return {};
  std::string list;
  for (size_t i = 0; i < sizes.size(); ++i) {
    if (i != 0) list += (i + 1 == sizes.size() ? " and " : ", ");
    list += sizes[i];
  }
  return std::unexpected(std::format("give at most one of --capture-ratio, --pre-samples and --pre-time ({} were given)", list));
}

Taken checkTrigger(const GivenOptions& given, const CliOptions& opts) {
  if (auto source = checkTriggerSource(given); !source) return source;
  const bool armed = given.has("--trigger") || given.has("--trigger-file");
  for (const std::string_view flag : {"--capture-ratio", "--pre-samples", "--pre-time", "--trigger-timeout"}) {
    if (given.has(flag) && !armed) return std::unexpected(std::format("{} requires --trigger or --trigger-file", flag));
  }
  if (auto pre = checkPreTrigger(given); !pre) return pre;
  if (!armed) return {};
  if (opts.trigger) {
    if (auto channels = checkTriggerChannels(opts.trigger->matches, opts.channels); !channels) return channels;
  }
  const auto sizes = triggerSizesOf(opts, windowSizeForCapture(armed, opts.sample_rate_milli_hz));
  if (!sizes) return std::unexpected(sizes.error());
  return {};
}

Taken takeLength(const GivenOptions& given, CliOptions& opts) {
  if (given.has("--samples") && given.has("--time")) {
    return std::unexpected("give either --samples or --time, not both (length of one capture)");
  }
  if (!given.has("--config")) {
    return std::unexpected("acquisition requires -c samplerate=RATE (for example -c samplerate=1m)");
  }
  if (!given.has("--channels")) return std::unexpected(std::format("{} requires --channels", shownAs(Action::Acquire)));
  if (!opts.time_ms) return {};
  const auto samples = samplesForDuration(*opts.time_ms, opts.sample_rate_milli_hz);
  if (!samples) return std::unexpected(samples.error());
  opts.total_samples = *samples;
  return {};
}

Taken checkDecoderOptions(const GivenOptions& given, const CliOptions& opts) {
  if (!opts.decoders.empty()) return {};
  if (!opts.annotation_classes.empty()) {
    return std::unexpected("--annotation-classes requires -P (there is no decoder to print)");
  }
  if (given.has("--trigger-file")) return {};
  for (const std::string_view flag : {"--decoder-plugin", "--decoder-script-dir"}) {
    if (given.has(flag)) return std::unexpected(std::format("{} requires -P (there is no decoder to run)", flag));
  }
  return {};
}

}

}

PreTriggerRequest preTriggerRequest(const TriggerOptions& trigger) {
  PreTriggerRequest pre;
  if (trigger.pre_samples.has_value()) {
    pre.kind = PreTriggerKind::kPreSamples;
    pre.pre_samples = *trigger.pre_samples;
  } else if (trigger.pre_time_ms.has_value()) {
    pre.kind = PreTriggerKind::kPreTime;
    pre.pre_time_ms = *trigger.pre_time_ms;
  } else {
    pre.kind = PreTriggerKind::kRatio;
    pre.ratio_percent = trigger.capture_ratio_percent;
  }
  return pre;
}

std::string_view usageText() { return kUsageText; }

std::expected<TriggerSizes, std::string> triggerSizesOf(const CliOptions& opts, uint32_t samples_per_window) {
  return sizeTriggerRange({opts.total_samples, opts.time_ms}, preTriggerRequest(opts.trigger.value_or(TriggerOptions{})),
                          opts.sample_rate_milli_hz, samples_per_window);
}

std::expected<CliOptions, std::string> parseArgs(std::span<const std::string_view> args,
    uint32_t hardware_threads) {
  using namespace args_detail;
  CliOptions opts;
  std::optional<Action> action;
  for (const std::string_view arg : args) {
    if (arg == "--help" || arg == "-h") {
      opts.action = Action::Help;
      return opts;
    }
    const ActionSpec* const asked = actionWithFlag(arg);
    if (asked == nullptr) continue;
    if (action) {
      return std::unexpected(std::format("give exactly one action: both {} and {} were given", shownAs(*action), arg));
    }
    action = asked->action;
  }
  if (!action) action = actionAskedByOption(args);
  opts.action = action.value_or(Action::Listen);
  if (opts.action == Action::Acquire) opts.clearing_workers = capture::defaultClearingWorkers(hardware_threads);

  const auto given = takeOptions(args, action, opts);
  if (!given) return std::unexpected(given.error());
  if (auto complete = checkRequiredOptions(opts.action, *given); !complete) return std::unexpected(complete.error());
  if (opts.action == Action::Open) {
    if (auto source = checkTriggerSource(*given); !source) return std::unexpected(source.error());
  }
  if (opts.action != Action::Acquire) return opts;

  if (!given->has("--pack-workers")) {
    const uint64_t bytes_per_second = acquisition::captureBytesPerSecond(
        static_cast<uint32_t>(std::popcount(opts.channel_mask)), opts.sample_rate_milli_hz);
    opts.pack_workers = acquisition::defaultPackWorkers(hardware_threads, bytes_per_second);
  }
  if (auto length = takeLength(*given, opts); !length) return std::unexpected(length.error());
  if (auto trigger = checkTrigger(*given, opts); !trigger) return std::unexpected(trigger.error());
  if (auto decoders = checkDecoderOptions(*given, opts); !decoders) return std::unexpected(decoders.error());
  return opts;
}

}
