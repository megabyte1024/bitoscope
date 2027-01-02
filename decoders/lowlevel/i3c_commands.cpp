/*
 * SPDX-License-Identifier: MIT
 */

#include "i3c_commands.h"

#include <algorithm>
#include <array>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr auto kCommands = std::to_array<I3cCommand>({
    {0x00, "ENEC"},     {0x01, "DISEC"},     {0x02, "ENTAS0"},         {0x03, "ENTAS1"},    {0x04, "ENTAS2"},
    {0x05, "ENTAS3"},   {0x06, "RSTDAA"},    {0x07, "ENTDAA"},         {0x08, "DEFTGTS"},   {0x09, "SETMWL"},
    {0x0A, "SETMRL"},   {0x0B, "ENTTM"},     {0x0C, "SETBUSCON"},      {0x12, "ENDXFER", true},
    {0x20, "ENTHDR0"},  {0x21, "ENTHDR1"},   {0x22, "ENTHDR2"},        {0x23, "ENTHDR3"},   {0x24, "ENTHDR4"},
    {0x25, "ENTHDR5"},  {0x26, "ENTHDR6"},   {0x27, "ENTHDR7"},        {0x28, "SETXTIME", true},
    {0x29, "SETAASA"},  {0x2A, "RSTACT", true}, {0x2B, "DEFGRPA"},     {0x2C, "RSTGRPA"},   {0x2D, "MLANE", true},
    {0x80, "ENEC"},     {0x81, "DISEC"},     {0x82, "ENTAS0"},         {0x83, "ENTAS1"},    {0x84, "ENTAS2"},
    {0x85, "ENTAS3"},   {0x86, "RSTDAA"},    {0x87, "SETDASA"},        {0x88, "SETNEWDA"},  {0x89, "SETMWL"},
    {0x8A, "SETMRL"},   {0x8B, "GETMWL"},    {0x8C, "GETMRL"},         {0x8D, "GETPID"},    {0x8E, "GETBCR"},
    {0x8F, "GETDCR"},   {0x90, "GETSTATUS"}, {0x91, "GETACCCR"},       {0x92, "ENDXFER"},   {0x93, "SETBRGTGT"},
    {0x94, "GETMXDS"},  {0x95, "GETCAPS"},   {0x96, "SETROUTE"},       {0x97, "D2DXFER"},   {0x98, "SETXTIME"},
    {0x99, "GETXTIME"}, {0x9A, "RSTACT"},    {0x9B, "SETGRPA"},        {0x9C, "RSTGRPA"},   {0x9D, "MLANE"},
});

static_assert(std::ranges::is_sorted(kCommands, {}, &I3cCommand::code));

}

std::span<const I3cCommand> i3cCommands() { return kCommands; }

const I3cCommand* findI3cCommand(uint8_t code) {
  const auto found = std::ranges::lower_bound(kCommands, code, {}, &I3cCommand::code);
  return found != kCommands.end() && found->code == code ? &*found : nullptr;
}

bool isVendorI3cCommand(uint8_t code) { return (code >= 0x61 && code <= 0x7F) || (code >= 0xE0 && code <= 0xFE); }

}
