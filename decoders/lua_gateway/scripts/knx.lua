-- SPDX-License-Identifier: MIT

local ROW_TELEGRAMS, ROW_FIELDS, ROW_ACKNOWLEDGE, ROW_TRANSCEIVER, ROW_ERRORS = 0, 1, 2, 3, 4

local CLASS = {
  CONNECT = 64, DISCONNECT = 65, TRANSPORT_ACK = 66, TRANSPORT_NACK = 67, UNKNOWN_COMMAND = 68,
  UNKNOWN_TRANSPORT = 69, OTHER_FORMAT = 70, POLL_REQUEST = 71, WRONG_CHECK_TELEGRAM = 72,

  CONTROL = 80, PRIORITY = 81, REPEATED = 85, EXTENDED_CONTROL = 86, SOURCE = 87, GROUP_ADDRESS = 88,
  INDIVIDUAL_DESTINATION = 89, HOP_COUNT = 90, LENGTH = 91, POLL_ADDRESS = 92, POLL_COUNT = 93,
  TRANSPORT_CONTROL = 94, SEQUENCE = 95, APCI = 96, SMALL_DATA = 97, BYTE_COUNT = 98, CHANNEL = 99,
  MEMORY_ADDRESS = 100, NEW_ADDRESS = 101, DATA = 102, CHECK = 103, POLL_DATA = 104, POLL_FILL = 105,

  ACK = 112, NACK = 113, BUSY = 114, NACK_BUSY = 115, POSITIVE = 116, NEGATIVE = 117,

  RESET = 120, STATE = 121, FRAME_STATE = 122,

  WRONG_CHECK = 128, CUT = 129, DAMAGED = 130, NO_ACKNOWLEDGE = 131, REFUSED_NACK = 132, REFUSED_BUSY = 133,
  REFUSED_BOTH = 134, TRANSMISSION_FAILED = 135, LENGTH_ESCAPE = 136, WRONG_LENGTH = 137, UNKNOWN_BYTE = 138,
}

local SMALL, COUNT, CHANNEL, NEW_ADDRESS = 1, 2, 3, 4

local COMMANDS = {
  { 0x000, "GroupValue_Read" },
  { 0x040, "GroupValue_Response", SMALL },
  { 0x080, "GroupValue_Write", SMALL },
  { 0x0C0, "IndividualAddress_Write", NEW_ADDRESS },
  { 0x100, "IndividualAddress_Read" },
  { 0x140, "IndividualAddress_Response" },
  { 0x180, "ADC_Read", CHANNEL },
  { 0x1C0, "ADC_Response", CHANNEL },
  { 0x200, "Memory_Read", COUNT },
  { 0x240, "Memory_Response", COUNT },
  { 0x280, "Memory_Write", COUNT },
  { 0x2C0, "UserMemory_Read" },
  { 0x2C1, "UserMemory_Response" },
  { 0x2C2, "UserMemory_Write" },
  { 0x2C3, "UserMemoryBit_Write" },
  { 0x2C4, "UserManufacturerInfo_Read" },
  { 0x2C5, "UserManufacturerInfo_Response" },
  { 0x300, "DeviceDescriptor_Read" },
  { 0x340, "DeviceDescriptor_Response" },
  { 0x380, "Restart" },
  { 0x3D0, "MemoryBit_Write" },
  { 0x3D1, "Authorize_Request" },
  { 0x3D2, "Authorize_Response" },
  { 0x3D3, "Key_Write" },
  { 0x3D4, "Key_Response" },
  { 0x3D5, "PropertyValue_Read" },
  { 0x3D6, "PropertyValue_Response" },
  { 0x3D7, "PropertyValue_Write" },
  { 0x3D8, "PropertyDescription_Read" },
  { 0x3D9, "PropertyDescription_Response" },
  { 0x3DC, "IndividualAddressSerialNumber_Read" },
  { 0x3DD, "IndividualAddressSerialNumber_Response" },
  { 0x3DE, "IndividualAddressSerialNumber_Write" },
  { 0x3E0, "DomainAddress_Write" },
  { 0x3E1, "DomainAddress_Read" },
  { 0x3E2, "DomainAddress_Response" },
}

