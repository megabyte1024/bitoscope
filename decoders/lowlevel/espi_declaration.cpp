/*
 * SPDX-License-Identifier: MIT
 */

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

namespace {

struct Kind {
  uint32_t cls;
  std::string_view name;
  AnnotationRole role;
  ValueFormat format = ValueFormat::none;
  uint32_t digits = 0;
};

constexpr auto kDecimal = ValueFormat::decimal;
constexpr auto kHex = ValueFormat::hex;

constexpr std::array<std::string_view, NativeEspi::kCommands> kCommandNames{"PUT_PC",
                                                                            "GET_PC",
                                                                            "PUT_NP",
                                                                            "GET_NP",
                                                                            "PUT_VWIRE",
                                                                            "GET_VWIRE",
                                                                            "PUT_OOB",
                                                                            "GET_OOB",
                                                                            "PUT_FLASH_C",
                                                                            "GET_FLASH_NP",
                                                                            "PUT_FLASH_NP",
                                                                            "GET_FLASH_C",
                                                                            "GET_CONFIGURATION",
                                                                            "SET_CONFIGURATION",
                                                                            "GET_STATUS",
                                                                            "PUT_IORD_SHORT",
                                                                            "PUT_IOWR_SHORT",
                                                                            "PUT_MEMRD32_SHORT",
                                                                            "PUT_MEMWR32_SHORT",
                                                                            "RESET"};
constexpr uint32_t kFirstShortCommand = 15;
constexpr uint32_t kResetCommandIndex = 19;

constexpr std::array<Kind, 40> kFieldKinds{{
    {NativeEspi::kClassAccept, "ACCEPT, waits", AnnotationRole::ok, kDecimal},
    {NativeEspi::kClassDefer, "DEFER, waits", AnnotationRole::control, kDecimal},
    {NativeEspi::kClassNonFatal, "NON_FATAL_ERROR, waits", AnnotationRole::error, kDecimal},
    {NativeEspi::kClassFatal, "FATAL_ERROR, waits", AnnotationRole::error, kDecimal},
    {NativeEspi::kClassNoResponse, "NO_RESPONSE, waits", AnnotationRole::error, kDecimal},
    {NativeEspi::kClassMemoryRead32, "Memory read 32", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMemoryRead64, "Memory read 64", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMemoryWrite32, "Memory write 32", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMemoryWrite64, "Memory write 64", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMessage, "Message", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMessageData, "Message with data", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassCompletion, "Completion", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassCompletionData, "Completion with data", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassCompletionFailed, "Unsuccessful completion", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassOobMessage, "OOB message", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassFlashRead, "Flash read", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassFlashWrite, "Flash write", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassFlashErase, "Flash erase", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassRpmcFirst, "RPMC OP1", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassRpmcSecond, "RPMC OP2", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassTag, "Tag", AnnotationRole::control, kDecimal},
    {NativeEspi::kClassLength, "Length", AnnotationRole::control, kDecimal},
    {NativeEspi::kClassAddress16, "Address", AnnotationRole::address, kHex, 4},
    {NativeEspi::kClassAddress32, "Address", AnnotationRole::address, kHex, 8},
    {NativeEspi::kClassAddress64, "Address", AnnotationRole::address, kHex, 16},
    {NativeEspi::kClassData, "Data", AnnotationRole::data, kHex, 2},
    {NativeEspi::kClassMessageCode, "Message code", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassMessageBytes, "Message specific", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassWireCount, "Virtual wire count", AnnotationRole::control, kDecimal},
    {NativeEspi::kClassWireIndex, "Virtual wire index", AnnotationRole::address, kHex, 2},
    {NativeEspi::kClassWireData, "Virtual wire data", AnnotationRole::data, kHex, 2},
    {NativeEspi::kClassStatus, "Status register", AnnotationRole::control, kHex, 4},
    {NativeEspi::kClassCrc, "CRC", AnnotationRole::control, kHex, 2},
    {NativeEspi::kClassTar, "TAR", AnnotationRole::control},
    {NativeEspi::kClassRegisterAddress, "Register", AnnotationRole::address, kHex, 4},
    {NativeEspi::kClassDeviceId, "Device identification", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassGeneral, "General capabilities", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel0, "Channel 0 capabilities", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel1, "Channel 1 capabilities", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel2, "Channel 2 capabilities", AnnotationRole::data, kHex, 8},
}};

constexpr std::array<Kind, 6> kMoreRegisterKinds{{
    {NativeEspi::kClassChannel3, "Channel 3 capabilities", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel3Second, "Channel 3 capabilities 2", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel3Third, "Channel 3 capabilities 3", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassChannel3Fourth, "Channel 3 capabilities 4", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassPlatformRegister, "Platform register", AnnotationRole::data, kHex, 8},
    {NativeEspi::kClassReservedRegister, "Reserved register", AnnotationRole::data, kHex, 8},
}};

constexpr std::array<Kind, 3> kUnknownKinds{{
    {NativeEspi::kClassUnknownResponse, "Unknown response", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassUnknownCommand, "Unknown command", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassUnknownCycleType, "Unknown cycle type", AnnotationRole::error, kHex, 2},
}};

constexpr std::array<Kind, 7> kErrorKinds{{
    {NativeEspi::kClassWrongCommandCrc, "Wrong CRC of command", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassWrongResponseCrc, "Wrong CRC of response", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassTransactionCut, "Transaction cut", AnnotationRole::error},
    {NativeEspi::kClassLinesMissing, "Quad I/O without IO2 and IO3", AnnotationRole::error},
    {NativeEspi::kClassErrorFatal, "Fatal error", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassErrorNonFatal, "Non-fatal error", AnnotationRole::error, kHex, 2},
    {NativeEspi::kClassErrorNoResponse, "No response", AnnotationRole::error, kHex, 2},
}};

struct SystemWire {
  uint32_t index;
  uint32_t bit;
  std::string_view name;
};

constexpr std::array<SystemWire, 20> kSystemWires{{
    {2, 0, "SLP_S3#"},       {2, 1, "SLP_S4#"},     {2, 2, "SLP_S5#"},
    {3, 0, "SUS_STAT#"},     {3, 1, "PLTRST#"},     {3, 2, "OOB_RST_WARN"},
    {4, 0, "OOB_RST_ACK"},   {4, 2, "WAKE#"},       {4, 3, "PME#"},
    {5, 0, "TARGET_BOOT_LOAD_DONE"},               {5, 1, "ERROR_FATAL"},
    {5, 2, "ERROR_NONFATAL"}, {5, 3, "TARGET_BOOT_LOAD_STATUS"},
    {6, 0, "SCI#"},          {6, 1, "SMI#"},        {6, 2, "RCIN#"},
    {6, 3, "HOST_RST_ACK"},  {7, 0, "HOST_RST_WARN"}, {7, 1, "SMIOUT#"},
    {7, 2, "NMIOUT#"},
}};

constexpr std::array<Kind, 3> kOtherWireKinds{{
    {NativeEspi::kClassIrqHigh, "IRQ high", AnnotationRole::data, kDecimal},
    {NativeEspi::kClassIrqLow, "IRQ low", AnnotationRole::data, kDecimal},
    {NativeEspi::kClassOtherWire, "Virtual wire", AnnotationRole::data, kHex, 4},
}};

constexpr std::array<Kind, 4> kBusKinds{{
    {NativeEspi::kClassAlertIo, "Alert on IO1", AnnotationRole::start},
    {NativeEspi::kClassAlertPin, "Alert on ALERT", AnnotationRole::start},
    {NativeEspi::kClassResetAsserted, "Reset asserted", AnnotationRole::control},
    {NativeEspi::kClassResetReleased, "Reset released", AnnotationRole::control},
}};

void add(DecoderDeclaration& d, const Kind& k, std::vector<uint32_t> rows) {
  d.classes.push_back({.id = k.cls,
                       .name = std::string(k.name),
                       .format = k.format,
                       .hexDigits = k.digits,
                       .role = k.role,
                       .rows = std::move(rows)});
}

void declareClasses(DecoderDeclaration& d) {
  for (uint32_t i = 0; i < kCommandNames.size(); ++i) {
    const bool sized = i >= kFirstShortCommand && i < kResetCommandIndex;
    add(d, {NativeEspi::kClassCommand + i, kCommandNames[i], AnnotationRole::start, sized ? kDecimal : ValueFormat::none},
        {NativeEspi::kRowFields});
    const ValueFormat words = i == kResetCommandIndex ? ValueFormat::none : ValueFormat::text;
    add(d, {NativeEspi::kClassTransaction + i, kCommandNames[i], AnnotationRole::data, words},
        {NativeEspi::kRowTransactions});
  }
  for (const Kind& k : kFieldKinds) add(d, k, {NativeEspi::kRowFields});
  for (const Kind& k : kMoreRegisterKinds) add(d, k, {NativeEspi::kRowFields});
  for (const Kind& k : kUnknownKinds) add(d, k, {NativeEspi::kRowFields, NativeEspi::kRowErrors});
  for (const Kind& k : kErrorKinds) add(d, k, {NativeEspi::kRowErrors});
  for (const SystemWire& w : kSystemWires) {
    add(d, {NativeEspi::systemWireClass(w.index, w.bit), w.name, AnnotationRole::data, kDecimal}, {NativeEspi::kRowWires});
  }
  for (const Kind& k : kOtherWireKinds) add(d, k, {NativeEspi::kRowWires});
  add(d, {NativeEspi::kClassPostCode, "POST code", AnnotationRole::data, kHex, 2}, {NativeEspi::kRowPost});
  add(d, {NativeEspi::kClassStatusWords, "Status", AnnotationRole::data, ValueFormat::text}, {NativeEspi::kRowStatus});
  for (const Kind& k : kBusKinds) add(d, k, {NativeEspi::kRowBus});
}

}

