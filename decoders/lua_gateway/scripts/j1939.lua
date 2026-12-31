-- SPDX-License-Identifier: MIT

local ROW_MESSAGES, ROW_FIELDS, ROW_JOINED, ROW_RESULTS, ROW_ERRORS = 0, 1, 2, 3, 4

local CLASS = {
  OTHER = 0, PROPRIETARY_A = 1, PROPRIETARY_B = 2,
  TO = 8, DATA = 9, TRANSFER = 10, NUMBER = 11, REQUESTED = 12, ACKNOWLEDGE = 13,
  VALUES = 24, FAULTS = 25, NO_FAULTS = 26, IDENTITY = 27, TEXT = 28,
  ABORT = 40, EXPECTED = 41, UNFINISHED = 42, NO_ANNOUNCEMENT = 43, WRONG_LENGTH = 44, DAMAGED = 45, NOT_J1939 = 46,
  FIRST_KNOWN = 64,
}

local U29, U30, U31, U32 = 2 ^ 29, 2 ^ 30, 2 ^ 31, 2 ^ 32

local PGN = {
  TORQUE_CONTROL = 0, ACKNOWLEDGE = 59392, REQUEST = 59904, TRANSFER_DATA = 60160, TRANSFER_CONTROL = 60416,
  ADDRESS_CLAIMED = 60928, PROPRIETARY_A = 61184, COMMANDED_ADDRESS = 65240, SOFTWARE = 65242, COMPONENT = 65259,
  VEHICLE = 65260, DATE = 65254, PROPRIETARY_A2 = 126720,
  FIRST_PROPRIETARY_B = 65280, LAST_PROPRIETARY_B = 65535, PAGE = 65536,
}

local NAMES = {
  { 0, "Torque or speed control" }, { 256, "Transmission control" }, { 1024, "External brake request" },
  { 51456, "Request 2" }, { 54272, "Security access" }, { 55040, "Memory data" }, { 55296, "Memory answer" },
  { 55552, "Memory request" }, { 56320, "Anti-theft status" }, { 56576, "Anti-theft request" }, { 57088,
  "Stop or start broadcast" },
  { 57344, "Cab message 1" }, { 59392, "Acknowledgment" }, { 59904, "Request" }, { 60160, "Transfer data" },
  { 60416, "Transfer control" }, { 60928, "Address claimed" }, { 61440, "Retarder" }, { 61441, "Brakes" },
  { 61442, "Transmission 1" }, { 61443, "Engine 2" }, { 61444, "Engine 1" }, { 61445, "Transmission 2" },
  { 61449, "Vehicle stability" }, { 65132, "Tachograph" }, { 65213, "Fan drive" }, { 65215, "Wheel speeds" },
  { 65217, "Vehicle distance in high resolution" }, { 65226, "Active faults" }, { 65227, "Previously active faults" },
  { 65228, "Clear previously active faults" }, { 65229, "Freeze frame" }, { 65230, "Diagnostic readiness" },
  { 65231, "Pending faults" }, { 65235, "Clear active faults" }, { 65236, "Emission faults" }, { 65240,
  "Commanded address" },
  { 65242, "Software identification" }, { 65247, "Engine 3" }, { 65248, "Vehicle distance" }, { 65249,
  "Retarder configuration" },
  { 65250, "Transmission configuration" }, { 65251, "Engine configuration" }, { 65253, "Engine hours" }, { 65254,
  "Time and date" },
  { 65255, "Vehicle hours" }, { 65256, "Direction and speed" }, { 65257, "Fuel consumption" }, { 65258,
  "Vehicle weight" },
  { 65259, "Component identification" }, { 65260, "Vehicle identification" }, { 65262, "Engine temperature" },
  { 65263, "Engine fluids" }, { 65264, "Power takeoff" }, { 65265, "Cruise control and vehicle speed" }, { 65266,
  "Fuel economy" },
  { 65267, "Vehicle position" }, { 65269, "Ambient conditions" }, { 65270, "Engine intake and exhaust" },
  { 65271, "Vehicle electrical power" }, { 65272, "Transmission fluids" }, { 65276, "Dash display" },
}
local TITLES, CLASS_OF = {}, {}
for i, entry in ipairs(NAMES) do
  TITLES[entry[1]] = entry[2]
  CLASS_OF[entry[1]] = CLASS.FIRST_KNOWN + i - 1