local PAYLOAD_BYTES = { [SMALL] = 0, [COUNT] = 2, [CHANNEL] = 0, [NEW_ADDRESS] = 2 }
local PRIORITIES = { [0] = "System priority", "Normal priority", "Urgent priority", "Low priority" }
local PRIORITY_OF_BITS = { [0] = 0, 1, 2, 3 }
local ACKNOWLEDGES = {
  [0xCC] = { CLASS.ACK },
  [0x0C] = { CLASS.NACK, CLASS.REFUSED_NACK },
  [0xC0] = { CLASS.BUSY, CLASS.REFUSED_BUSY },
  [0x00] = { CLASS.NACK_BUSY, CLASS.REFUSED_BOTH },
}

local STANDARD_MASK, STANDARD, EXTENDED, POLL = 0xD3, 0x90, 0x10, 0xF0
local POLL_LENGTH, STANDARD_OVERHEAD, EXTENDED_OVERHEAD, LENGTH_ESCAPE = 7, 8, 9, 255
local FILL = 0xFE

local BUS_BIT_RATE = 9600
local BITS_OF_PAUSE_THAT_CUTS = 13
local BITS_OF_ACKNOWLEDGE_WINDOW = 30
local BITS_OF_LATEST_RESULT = 4000

local floor, ceil, format = math.floor, math.ceil, string.format
local band, rshift, bxor = bit.band, bit.rshift, bit.bxor

local function text_value(text) return { string.byte(text, 1, -1) } end

local function device_text(a) return format("%d.%d.%d", rshift(a, 12), band(rshift(a, 8), 15), a % 256) end

local GROUP_FORMS = {
  ["three-level"] = function(a) return format("%d/%d/%d", rshift(a, 11), band(rshift(a, 8), 7), a % 256) end,
  ["two-level"] = function(a) return format("%d/%d", rshift(a, 11), a % 2048) end,
  free = function(a)
    if a < 1000 then return tostring(a) end
    return format("%d'%03d", floor(a / 1000), a % 1000)
  end,
}