DecoderDeclaration NativeEspi::declaration() const {
  DecoderDeclaration d;
  d.name = "espi";
  d.display = "eSPI";
  d.version = "0.6.0";
  d.channels = {{.name = "cs", .description = "chip select", .display = "CS"},
                {.name = "clk", .description = "clock", .display = "CLK"},
                {.name = "io0", .description = "data, from controller in single mode", .display = "IO0"},
                {.name = "io1", .description = "data, from target in single mode", .display = "IO1"},
                {.name = "io2", .description = "data of quad mode", .optional = true, .display = "IO2"},
                {.name = "io3", .description = "data of quad mode", .optional = true, .display = "IO3"},
                {.name = "alert", .description = "request of target", .optional = true, .display = "ALERT"},
                {.name = "reset", .description = "reset of interface", .optional = true, .display = "RESET"}};
  d.options = {{.name = "io_mode",
                .description = "I/O mode at start of capture",
                .defaultValue = "auto",
                .allowedValues = {"auto", "single", "dual", "quad"},
                .display = "I/O mode"}};
  declareClasses(d);
  d.rows = {{kRowFields, "Fields"},          {kRowTransactions, "Transactions"},
            {kRowWires, "Virtual wires"},    {kRowPost, "POST codes"},
            {kRowStatus, "Status register"}, {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  return d;
}

}