end

local DEGREES = "\194\176"
local CELSIUS = " " .. DEGREES .. "C"
local FINE = { 0.03125, -273 }

local SIGNALS = {
  [0] = { { "requested speed", 2, 2, 0.125, 0, " rpm" }, { "requested torque", 4, 1, 1, -125, " %" } },
  [61443] = { { "accelerator pedal", 2, 1, 0.4, 0, " %" }, { "engine load", 3, 1, 1, 0, " %" } },
  [61444] = { { "demanded torque", 2, 1, 1, -125, " %" }, { "torque", 3, 1, 1, -125, " %" },
              { "engine speed", 4, 2, 0.125, 0, " rpm" } },
  [61445] = { { "selected gear", 1, 1, 1, -125, "" }, { "current gear", 4, 1, 1, -125, "" } },
  [65132] = { { "vehicle speed", 7, 2, 1 / 256, 0, " km/h" } },
  [65217] = { { "total distance", 1, 4, 0.005, 0, " km" }, { "trip distance", 5, 4, 0.005, 0, " km" } },
  [65248] = { { "trip distance", 1, 4, 0.125, 0, " km" }, { "total distance", 5, 4, 0.125, 0, " km" } },
  [65253] = { { "engine hours", 1, 4, 0.05, 0, " h" } },
  [65257] = { { "trip fuel", 1, 4, 0.5, 0, " L" }, { "total fuel", 5, 4, 0.5, 0, " L" } },
  [65262] = { { "coolant", 1, 1, 1, -40, CELSIUS }, { "fuel", 2, 1, 1, -40, CELSIUS },
              { "oil", 3, 2, FINE[1], FINE[2], CELSIUS } },
  [65263] = { { "fuel pressure", 1, 1, 4, 0, " kPa" }, { "oil level", 3, 1, 0.4, 0, " %" },
              { "oil pressure", 4, 1, 4, 0, " kPa" }, { "coolant pressure", 7, 1, 2, 0, " kPa" },
              { "coolant level", 8, 1, 0.4, 0, " %" } },
  [65265] = { { "vehicle speed", 2, 2, 1 / 256, 0, " km/h" } },
  [65266] = { { "fuel rate", 1, 2, 0.05, 0, " L/h" }, { "fuel economy", 3, 2, 1 / 512, 0, " km/L" } },
  [65267] = { { "latitude", 1, 4, 1e-7, -210, DEGREES }, { "longitude", 5, 4, 1e-7, -210, DEGREES } },
  [65269] = { { "air pressure", 1, 1, 0.5, 0, " kPa" }, { "cab", 2, 2, FINE[1], FINE[2], CELSIUS },
              { "ambient air", 4, 2, FINE[1], FINE[2], CELSIUS }, { "intake air", 6, 1, 1, -40, CELSIUS } },
  [65270] = { { "boost pressure", 2, 1, 2, 0, " kPa" }, { "intake manifold", 3, 1, 1, -40, CELSIUS } },
  [65271] = { { "alternator", 3, 2, 0.05, 0, " V" }, { "battery", 5, 2, 0.05, 0, " V" },
              { "key switch", 7, 2, 0.05, 0, " V" } },
  [65272] = { { "oil", 5, 2, FINE[1], FINE[2], CELSIUS } },
  [65276] = { { "washer fluid", 1, 1, 0.4, 0, " %" }, { "fuel level", 2, 1, 0.4, 0, " %" } },
}

local FAULT_LISTS = { [65226] = true, [65227] = true, [65231] = true, [65236] = true }
local LAMPS = { "protect lamp", "amber lamp", "red lamp", "malfunction lamp" }
local FAILURES = {
  [0] = "above normal, most severe", "below normal, most severe", "erratic or incorrect", "voltage too high",
  "voltage too low", "current too low", "current too high", "mechanical system not responding",
  "abnormal frequency", "abnormal update rate", "abnormal rate of change", "cause not known", "bad device",
  "out of calibration", "special instructions", "above normal, least severe", "above normal, moderate",
  "below normal, least severe", "below normal, moderate", "received data in error", "data drifted high",
  "data drifted low", [31] = "condition exists",
}