local function hex_bytes(bytes, from, to)
  local parts = {}
  for i = from, to do parts[#parts + 1] = format("%02X", bytes[i].v) end
  return table.concat(parts, " ")
end

local function word_of(bytes, i) return bytes[i].v * 256 + bytes[i + 1].v end

local function plural(n, what) return format("%d %s%s", n, what, n == 1 and "" or "s") end

local command_of_code, class_of_code = {}, {}
for index, command in ipairs(COMMANDS) do
  command_of_code[command[1]], class_of_code[command[1]] = command, index - 1
end

local function lookup(code)
  if command_of_code[code] then return command_of_code[code], class_of_code[code] end
  local base = band(code, 0x3C0)
  if base ~= 0x2C0 and base ~= 0x3C0 and command_of_code[base] then return command_of_code[base], class_of_code[base] end
end

local function layout_of(bytes)
  local control = bytes[1].v
  if control == POLL then return { poll = true } end
  local extended = band(control, STANDARD_MASK) == EXTENDED
  local layout = { extended = extended, source = extended and 3 or 2 }
  local address_byte = extended and 2 or 6
  layout.to_group = bytes[address_byte].v >= 128
  layout.hops = band(rshift(bytes[address_byte].v, 4), 7)
  layout.format = extended and bytes[2].v % 16 or 0
  layout.length = extended and bytes[7].v or bytes[6].v % 16
  layout.body = extended and 8 or 7
  return layout
end

local function transport_of(bytes, layout)
  local tpci = bytes[layout.body].v
  local upper = rshift(tpci, 6)
  local sequence = band(rshift(tpci, 2), 15)
  if upper >= 2 then
    local plain = layout.to_group or layout.length > 0
    if not plain and tpci == 0x80 then return { CLASS.CONNECT } end
    if not plain and tpci == 0x81 then return { CLASS.DISCONNECT } end
    if not plain and upper == 3 and tpci % 4 >= 2 then
      return { tpci % 4 == 2 and CLASS.TRANSPORT_ACK or CLASS.TRANSPORT_NACK, sequence = sequence }
    end
    return { CLASS.UNKNOWN_TRANSPORT }
  end
  if layout.length == 0 then return nil end
  local code = (tpci % 4) * 256 + bytes[layout.body + 1].v
  local command, class = lookup(code)
  local found = { class or CLASS.UNKNOWN_COMMAND, command = command, code = code, low = code % 64 }
  if upper == 1 then found.sequence = sequence end
  found.payload = command and command[3]
  if found.payload and layout.length - 1 < PAYLOAD_BYTES[found.payload] then found.payload = nil end
  if found.payload == SMALL and layout.length > 1 then found.payload = nil end
  return found
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED
  local group_text = GROUP_FORMS[sig.facts.options.group_address]
  local bus_bit = sig.facts.sample_rate_millihertz / 1000 / BUS_BIT_RATE
  local cut_pause = BITS_OF_PAUSE_THAT_CUTS * bus_bit
  local window = floor(BITS_OF_ACKNOWLEDGE_WINDOW * bus_bit)

  local synced = false
  local held = {}
  local waiting = nil
  local poll = nil
  local seen_acknowledge = false
  local last_end, uart_bit = nil, 0

  local function field(first, last, class, value) emit(first.b, last.e, ROW_FIELDS, class, value or 0) end
  local function fault(b, e, class, value) emit(b, e, ROW_ERRORS, class, value or 0) end

  local function destination_text(layout, address)
    if not layout.to_group then return device_text(address) end
    if address == 0 then return "broadcast" end
    return group_text(address)
  end

  local function end_wait(next_begin)
    if waiting and waiting.expects and seen_acknowledge then
      fault(waiting.from, math.min(waiting.from + window, next_begin), CLASS.NO_ACKNOWLEDGE)
    end
    waiting = nil
  end

  local function telegram_text(bytes, layout, found)
    local address = word_of(bytes, layout.source + 2)
    local text = format("%s to %s", device_text(word_of(bytes, layout.source)), destination_text(layout, address))
    if not found then return text end
    if layout.format ~= 0 then
      return format("%s to 0x%04X, EFF %d", device_text(word_of(bytes, layout.source)), address, layout.format)
    end
    local class = found[1]
    if found.sequence then text = format("%s, sequence %d", text, found.sequence) end
    if class == CLASS.UNKNOWN_TRANSPORT then return format("%s, TPCI 0x%02X", text, bytes[layout.body].v) end
    if not found.code then return text end
    local first, last = layout.body + 2, #bytes - 1
    if class == CLASS.UNKNOWN_COMMAND then text = format("%s, APCI 0x%03X", text, found.code) end
    if found.payload == SMALL then return format("%s = %02X", text, found.low) end
    if found.payload == COUNT then
      text = format("%s, %s at 0x%04X", text, plural(found.low, "byte"), word_of(bytes, first))
      first = first + 2
    elseif found.payload == CHANNEL then
      text = format("%s, channel %d", text, found.low)
    elseif found.payload == NEW_ADDRESS then
      return format("%s = %s", text, device_text(word_of(bytes, first)))
    end
    if first > last then return text end
    return format("%s = %s", text, hex_bytes(bytes, first, last))
  end

  local function application_fields(bytes, layout, found)
    local at = layout.body + 1
    field(bytes[at], bytes[at], CLASS.APCI, found.command and found.command[1] or found.code)
    if found.payload == SMALL then field(bytes[at], bytes[at], CLASS.SMALL_DATA, found.low) end
    if found.payload == COUNT then field(bytes[at], bytes[at], CLASS.BYTE_COUNT, found.low) end
    if found.payload == CHANNEL then field(bytes[at], bytes[at], CLASS.CHANNEL, found.low) end
    at = at + 1
    if found.payload == COUNT or found.payload == NEW_ADDRESS then
      local class = found.payload == COUNT and CLASS.MEMORY_ADDRESS or CLASS.NEW_ADDRESS
      field(bytes[at], bytes[at + 1], class, word_of(bytes, at))
      at = at + 2
    end
    for i = at, #bytes - 1 do field(bytes[i], bytes[i], CLASS.DATA, bytes[i].v) end
  end

  local function show_fields(bytes, layout, found)
    local function one(i, class, value) field(bytes[i], bytes[i], class, value) end
    local control = bytes[1].v
    one(1, CLASS.CONTROL, control)
    local priority = PRIORITY_OF_BITS[band(rshift(control, 2), 3)]
    one(1, CLASS.PRIORITY + priority)
    if band(control, 0x20) == 0 and not layout.poll then one(1, CLASS.REPEATED) end
    if layout.extended then
      one(2, CLASS.EXTENDED_CONTROL, bytes[2].v)
      one(2, CLASS.HOP_COUNT, layout.hops)
    end
    local source = layout.poll and 2 or layout.source
    field(bytes[source], bytes[source + 1], CLASS.SOURCE, word_of(bytes, source))
    if layout.poll then
      field(bytes[4], bytes[5], CLASS.POLL_ADDRESS, word_of(bytes, 4))
      one(6, CLASS.POLL_COUNT, bytes[6].v % 16)
    else
      local class = layout.to_group and CLASS.GROUP_ADDRESS or CLASS.INDIVIDUAL_DESTINATION
      field(bytes[source + 2], bytes[source + 3], class, word_of(bytes, source + 2))
      if layout.extended then
        one(7, CLASS.LENGTH, layout.length)
      else
        one(6, CLASS.HOP_COUNT, layout.hops)
        one(6, CLASS.LENGTH, layout.length)
      end
      if layout.format == 0 then
        one(layout.body, CLASS.TRANSPORT_CONTROL, bytes[layout.body].v)
        if found.sequence then one(layout.body, CLASS.SEQUENCE, found.sequence) end
        if found.code then application_fields(bytes, layout, found) end
      else
        for i = layout.body, #bytes - 1 do one(i, CLASS.DATA, bytes[i].v) end
      end
    end
    one(#bytes, CLASS.CHECK, bytes[#bytes].v)
  end

  local function poll_text(bytes)
    return format("%s to %s, %s", device_text(word_of(bytes, 2)), group_text(word_of(bytes, 4)),
                  plural(bytes[6].v % 16, "slot"))
  end

  local function finish()
    local bytes = held
    held = {}
    local sum = 0
    for i = 1, #bytes do sum = bxor(sum, bytes[i].v) end
    local right = sum == 0xFF
    local first, last = bytes[1], bytes[#bytes]
    local layout = layout_of(bytes)
    local found
    if not layout.poll then
      if layout.format ~= 0 then
        found = { CLASS.OTHER_FORMAT }
      else
        found = transport_of(bytes, layout)
        if not found then
          fault(first.b, last.e, CLASS.WRONG_LENGTH, layout.length)
          return
        end
      end
    end
    local class, text
    if layout.poll then
      class, text = right and CLASS.POLL_REQUEST or CLASS.WRONG_CHECK_TELEGRAM, poll_text(bytes)
    else
      class, text = found[1], telegram_text(bytes, layout, found)
      if not right then
        class, text = CLASS.WRONG_CHECK_TELEGRAM, telegram_text(bytes, layout, nil)
      end
      if band(first.v, 0x20) == 0 then text = text .. ", repeated" end
    end
    emit(first.b, last.e, ROW_TELEGRAMS, class, text_value(text))
    show_fields(bytes, layout, found)
    if not right then fault(last.b, last.e, CLASS.WRONG_CHECK, last.v) end
    local from = floor(last.e + 2 * uart_bit)
    if layout.poll then
      local count = bytes[6].v % 16
      if right and count > 0 then poll = count end
    else
      waiting = { from = from, expects = right }
    end
  end

  local function expected_length()
    local control, count = held[1].v, #held
    if control == POLL then return POLL_LENGTH end
    if band(control, STANDARD_MASK) == STANDARD then
      return count >= 6 and held[6].v % 16 + STANDARD_OVERHEAD or nil
    end
    return count >= 7 and held[7].v + EXTENDED_OVERHEAD or nil
  end

  local function take(item)
    held[#held + 1] = item
    if #held == 7 and band(held[1].v, STANDARD_MASK) == EXTENDED and item.v == LENGTH_ESCAPE then
      fault(item.b, item.e, CLASS.LENGTH_ESCAPE)
      held, synced = {}, false
      return
    end
    if expected_length() == #held then finish() end
  end

  local function service(b, e, value)
    local function transceiver(class, shown) emit(b, e, ROW_TRANSCEIVER, class, shown or 0) end
    if value == 0x8B then
      emit(b, e, ROW_ACKNOWLEDGE, CLASS.POSITIVE, 0)
      waiting = nil
    elseif value == 0x0B then
      emit(b, e, ROW_ACKNOWLEDGE, CLASS.NEGATIVE, 0)
      fault(b, e, CLASS.TRANSMISSION_FAILED)
      waiting = nil
    elseif value == 0x03 then
      transceiver(CLASS.RESET)
    elseif value % 8 == 7 then
      transceiver(CLASS.STATE, value)
    elseif band(value, 0x17) == 0x13 then
      transceiver(CLASS.FRAME_STATE, value)
    else
      return false
    end
    return true
  end

  local function starts_telegram(value)
    return band(value, STANDARD_MASK) == STANDARD or band(value, STANDARD_MASK) == EXTENDED or value == POLL
  end

  local function new_item(b, e, value)
    if starts_telegram(value) then
      end_wait(b)
      take({ b = b, e = e, v = value })
    elseif not service(b, e, value) and not ACKNOWLEDGES[value] then
      fault(b, e, CLASS.UNKNOWN_BYTE, value)
      held, synced = {}, false
      waiting = nil
    end
  end

  local function end_telegram()
    local cut = #held > 0
    if cut then
      fault(held[1].b, held[#held].e, CLASS.CUT)
      held = {}
    end
    poll = nil
    return cut
  end

  local function data_item(b, e, value, damaged)
    local pause = b - (last_end and last_end + 3 * uart_bit or uart_bit)
    local paused = pause > cut_pause
    if paused then synced = not end_telegram() or starts_telegram(value) end
    if waiting and pause > window then end_wait(b) end
    if damaged then
      local seen = synced or #held > 0
      if seen then fault(b, e, CLASS.DAMAGED, value) end
      held, poll, synced, waiting = {}, nil, false, seen and { expects = false } or nil
      return
    end
    if waiting and paused and ACKNOWLEDGES[value] then
      local shown = ACKNOWLEDGES[value]
      emit(b, e, ROW_ACKNOWLEDGE, shown[1], 0)
      if shown[2] then fault(b, e, shown[2]) end
      seen_acknowledge, waiting, synced = true, nil, true
      return
    end
    if poll then
      field({ b = b }, { e = e }, value == FILL and CLASS.POLL_FILL or CLASS.POLL_DATA, value)
      poll = poll > 1 and poll - 1 or nil
    elseif #held > 0 then
      take({ b = b, e = e, v = value })
    elseif synced then
      new_item(b, e, value)
    end
  end

  local function wait_limit()
    if #held > 0 or poll then return floor(last_end + (2 + 11) * uart_bit + cut_pause) + 1 end
    if waiting and waiting.from then return waiting.from + window + floor(11 * uart_bit) + 1 end
  end

  local function settle_at()
    if held[1] then return held[1].b end
    if waiting and waiting.expects and seen_acknowledge then return waiting.from end
    return last_end
  end

  while true do
    local b, e, kind, value, flags = input.next(wait_limit())
    if b == nil then break end
    if kind == SILENCE then
      end_telegram()
      end_wait(math.huge)
    else
      if kind == DATA then
        uart_bit = (e - b) / 8
        data_item(b, e, value, band(flags, DAMAGED) ~= 0)
      elseif kind == BOUNDARY then
        if band(flags, DAMAGED) ~= 0 then
          held, poll, synced = {}, nil, false
        else
          end_telegram()
          synced = false
        end
      end
      last_end = e
    end
    sig.settle(settle_at())
  end
end

local classes = {}
local function class(row, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end

for index, command in ipairs(COMMANDS) do class(ROW_TELEGRAMS, index - 1, command[2], "text", "data") end
class(ROW_TELEGRAMS, CLASS.CONNECT, "Connect", "text", "control")
class(ROW_TELEGRAMS, CLASS.DISCONNECT, "Disconnect", "text", "control")
class(ROW_TELEGRAMS, CLASS.TRANSPORT_ACK, "Transport ACK", "text", "ok")
class(ROW_TELEGRAMS, CLASS.TRANSPORT_NACK, "Transport NACK", "text", "error")
class(ROW_TELEGRAMS, CLASS.UNKNOWN_COMMAND, "Unknown command", "text", "data")
class(ROW_TELEGRAMS, CLASS.UNKNOWN_TRANSPORT, "Unknown transport control", "text", "control")
class(ROW_TELEGRAMS, CLASS.OTHER_FORMAT, "Other frame format", "text", "data")
class(ROW_TELEGRAMS, CLASS.POLL_REQUEST, "Poll data request", "text", "control")
class(ROW_TELEGRAMS, CLASS.WRONG_CHECK_TELEGRAM, "Telegram with wrong check", "text", "error")

class(ROW_FIELDS, CLASS.CONTROL, "Control", "hex", "start", 2)
for bits = 0, 3 do class(ROW_FIELDS, CLASS.PRIORITY + bits, PRIORITIES[bits], nil, "control") end
class(ROW_FIELDS, CLASS.REPEATED, "Repeated telegram", nil, "info")
class(ROW_FIELDS, CLASS.EXTENDED_CONTROL, "Extended control", "hex", "control", 2)
class(ROW_FIELDS, CLASS.SOURCE, "Source", "hex", "address", 4)
class(ROW_FIELDS, CLASS.GROUP_ADDRESS, "Group address", "hex", "address", 4)
class(ROW_FIELDS, CLASS.INDIVIDUAL_DESTINATION, "Individual destination", "hex", "address", 4)
class(ROW_FIELDS, CLASS.HOP_COUNT, "Hop count", "decimal", "control")
class(ROW_FIELDS, CLASS.LENGTH, "Length", "decimal", "control")
class(ROW_FIELDS, CLASS.POLL_ADDRESS, "Poll address", "hex", "address", 4)
class(ROW_FIELDS, CLASS.POLL_COUNT, "Number of poll data", "decimal", "control")
class(ROW_FIELDS, CLASS.TRANSPORT_CONTROL, "Transport control", "hex", "control", 2)
class(ROW_FIELDS, CLASS.SEQUENCE, "Sequence number", "decimal", "control")
class(ROW_FIELDS, CLASS.APCI, "APCI", "hex", "control", 3)
class(ROW_FIELDS, CLASS.SMALL_DATA, "Data of 6 bits", "hex", "data", 2)
class(ROW_FIELDS, CLASS.BYTE_COUNT, "Byte count", "decimal", "data")
class(ROW_FIELDS, CLASS.CHANNEL, "Channel", "decimal", "data")
class(ROW_FIELDS, CLASS.MEMORY_ADDRESS, "Memory address", "hex", "address", 4)
class(ROW_FIELDS, CLASS.NEW_ADDRESS, "New address", "hex", "address", 4)
class(ROW_FIELDS, CLASS.DATA, "Data", "hex", "data", 2)
class(ROW_FIELDS, CLASS.CHECK, "Check octet", "hex", "control", 2)
class(ROW_FIELDS, CLASS.POLL_DATA, "Poll data", "hex", "data", 2)
class(ROW_FIELDS, CLASS.POLL_FILL, "Poll data fill", nil, "info")

class(ROW_ACKNOWLEDGE, CLASS.ACK, "ACK", nil, "ok")
class(ROW_ACKNOWLEDGE, CLASS.NACK, "NACK", nil, "error")
class(ROW_ACKNOWLEDGE, CLASS.BUSY, "BUSY", nil, "error")
class(ROW_ACKNOWLEDGE, CLASS.NACK_BUSY, "NACK and BUSY", nil, "error")
class(ROW_ACKNOWLEDGE, CLASS.POSITIVE, "Positive confirmation", nil, "ok")
class(ROW_ACKNOWLEDGE, CLASS.NEGATIVE, "Negative confirmation", nil, "error")

class(ROW_TRANSCEIVER, CLASS.RESET, "Reset indication", nil, "info")
class(ROW_TRANSCEIVER, CLASS.STATE, "State indication", "hex", "info", 2)
class(ROW_TRANSCEIVER, CLASS.FRAME_STATE, "Frame state", "hex", "info", 2)

class(ROW_ERRORS, CLASS.WRONG_CHECK, "Wrong check octet", "hex", "error", 2)
class(ROW_ERRORS, CLASS.CUT, "Telegram cut", nil, "error")
class(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.NO_ACKNOWLEDGE, "No acknowledge", nil, "error")
class(ROW_ERRORS, CLASS.REFUSED_NACK, "Refused with NACK", nil, "error")
class(ROW_ERRORS, CLASS.REFUSED_BUSY, "Refused with BUSY", nil, "error")
class(ROW_ERRORS, CLASS.REFUSED_BOTH, "Refused with NACK and BUSY", nil, "error")
class(ROW_ERRORS, CLASS.TRANSMISSION_FAILED, "Transmission failed", nil, "error")
class(ROW_ERRORS, CLASS.LENGTH_ESCAPE, "Length escape", nil, "error")
class(ROW_ERRORS, CLASS.WRONG_LENGTH, "Wrong length", "decimal", "error")
class(ROW_ERRORS, CLASS.UNKNOWN_BYTE, "Unknown byte", "hex", "error", 2)
table.sort(classes, function(a, z) return a.id < z.id end)

decoder {
  name = "knx",
  display = "KNX TP",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of KNX line", type = "words", width = 8, display = "Input" },
  },
  options = {
    { name = "group_address", description = "form of group addresses", display = "Group address", type = "string",
      default_value = "three-level",
      allowed_values = { { value = "three-level", display = "Three levels" }, { value = "two-level", display = "Two levels" },
                         { value = "free", display = "Free" } } },
  },
  classes = classes,
  rows = {
    { id = ROW_TELEGRAMS, name = "Telegrams" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_ACKNOWLEDGE, name = "Acknowledge" }, { id = ROW_TRANSCEIVER, name = "Transceiver" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts)
    return ceil(BITS_OF_LATEST_RESULT * facts.sample_rate_millihertz / 1000 / BUS_BIT_RATE)
  end,
  decode = decode,
}