local ABORTS = {
  "Already in other transfer", "Resources needed elsewhere", "Timeout", "Clear to send during transfer",
  "Too many retransmissions", "Unexpected data packet", "Wrong sequence number", "Duplicate sequence number",
  "Message too long",
}
local ACKNOWLEDGES = { [0] = "Yes", "No", "Access denied", "Cannot answer now" }

local MOST_BYTES_SHOWN = 32
local BYTES_OF_PACKET = 7
local EVERYBODY, NOBODY = 255, 254
local SECONDS_OF_LONGEST_FRAME = 0.02
local SECONDS_BETWEEN_PACKETS = 1.25

local floor, format, char, byte, concat = math.floor, string.format, string.char, string.byte, table.concat
local min = math.min

local function text_value(s) return { byte(s, 1, -1) } end
local function packets_text(count) return count == 1 and "1 packet" or count .. " packets" end

local function little_endian(bytes, first, count)
  local v = 0
  for i = first + count - 1, first, -1 do v = v * 256 + bytes[i] end
  return v
end

local function pgn_text(pgn)
  return TITLES[pgn] ~= nil and format("%d %s", pgn, TITLES[pgn]) or tostring(pgn)
end

local function hex_text(bytes)
  local shown = {}
  for i = 1, min(#bytes, MOST_BYTES_SHOWN) do shown[i] = format("%02X", bytes[i]) end
  local all = concat(shown, " ")
  return #bytes > MOST_BYTES_SHOWN and format("%s ... (%d bytes)", all, #bytes) or all
end

local function readable(bytes, first)
  local shown = {}
  for i = first, #bytes do
    local c = bytes[i]
    if c ~= 0 and c ~= 0xFF then shown[#shown + 1] = c >= 0x20 and c <= 0x7E and char(c) or "?" end
  end
  return concat(shown)
end

local function number_text(value, scale)
  if scale == 1e-7 then return format("%.7f", value) end
  if scale % 1 == 0 then return format("%.0f", value) end
  return format(scale >= 0.1 and "%.1f" or "%.2f", value)
end

local function values_text(pgn, bytes)
  local shown = {}
  for _, s in ipairs(SIGNALS[pgn] or {}) do
    local name, first, count, scale, offset, unit = s[1], s[2], s[3], s[4], s[5], s[6]
    if first + count - 1 <= #bytes and bytes[first + count - 1] <= 0xFA then
      shown[#shown + 1] = name .. " " .. number_text(little_endian(bytes, first, count) * scale + offset, scale) .. unit
    end
  end
  return #shown > 0 and concat(shown, ", ") or nil
end

local function date_text(bytes)
  for i = 1, 6 do
    if bytes[i] > 0xFA then return nil end
  end
  if bytes[4] == 0 or bytes[5] == 0 then return nil end
  return format("%04d-%02d-%02d %02d:%02d:%05.2f", 1985 + bytes[6], bytes[4], floor((bytes[5] + 3) / 4), bytes[3],
      bytes[2],
                bytes[1] / 4)
end

local function lamps_text(status)
  local on = {}
  for i = 4, 1, -1 do
    if floor(status / 4 ^ (i - 1)) % 4 == 1 then on[#on + 1] = LAMPS[i] end
  end
  return #on > 0 and concat(on, ", ") .. " on" or "lamps off"
end

local function faults_of(bytes)
  local found = {}
  for at = 3, #bytes - 3, 4 do
    local suspect = bytes[at] + bytes[at + 1] * 256 + floor(bytes[at + 2] / 32) * 65536
    local failure, count = bytes[at + 2] % 32, bytes[at + 3] % 128
    if (suspect ~= 0 or failure ~= 0) and suspect ~= 0x7FFFF then
      local why = FAILURES[failure] or "reserved"
      found[#found + 1] = format("SPN %d FMI %d %s%s", suspect, failure, why, count < 127 and " x" .. count or "")
    end
  end
  return found
end

local function name_text(bytes, first)
  local low, high = little_endian(bytes, first, 4), little_endian(bytes, first + 4, 4)
  return format("manufacturer %d, serial %d, function %d, system %d, industry %d", floor(low / 2 ^ 21), low % 2 ^ 21,
                floor(high / 256) % 256, floor(high / 2 ^ 17) % 128, floor(high / 2 ^ 28) % 8)
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, BEGIN, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.DAMAGED
  local longest_silence = SECONDS_BETWEEN_PACKETS * sig.facts.sample_rate_millihertz / 1000

  local frame_begin, frame_end, header = nil, 0, 0
  local bytes, begins, ends = {}, {}, {}
  local sessions = {}
  local last_begin = nil

  local function whole(row, cls, value) emit(frame_begin, frame_end, row, cls, value or 0) end
  local function words(first, last, cls, s) emit(begins[first], ends[last], ROW_FIELDS, cls, text_value(s)) end
  local function all_data()
    if #bytes > 0 then words(1, #bytes, CLASS.DATA, hex_text(bytes)) end
  end
  local function long_enough(message, least)
    if #message >= least then return true end
    whole(ROW_ERRORS, CLASS.WRONG_LENGTH, #message + least * U32)
    return false
  end

  local function class_of(pgn)
    if pgn == PGN.PROPRIETARY_A or pgn == PGN.PROPRIETARY_A2 then return CLASS.PROPRIETARY_A end
    local in_page = pgn % PGN.PAGE
    if pgn < 2 * PGN.PAGE and in_page >= PGN.FIRST_PROPRIETARY_B and in_page <= PGN.LAST_PROPRIETARY_B then
      return CLASS.PROPRIETARY_B
    end
    return CLASS_OF[pgn] or CLASS.OTHER
  end
  local function title(row, pgn, source)
    local cls = class_of(pgn)
    whole(row, cls, cls == CLASS.OTHER and text_value(format("%d from %d", pgn, source)) or source)
  end

  local function results(pgn, message, source)
    if FAULT_LISTS[pgn] then
      if not long_enough(message, 2) then return end
      local found = faults_of(message)
      if #found == 0 then
        whole(ROW_RESULTS, CLASS.NO_FAULTS, text_value(lamps_text(message[1])))
      else
        whole(ROW_RESULTS, CLASS.FAULTS, text_value(lamps_text(message[1]) .. ": " .. concat(found, "; ")))
      end
    elseif pgn == PGN.ADDRESS_CLAIMED then
      if not long_enough(message, 8) then return end
      local taken = source == NOBODY and "no address free" or "address " .. source
      whole(ROW_RESULTS, CLASS.IDENTITY, text_value(taken .. ": " .. name_text(message, 1)))
    elseif pgn == PGN.COMMANDED_ADDRESS then
      if not long_enough(message, 9) then return end
      whole(ROW_RESULTS, CLASS.IDENTITY, text_value("take address " .. message[9] .. ": " .. name_text(message, 1)))
    elseif pgn == PGN.COMPONENT or pgn == PGN.VEHICLE then
      whole(ROW_RESULTS, CLASS.TEXT, text_value('"' .. readable(message, 1) .. '"'))
    elseif pgn == PGN.SOFTWARE then
      whole(ROW_RESULTS, CLASS.TEXT, text_value('"' .. readable(message, 2) .. '"'))
    elseif pgn == PGN.DATE then
      if not long_enough(message, 6) then return end
      local text = date_text(message)
      if text ~= nil then whole(ROW_RESULTS, CLASS.VALUES, text_value(text)) end
    else
      local text = values_text(pgn, message)
      if text ~= nil then whole(ROW_RESULTS, CLASS.VALUES, text_value(text)) end
    end
  end

  local function give_up(key)
    local s = sessions[key]
    if s == nil then return end
    sessions[key] = nil
    if s.done then return end
    whole(ROW_ERRORS, CLASS.UNFINISHED, text_value(format("%d of %s", s.received, packets_text(s.packets))))
  end
  local function drop_silent(longest)
    local silent = {}
    for key, s in pairs(sessions) do
      if frame_begin - s.latest > longest then silent[#silent + 1] = key end
    end
    table.sort(silent)
    for _, key in ipairs(silent) do give_up(key) end
  end

  local function transfer_control(source, destination)
    if not long_enough(bytes, 8) then
      all_data()
      return
    end
    local control, pgn = bytes[1], little_endian(bytes, 6, 3)
    local own, others = source * 256 + destination, destination * 256 + source
    local text
    if control == 16 or control == 32 then
      local size, packets = little_endian(bytes, 2, 2), bytes[4]
      text = format("%s, %d bytes in %s", control == 16 and "Request to send" or "Announcement to all", size,
                    packets_text(packets))
      give_up(own)
      if packets ~= floor((size + BYTES_OF_PACKET - 1) / BYTES_OF_PACKET) or packets == 0 then
        whole(ROW_ERRORS, CLASS.WRONG_LENGTH, packets * BYTES_OF_PACKET + size * U32)
      else
        sessions[own] = { pgn = pgn, size = size, packets = packets, received = 0, expected = 1, data = {},
            latest = frame_end }
      end
    elseif control == 17 then
      text = bytes[2] == 0 and "Wait" or format("Clear to send, %s from %d on", packets_text(bytes[2]), bytes[3])
      local s = sessions[others]
      if s ~= nil then
        s.latest = frame_end
        if bytes[2] > 0 then s.expected = bytes[3] end
      end
    elseif control == 19 then
      text = format("Received, %d bytes", little_endian(bytes, 2, 2))
      sessions[others] = nil
    elseif control == 255 then
      local reason = ABORTS[bytes[2]] or "Reason " .. bytes[2]
      text = "Abort"
      whole(ROW_ERRORS, CLASS.ABORT, text_value(reason))
      sessions[own], sessions[others] = nil, nil
    else
      text = "Control " .. control
    end
    words(1, 5, CLASS.TRANSFER, text)
    words(6, 8, CLASS.REQUESTED, pgn_text(pgn))
  end

  local function transfer_data(source, destination)
    if not long_enough(bytes, 2) then return end
    emit(begins[1], ends[1], ROW_FIELDS, CLASS.NUMBER, bytes[1])
    local key = source * 256 + destination
    local s = sessions[key]
    if s == nil then
      whole(ROW_ERRORS, CLASS.NO_ANNOUNCEMENT)
      return
    end
    local number = bytes[1]
    if s.done then
      s.latest = frame_end
      return
    end
    if number ~= s.expected then whole(ROW_ERRORS, CLASS.EXPECTED, s.expected) end
    s.expected, s.latest = number + 1, frame_end
    if number < 1 or number > s.packets then return end
    if s.data[number] == nil then s.received = s.received + 1 end
    local packet = {}
    for i = 2, #bytes do packet[i - 1] = bytes[i] end
    s.data[number] = packet
    if s.received < s.packets then
      if number == s.packets and destination == EVERYBODY then give_up(key) end
      return
    end
    s.done = true
    if destination == EVERYBODY then sessions[key] = nil end
    local message = {}
    for i = 1, s.packets do
      for k = 1, BYTES_OF_PACKET do
        if #message < s.size and s.data[i][k] ~= nil then message[#message + 1] = s.data[i][k] end
      end
    end
    title(ROW_JOINED, s.pgn, source)
    results(s.pgn, message, source)
  end

  local function frame()
    drop_silent(longest_silence)
    local id = header % U29
    if floor(header / U30) % 8 ~= 2 then
      whole(ROW_ERRORS, CLASS.NOT_J1939, id)
      return
    end
    local source, specific, group = id % 256, floor(id / 256) % 256, floor(id / 65536) % 256
    local page = floor(id / 2 ^ 24) % 4
    local to_one = group < 240
    local pgn = page * 65536 + group * 256 + (to_one and 0 or specific)
    title(ROW_MESSAGES, pgn, source)
    if to_one then
      emit(frame_begin, begins[0], ROW_FIELDS, CLASS.TO,
           text_value(specific == EVERYBODY and "all" or tostring(specific)))
    end
    if pgn == PGN.TRANSFER_CONTROL then
      transfer_control(source, specific)
    elseif pgn == PGN.TRANSFER_DATA then
      transfer_data(source, specific)
    elseif pgn == PGN.REQUEST then
      if long_enough(bytes, 3) then words(1, 3, CLASS.REQUESTED, pgn_text(little_endian(bytes, 1, 3))) end
    elseif pgn == PGN.ACKNOWLEDGE then
      if long_enough(bytes, 8) then
        words(1, 1, CLASS.ACKNOWLEDGE, ACKNOWLEDGES[bytes[1]] or tostring(bytes[1]))
        words(6, 8, CLASS.REQUESTED, pgn_text(little_endian(bytes, 6, 3)))
      end
    else
      all_data()
      results(pgn, bytes, source)
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      frame_begin, header = b, value
      bytes, begins, ends = {}, {}, {}
      begins[0] = e
    elseif kind == DATA then
      local n = #bytes + 1
      bytes[n], begins[n], ends[n] = value, b, e
    elseif kind == BOUNDARY and frame_begin ~= nil then
      frame_end = e
      if flags % (2 * DAMAGED) >= DAMAGED then
        whole(ROW_ERRORS, CLASS.DAMAGED)
      else
        frame()
      end
      last_begin, frame_begin = b, nil
    end
    sig.settle(frame_begin or b)
  end
  if last_begin ~= nil then
    frame_begin = last_begin
    drop_silent(-math.huge)
  end
end

local IN_MESSAGES, IN_FIELDS, IN_RESULTS, IN_ERRORS = { ROW_MESSAGES }, { ROW_FIELDS }, { ROW_RESULTS }, { ROW_ERRORS }
local IN_BOTH = { ROW_MESSAGES, ROW_JOINED }

local classes = {
  { id = CLASS.OTHER, name = "PGN", format = "text", role = "address", rows = IN_BOTH },
  { id = CLASS.PROPRIETARY_A, name = "Proprietary A from", format = "decimal", role = "address", rows = IN_BOTH },
  { id = CLASS.PROPRIETARY_B, name = "Proprietary B from", format = "decimal", role = "address", rows = IN_BOTH },
  { id = CLASS.TO, name = "To", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.DATA, name = "Data", format = "text", role = "data", rows = IN_FIELDS },
  { id = CLASS.TRANSFER, name = "Transfer", format = "text", role = "control", rows = IN_FIELDS },
  { id = CLASS.NUMBER, name = "Packet", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS.REQUESTED, name = "PGN", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.ACKNOWLEDGE, name = "Answer", format = "text", role = "control", rows = IN_FIELDS },
  { id = CLASS.VALUES, name = "Values", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.FAULTS, name = "Faults", format = "text", role = "error", rows = IN_RESULTS },
  { id = CLASS.NO_FAULTS, name = "No faults", format = "text", role = "ok", rows = IN_RESULTS },
  { id = CLASS.IDENTITY, name = "Device", format = "text", role = "info", rows = IN_RESULTS },
  { id = CLASS.TEXT, name = "Text", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.ABORT, name = "Transfer aborted", format = "text", role = "error", rows = IN_ERRORS },
  { id = CLASS.EXPECTED, name = "Expected packet", format = "decimal", role = "error", rows = IN_ERRORS },
  { id = CLASS.UNFINISHED, name = "Transfer not finished", format = "text", role = "error", rows = IN_ERRORS },
  { id = CLASS.NO_ANNOUNCEMENT, name = "No announcement seen", role = "error", rows = IN_ERRORS },
  { id = CLASS.WRONG_LENGTH, name = "Wrong length", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
  { id = CLASS.DAMAGED, name = "Damaged frame", role = "error", rows = IN_ERRORS },
  { id = CLASS.NOT_J1939, name = "Not J1939 ID", format = "hex", hex_digits = 3, role = "info", rows = IN_ERRORS },
}
for i, entry in ipairs(NAMES) do
  classes[#classes + 1] = { id = CLASS.FIRST_KNOWN + i - 1, name = entry[2] .. " from", format = "decimal",
                            role = "address", rows = IN_BOTH }
end

decoder {
  name = "j1939",
  display = "J1939",
  version = "0.6.0",
  protocols = { "can" },
  inputs = {
    { name = "in", description = "CAN frames", type = "packets", width = 8, display = "Input" },
  },
  classes = classes,
  rows = {
    { id = ROW_MESSAGES, name = "Messages" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_JOINED, name = "Joined messages" }, { id = ROW_RESULTS, name = "Results" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_FRAME) end,
  decode = decode,
}
