-- SPDX-License-Identifier: MIT

local ROW_FRAMES, ROW_FIELDS, ROW_METER, ROW_VALUES, ROW_ERRORS = 0, 1, 2, 3, 4

local CLASS = {
  ACK = 0, SND_NKE = 1, SND_UD = 2, REQ_UD1 = 3, REQ_UD2 = 4, RSP_UD = 5, SELECTION = 6, APPLICATION_RESET = 7,
  BAUD_RATE = 8, APPLICATION_ERROR = 9, ALARM = 10, UNKNOWN_FRAME = 11, WRONG_CHECK_FRAME = 12,

  LENGTH = 16, CONTROL = 17, FCB = 18, FCV = 19, ACD = 20, DFC = 21, ADDRESS = 22, CONTROL_INFORMATION = 23,
  SUBCODE = 24, DIF = 25, DIFE = 26, VIF = 27, VIFE = 28, UNIT_TEXT = 29, DATA = 30, CHECKSUM = 31,

  IDENTIFICATION = 40, MANUFACTURER = 41, VERSION = 42, MEDIUM = 43, ACCESS = 44, STATUS = 45, SIGNATURE = 46,
  ENCRYPTION = 47,

  WRONG_CHECKSUM = 200, WRONG_STOP = 201, LENGTHS_DIFFER = 202, LENGTH_TOO_SMALL = 203, WRONG_SECOND_START = 204,
  UNKNOWN_START = 205, DAMAGED = 206, CUT = 207, NO_ANSWER = 208, RECORD_CUT = 209, TOO_MANY_EXTENSIONS = 210,
  RESERVED_DATA = 211,
}

local FRAME_NAMES = {
  "ACK", "SND_NKE", "SND_UD", "REQ_UD1", "REQ_UD2", "RSP_UD", "Selection", "Application reset", "Set baud rate",
  "Application error", "Alarm status", "Unknown C field", "Frame with wrong checksum",
}

local QUANTITIES = {
  "Energy", "Volume", "Mass", "On time", "Operating time", "Power", "Volume flow", "Mass flow", "Flow temperature",
  "Return temperature", "Temperature difference", "External temperature", "Pressure", "Date", "Date and time",
  "HCA units", "Averaging duration", "Actuality duration", "Fabrication number", "Enhanced identification",
  "Bus address", "Credit", "Debit", "Access number", "Medium", "Manufacturer", "Parameter set", "Model version",
  "Hardware version", "Firmware version", "Software version", "Customer location", "Customer", "Access code user",
  "Access code operator", "Access code system operator", "Access code developer", "Password", "Error flags",
  "Error mask", "Digital output", "Digital input", "Baud rate", "Response delay time", "Retry", "Dimensionless",
  "Voltage", "Current", "Reset counter", "Cumulation counter", "Control signal", "Day of week", "Week number",
  "Time point of day change", "State of parameter activation", "Special supplier information",
  "Date and time of battery change", "Counter", "Any value", "Value in plain text unit",
  "Manufacturer specific value", "Other value", "Manufacturer data", "More records follow",
  "Global readout request", "Encrypted data",
}
local VALUE_BASE = 64
local CLASS_OF_QUANTITY = {}
for i, name in ipairs(QUANTITIES) do CLASS_OF_QUANTITY[name] = VALUE_BASE + i - 1 end

local TIME_UNITS = { [0] = "s", "min", "h", "days" }

local function numbered(names, first, list)
  for i, name in ipairs(list) do names[first + i - 1] = name end
  return names
end

local PRIMARY = {}
local function range(first, count, quantity, unit, exponent, form)
  for n = 0, count - 1 do
    PRIMARY[first + n] = { quantity, unit = unit, exp = exponent + n, form = form }
  end
end
range(0x00, 8, "Energy", "kWh", -6)
range(0x08, 8, "Energy", "MJ", -6)
range(0x10, 8, "Volume", "m3", -6)
range(0x18, 8, "Mass", "kg", -3)
range(0x28, 8, "Power", "W", -3)
range(0x30, 8, "Power", "kJ/h", -3)
range(0x38, 8, "Volume flow", "m3/h", -6)
range(0x40, 8, "Volume flow", "m3/min", -7)
range(0x48, 8, "Volume flow", "m3/s", -9)
range(0x50, 8, "Mass flow", "kg/h", -3)
range(0x58, 4, "Flow temperature", "C", -3)
range(0x5C, 4, "Return temperature", "C", -3)
range(0x60, 4, "Temperature difference", "K", -3)
range(0x64, 4, "External temperature", "C", -3)
range(0x68, 4, "Pressure", "bar", -3)
for n = 0, 3 do
  local unit = TIME_UNITS[n]
  PRIMARY[0x20 + n] = { "On time", unit = unit, exp = 0 }
  PRIMARY[0x24 + n] = { "Operating time", unit = unit, exp = 0 }
  PRIMARY[0x70 + n] = { "Averaging duration", unit = unit, exp = 0 }
  PRIMARY[0x74 + n] = { "Actuality duration", unit = unit, exp = 0 }
end
PRIMARY[0x6C] = { "Date", exp = 0, form = "date" }
PRIMARY[0x6D] = { "Date and time", exp = 0, form = "datetime" }
PRIMARY[0x6E] = { "HCA units", exp = 0 }
PRIMARY[0x78] = { "Fabrication number", exp = 0, form = "plain" }
PRIMARY[0x79] = { "Enhanced identification", exp = 0, form = "plain" }
PRIMARY[0x7A] = { "Bus address", exp = 0, form = "plain" }
PRIMARY[0x7E] = { "Any value", exp = 0 }

local FD = {}
for n = 0, 3 do
  FD[n] = { "Credit", exp = n - 3 }
  FD[4 + n] = { "Debit", exp = n - 3 }
end
local FD_NAMES = numbered({}, 0x08, {
  "Access number", "Medium", "Manufacturer", "Parameter set", "Model version", "Hardware version",
  "Firmware version", "Software version", "Customer location", "Customer", "Access code user",
  "Access code operator", "Access code system operator", "Access code developer", "Password", "Error flags",
  "Error mask",
})
for code, quantity in pairs(FD_NAMES) do FD[code] = { quantity, exp = 0 } end
FD[0x17].form, FD[0x18].form = "hex", "hex"
FD[0x1A] = { "Digital output", exp = 0, form = "hex" }
FD[0x1B] = { "Digital input", exp = 0, form = "hex" }
FD[0x1C] = { "Baud rate", unit = "baud", exp = 0 }
FD[0x1D] = { "Response delay time", unit = "bit times", exp = 0 }
FD[0x1E] = { "Retry", exp = 0 }
FD[0x3A] = { "Dimensionless", exp = 0 }
for n = 0, 15 do
  FD[0x40 + n] = { "Voltage", unit = "V", exp = n - 9 }
  FD[0x50 + n] = { "Current", unit = "A", exp = n - 12 }
end
local FD_SINGLE = numbered({}, 0x60, {
  "Reset counter", "Cumulation counter", "Control signal", "Day of week", "Week number",
  "Time point of day change", "State of parameter activation", "Special supplier information",
})
for code, quantity in pairs(FD_SINGLE) do FD[code] = { quantity, exp = 0 } end
FD[0x70] = { "Date and time of battery change", exp = 0, form = "datetime" }

local FB = {}
local function fb(first, count, quantity, unit, exponent)
  for n = 0, count - 1 do FB[first + n] = { quantity, unit = unit, exp = exponent + n } end
end
fb(0x00, 2, "Energy", "MWh", -1)
fb(0x08, 2, "Energy", "GJ", -1)
fb(0x10, 2, "Volume", "m3", 2)
fb(0x18, 2, "Mass", "t", 2)
fb(0x21, 1, "Volume", "cubic feet", -1)
fb(0x22, 1, "Volume", "US gal", -1)
fb(0x23, 1, "Volume", "US gal", 0)
fb(0x24, 1, "Volume flow", "US gal/min", -3)
fb(0x25, 1, "Volume flow", "US gal/min", 0)
fb(0x26, 1, "Volume flow", "US gal/h", 0)
fb(0x28, 2, "Power", "MW", -1)
fb(0x30, 2, "Power", "GJ/h", -1)
fb(0x58, 4, "Flow temperature", "F", -3)
fb(0x5C, 4, "Return temperature", "F", -3)
fb(0x60, 4, "Temperature difference", "F", -3)
fb(0x64, 4, "External temperature", "F", -3)

local FUNCTIONS = { [0] = "", ", maximum", ", minimum", ", error value" }

local VIFE_NAMES = numbered({}, 0x20, {
  "per second", "per minute", "per hour", "per day", "per week", "per month", "per year", "per revolution",
  "per input pulse on channel 0", "per input pulse on channel 1", "per output pulse on channel 0",
  "per output pulse on channel 1", "per liter", "per m3", "per kg", "per K", "per kWh", "per GJ", "per kW",
  "per K and liter", "per V", "per A", "times s", "times s per V", "times s per A", "start date",
  "uncorrected unit", "positive only", "negative only",
})
local RECORD_ERRORS = numbered({}, 0x01, {
  "too many DIFE", "storage number not implemented", "unit number not implemented", "tariff number not implemented",
  "function not implemented", "data class not implemented", "data size not implemented",
})
numbered(RECORD_ERRORS, 0x0B, {
  "too many VIFE", "illegal VIF group", "illegal VIF exponent", "VIF and DIF do not match", "unimplemented action",
})
numbered(RECORD_ERRORS, 0x15, { "no data available", "data overflow", "data underflow", "data error" })
numbered(RECORD_ERRORS, 0x1C, { "premature end of record" })
local ACTIONS = numbered({}, 0x00, {
  "write", "add value", "subtract value", "set bits", "AND", "toggle bits", "clear bits", "clear", "add entry",
  "delete entry",
})
numbered(ACTIONS, 0x0B, { "freeze data", "add to readout list", "delete from readout list" })
local APPLICATION_ERRORS = {
  [0] = "unspecified error", "unimplemented CI field", "buffer too long, truncated", "too many records",
  "premature end of record", "more than 10 DIFE", "more than 10 VIFE", "reserved error", "application busy",
  "too many readouts",
}
local MEDIA = numbered({}, 0x00, {
  "Other", "Oil", "Electricity", "Gas", "Heat, outlet", "Steam", "Warm water", "Water", "Heat cost allocator",
  "Compressed air", "Cooling, outlet", "Cooling, inlet", "Heat, inlet", "Heat and cooling", "Bus system",
  "Unknown medium", "Irrigation water", "Water data logger", "Gas data logger", "Gas converter", "Calorific value",
  "Hot water", "Cold water", "Dual water", "Pressure", "A/D converter", "Smoke alarm", "Room sensor", "Gas detector",
  "Carbon monoxide alarm", "Heat alarm", "Sensor", "Breaker", "Valve",
})
numbered(MEDIA, 0x25, { "Customer unit" })
numbered(MEDIA, 0x28, { "Waste water", "Garbage", "Carbon dioxide" })
numbered(MEDIA, 0x31, { "Communication controller", "Unidirectional repeater", "Bidirectional repeater" })
numbered(MEDIA, 0x36, { "Radio converter, system side", "Radio converter, meter side", "Wired adapter" })
local FIXED_MEDIA = {
  [0] = "Other", "Oil", "Electricity", "Gas", "Heat", "Steam", "Hot water", "Water", "Heat cost allocator",
  "Reserved", "Gas", "Heat", "Hot water", "Water", "Heat cost allocator", "Reserved",
}
local FIXED_UNITS = {
  { "Energy", "Wh" }, { "Energy", "kWh" }, { "Energy", "MWh" }, { "Energy", "kJ" }, { "Energy", "MJ" },
  { "Energy", "GJ" }, { "Power", "W" }, { "Power", "kW" }, { "Power", "MW" }, { "Power", "kJ/h" },
  { "Power", "MJ/h" }, { "Power", "GJ/h" }, { "Volume", "ml" }, { "Volume", "l" }, { "Volume", "m3" },
  { "Volume flow", "ml/h" }, { "Volume flow", "l/h" }, { "Volume flow", "m3/h" },
}
local HISTORIC_UNIT = 0x3E

local BAUD_RATES = { "300", "600", "1'200", "2'400", "4'800", "9'600", "19'200", "38'400" }
local MANUFACTURER_DATA, MORE_RECORDS_FOLLOW, IDLE_FILLER, GLOBAL_READOUT = 0x0F, 0x1F, 0x2F, 0x7F
local DATA_BYTES = { [0] = 0, 1, 2, 3, 4, 4, 6, 8, 0, 1, 2, 3, 4, nil, 6 }
local SINGLE, SHORT_START, LONG_START, STOP = 0xE5, 0x10, 0x68, 0x16
local SELECTION_ADDRESS, NO_REPLY_ADDRESS = 253, 255
local MOST_EXTENSIONS = 10

local UART_BITS_OF_CHARACTER_END = 3
local BITS_OF_STOP = 2
local BITS_OF_PAUSE_THAT_CUTS = 22
local BITS_OF_ANSWER_WINDOW = 330
local SECONDS_OF_ANSWER_WINDOW = 0.05
local BITS_OF_LATEST_RESULT = 3200
local LOWEST_BIT_RATE = 300

local floor, ceil, format = math.floor, math.ceil, string.format
local band, rshift = bit.band, bit.rshift

local function text_value(text) return { string.byte(text, 1, -1) } end

local function grouped(whole)
  local parts = {}
  local head = (#whole - 1) % 3 + 1
  parts[1] = whole:sub(1, head)
  for i = head + 1, #whole, 3 do parts[#parts + 1] = whole:sub(i, i + 2) end
  return table.concat(parts, "'")
end

local function scaled(number, exponent)
  local sign, digits = number:match("^(%-?)(%d+)$")
  local whole, part = digits, ""
  if exponent >= 0 then
    if digits ~= "0" then whole = digits .. string.rep("0", exponent) end
  else
    local places = -exponent
    if #digits <= places then digits = string.rep("0", places + 1 - #digits) .. digits end
    whole, part = digits:sub(1, #digits - places), "." .. digits:sub(#digits - places + 1)
  end
  return sign .. grouped(whole) .. part
end

local function decimal_of(le)
  local digits = { 0 }
  for i = #le, 1, -1 do
    local carry = le[i]
    for d = 1, #digits do
      local value = digits[d] * 256 + carry
      digits[d], carry = value % 10, floor(value / 10)
    end
    while carry > 0 do
      digits[#digits + 1], carry = carry % 10, floor(carry / 10)
    end
  end
  return string.reverse(table.concat(digits))
end

local function signed_of(le)
  if #le == 0 or le[#le] < 128 then return decimal_of(le) end
  local negated, carry = {}, 1
  for i = 1, #le do
    local value = 255 - le[i] + carry
    negated[i], carry = value % 256, floor(value / 256)
  end
  return "-" .. decimal_of(negated)
end

local function hex_digits(le)
  local parts = {}
  for i = #le, 1, -1 do parts[#parts + 1] = format("%02X", le[i]) end
  return table.concat(parts)
end

local function bcd_of(le)
  local text = hex_digits(le)
  if not text:match("^%d+$") then return nil, text end
  return (text:gsub("^0+(%d)", "%1")), text
end

local function real_of(le)
  local sign = le[4] >= 128 and "-" or ""
  local exponent = le[4] % 128 * 2 + floor(le[3] / 128)
  local fraction = le[3] % 128 * 65536 + le[2] * 256 + le[1]
  if exponent == 255 then return nil, fraction == 0 and sign .. "infinity" or "not a number" end
  local value = exponent == 0 and fraction * 2 ^ -149 or (fraction + 8388608) * 2 ^ (exponent - 150)
  local first, rest, power = format("%.6e", value):match("^(%d)%.(%d+)e([+-]%d+)$")
  local digits, shift = first .. rest, tonumber(power) - 6
  while #digits > 1 and digits:sub(-1) == "0" do digits, shift = digits:sub(1, -2), shift + 1 end
  if digits == "0" then return "0", 0 end
  return sign .. digits, shift
end

local function characters(le)
  local parts = {}
  for i = #le, 1, -1 do parts[#parts + 1] = (le[i] >= 32 and le[i] < 127) and string.char(le[i]) or "." end
  return table.concat(parts)
end

local function bytes_text(bytes)
  local parts = {}
  for i = 1, #bytes do parts[i] = format("%02X", bytes[i]) end
  return table.concat(parts, " ")
end

local function date_text(le)
  local day, month = le[1] % 32, le[2] % 16
  local year = floor(le[1] / 32) + floor(le[2] / 16) * 8
  return format("%04d-%02d-%02d", 2000 + year, month, day)
end

local function date_time_text(le)
  local minute, hour, day, month = le[1] % 64, le[2] % 32, le[3] % 32, le[4] % 16
  local century = floor(le[2] / 32) % 4
  local year = floor(le[3] / 32) + floor(le[4] / 16) * 8 + (century > 0 and 1900 + 100 * century or 2000)
  local text = format("%04d-%02d-%02d %02d:%02d", year, month, day, hour, minute)
  if le[1] >= 128 then text = text .. ", invalid" end
  if le[2] >= 128 then text = text .. ", summer time" end
  return text
end

local function manufacturer_text(code)
  local letters = {}
  for i = 1, 3 do
    local letter = band(rshift(code, 15 - 5 * i), 31)
    if letter < 1 or letter > 26 then return format("0x%04X", code) end
    letters[i] = string.char(64 + letter)
  end
  return table.concat(letters)
end

local function flagged(value, names)
  local text = format("0x%02X", value)
  for _, entry in ipairs(names) do
    if band(value, entry[1]) == entry[2] then text = format("%s, %s", text, entry[3]) end
  end
  return text
end

local VARIABLE_STATUS = {
  { 3, 1, "application busy" }, { 3, 2, "application error" }, { 3, 3, "abnormal condition" },
  { 4, 4, "power low" }, { 8, 8, "permanent error" }, { 16, 16, "temporary error" },
}
local FIXED_STATUS = {
  { 1, 1, "binary counters" }, { 2, 2, "stored at fixed date" }, { 4, 4, "power low" },
  { 8, 8, "permanent error" }, { 16, 16, "temporary error" },
}

local function decode(sig, emit)
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED
  local rate = sig.facts.sample_rate_millihertz / 1000
  local inputs = { sig.inputs["in"], sig.inputs.answers }

  local held = {}
  local synced = false
  local waiting = nil
  local answer_seen = inputs[2] ~= nil
  local last_end = 0
  local uart_bit = rate / LOWEST_BIT_RATE

  local function show(row, first, last, cls, value) emit(first.b, last.e, row, cls, value or 0) end
  local function fault(first, last, cls, value) show(ROW_ERRORS, first, last, cls, value) end

  local function field(bytes, i, j, cls, value) show(ROW_FIELDS, bytes[i], bytes[j or i], cls, value) end
  local function meter(bytes, i, j, cls, value) show(ROW_METER, bytes[i], bytes[j or i], cls, value) end
  local function item(bytes, i, j, quantity, text)
    show(ROW_VALUES, bytes[i], bytes[j], CLASS_OF_QUANTITY[quantity], text and text_value(text) or 0)
  end

  local function slice(bytes, i, count, msb_first)
    local le = {}
    for k = 1, count do le[k] = bytes[msb_first and i + count - k or i + k - 1].v end
    return le
  end

  local function number_of(le)
    local value = 0
    for i = #le, 1, -1 do value = value * 256 + le[i] end
    return value
  end

  local function record_end(bytes, i, last, msb)
    local first = i
    local function cut()
      fault(bytes[first], bytes[last], CLASS.RECORD_CUT)
    end
    local dif = bytes[i].v
    field(bytes, i, i, CLASS.DIF, dif)
    local data_field = dif % 16
    if data_field == 15 then
      if dif == IDLE_FILLER then return i + 1 end
      if dif == GLOBAL_READOUT then
        item(bytes, i, i, "Global readout request")
      elseif dif == MANUFACTURER_DATA or dif == MORE_RECORDS_FOLLOW then
        if dif == MORE_RECORDS_FOLLOW then item(bytes, i, i, "More records follow") end
        if i < last then
          item(bytes, i + 1, last, "Manufacturer data", bytes_text(slice(bytes, i + 1, last - i, false)))
        end
        return last + 1
      else
        fault(bytes[i], bytes[i], CLASS.RESERVED_DATA, dif)
        return last + 1
      end
      return i + 1
    end

    local function extended(cls, byte, out)
      local more = byte >= 128
      while more do
        if i >= last then cut() return false end
        if #out == MOST_EXTENSIONS then
          fault(bytes[first], bytes[i], CLASS.TOO_MANY_EXTENSIONS)
          return false
        end
        i = i + 1
        local value = bytes[i].v
        field(bytes, i, i, cls, value)
        out[#out + 1] = value % 128
        more = value >= 128
      end
      return true
    end

    local storage, tariff, unit = floor(dif / 64) % 2, 0, 0
    local dife = {}
    if not extended(CLASS.DIFE, dif, dife) then return last + 1 end
    for k, value in ipairs(dife) do
      storage = storage + (value % 16) * 2 ^ (4 * k - 3)
      tariff = tariff + (floor(value / 16) % 4) * 4 ^ (k - 1)
      unit = unit + floor(value / 64) * 2 ^ (k - 1)
    end

    if i >= last then cut() return last + 1 end
    i = i + 1
    local vif = bytes[i].v
    field(bytes, i, i, CLASS.VIF, vif)
    local code, unit_text = vif % 128, nil
    if code == 0x7C then
      local length = i < last and bytes[i + 1].v or nil
      if not length or i + 1 + length > last then cut() return last + 1 end
      unit_text = characters(slice(bytes, i + 2, length, msb))
      show(ROW_FIELDS, bytes[i + 1], bytes[i + 1 + length], CLASS.UNIT_TEXT, text_value(unit_text))
      i = i + 1 + length
    end
    local vifes = {}
    if not extended(CLASS.VIFE, vif, vifes) then return last + 1 end

    local entry, modifiers = PRIMARY[code], 1
    local table_of_extension = vif % 128 == 0x7D and FD or vif % 128 == 0x7B and FB or nil
    if table_of_extension then
      modifiers = 2
      entry = table_of_extension[vifes[1] or -1]
        or { "Other value", exp = 0, suffix = format(", VIF 0x%02X 0x%02X", vif, vifes[1] or 0) }
    elseif code == 0x7C then
      entry = { "Value in plain text unit", unit = unit_text, exp = 0 }
    elseif code == 0x7F then
      entry = { "Manufacturer specific value", exp = 0 }
      for _, value in ipairs(vifes) do
        entry.suffix = format("%s, manufacturer VIFE 0x%02X", entry.suffix or "", value)
      end
      modifiers = #vifes + 1
    else
      entry = entry or { "Other value", exp = 0, suffix = format(", VIF 0x%02X", vif) }
    end

    local exponent, notes = entry.exp, {}
    local master = bytes.master
    for k = modifiers, #vifes do
      local value = vifes[k]
      if value == 0x7F then
        for m = k + 1, #vifes do notes[#notes + 1] = format("manufacturer VIFE 0x%02X", vifes[m]) end
        break
      elseif value < 0x20 then
        local names = master and ACTIONS or RECORD_ERRORS
        if master or value ~= 0 then notes[#notes + 1] = names[value] or format("VIFE 0x%02X", value) end
      elseif value >= 0x70 and value < 0x78 then
        exponent = exponent + value - 0x70 - 6
      elseif value == 0x7D then
        exponent = exponent + 3
      elseif value == 0x7E then
        notes[#notes + 1] = "future value"
      else
        notes[#notes + 1] = VIFE_NAMES[value] or format("VIFE 0x%02X", value)
      end
    end

    local count, kind_of_data = DATA_BYTES[data_field], data_field
    if data_field == 13 then
      if i >= last then cut() return last + 1 end
      i = i + 1
      local length = bytes[i].v
      if length < 0xC0 then
        count, kind_of_data = length, "text"
      elseif length < 0xE0 then
        count, kind_of_data = length % 16, length < 0xD0 and "bcd" or "negative bcd"
      elseif length < 0xF0 then
        count, kind_of_data = length - 0xE0, "integer"
      elseif length <= 0xFA then
        count, kind_of_data = length - 0xF0, "bytes"
      else
        fault(bytes[i], bytes[i], CLASS.RESERVED_DATA, length)
        return last + 1
      end
    end
    if i + count > last then cut() return last + 1 end
    local le = slice(bytes, i + 1, count, msb)
    i = i + count

    local value, suffix_of_unit, shift = nil, true, 0
    if data_field == 0 then
      value, suffix_of_unit = "no data", false
    elseif data_field == 8 then
      value, suffix_of_unit = "selected", false
    elseif entry.form == "date" and count == 2 then
      value = date_text(le)
    elseif entry.form == "datetime" and count == 4 then
      value = date_time_text(le)
    elseif kind_of_data == "text" then
      value = characters(le)
    elseif kind_of_data == "bytes" then
      value, suffix_of_unit = bytes_text(le), false
    elseif data_field == 5 then
      value, shift = real_of(le)
      if value then
        value = scaled(value, shift + exponent)
      else
        value, suffix_of_unit = shift, false
      end
    elseif data_field >= 9 and data_field ~= 13 or kind_of_data == "bcd" or kind_of_data == "negative bcd" then
      local digits, raw = bcd_of(le)
      if not digits then
        value, suffix_of_unit = "not a number: " .. raw, false
      elseif entry.form == "plain" then
        value = raw
      else
        if kind_of_data == "negative bcd" and digits ~= "0" then digits = "-" .. digits end
        value = scaled(digits, exponent)
      end
    elseif entry.form == "hex" then
      value = "0x" .. hex_digits(le)
    elseif entry.form == "plain" then
      value = decimal_of(le)
    else
      value = scaled(signed_of(le), exponent)
    end

    if entry.unit and suffix_of_unit then value = format("%s %s", value, entry.unit) end
    local text = value .. FUNCTIONS[floor(dif / 16) % 4]
    if storage > 0 then text = format("%s, storage %d", text, storage) end
    if tariff > 0 then text = format("%s, tariff %d", text, tariff) end
    if unit > 0 then text = format("%s, unit %d", text, unit) end
    for _, note in ipairs(notes) do text = format("%s, %s", text, note) end
    item(bytes, first, i, entry[1], text .. (entry.suffix or ""))
    return i + 1
  end

  local function records(bytes, i, last, msb)
    while i <= last do i = record_end(bytes, i, last, msb) end
  end

  local function too_short(bytes, i, last, count)
    if i + count - 1 <= last then return false end
    if i <= last then fault(bytes[i], bytes[last], CLASS.RECORD_CUT) end
    return true
  end

  local function header(bytes, i, long, msb)
    if long then
      local identification = number_of(slice(bytes, i, 4, msb))
      meter(bytes, i, i + 3, CLASS.IDENTIFICATION, identification)
      meter(bytes, i + 4, i + 5, CLASS.MANUFACTURER, text_value(manufacturer_text(number_of(slice(bytes, i + 4, 2, msb)))))
      meter(bytes, i + 6, i + 6, CLASS.VERSION, bytes[i + 6].v)
      local medium = bytes[i + 7].v
      meter(bytes, i + 7, i + 7, CLASS.MEDIUM, text_value(MEDIA[medium] or format("0x%02X", medium)))
      i = i + 8
    end
    meter(bytes, i, i, CLASS.ACCESS, bytes[i].v)
    meter(bytes, i + 1, i + 1, CLASS.STATUS, text_value(flagged(bytes[i + 1].v, VARIABLE_STATUS)))
    local signature = number_of(slice(bytes, i + 2, 2, msb))
    meter(bytes, i + 2, i + 3, CLASS.SIGNATURE, signature)
    local mode = floor(signature / 256) % 32
    if mode ~= 0 then meter(bytes, i + 2, i + 3, CLASS.ENCRYPTION, mode) end
    return i + 4, signature, mode
  end

  local function variable_data(bytes, i, last, long, msb)
    if too_short(bytes, i, last, long and 12 or 4) then return end
    local signature, mode
    i, signature, mode = header(bytes, i, long, msb)
    if mode ~= 0 and i <= last then
      local encrypted = last - i + 1
      if mode == 5 then
        local blocks = floor(signature / 16) % 16
        if blocks < 15 then encrypted = math.min(encrypted, blocks * 16) end
      end
      if encrypted > 0 then
        item(bytes, i, i + encrypted - 1, "Encrypted data", bytes_text(slice(bytes, i, encrypted, false)))
      end
      i = i + encrypted
    end
    records(bytes, i, last, msb)
  end

  local function fixed_value(bytes, i, quantity, unit, exponent, binary, msb, historic)
    local le = slice(bytes, i, 4, msb)
    local value
    if binary then
      value = scaled(signed_of(le), exponent)
    else
      local digits, raw = bcd_of(le)
      value = digits and scaled(digits, exponent) or "not a number: " .. raw
    end
    if unit then value = format("%s %s", value, unit) end
    if historic then value = value .. ", historic" end
    if band(bytes.status, 2) ~= 0 then value = value .. ", stored at fixed date" end
    item(bytes, i, i + 3, quantity, value)
  end

  local function unit_of(code)
    if code >= 2 and code <= 0x37 then
      local group = FIXED_UNITS[floor((code - 2) / 3) + 1]
      return group[1], group[2], (code - 2) % 3
    end
    if code == 0x38 then return "Flow temperature", "C", -3 end
    if code == 0x39 then return "HCA units", nil, 0 end
    return "Counter", nil, 0
  end

  local function fixed_data(bytes, i, last, msb)
    if too_short(bytes, i, last, 16) then return end
    meter(bytes, i, i + 3, CLASS.IDENTIFICATION, number_of(slice(bytes, i, 4, msb)))
    local first, second = bytes[i + 6].v, bytes[i + 7].v
    meter(bytes, i + 4, i + 4, CLASS.ACCESS, bytes[i + 4].v)
    local status = bytes[i + 5].v
    meter(bytes, i + 5, i + 5, CLASS.STATUS, text_value(flagged(status, FIXED_STATUS)))
    bytes.status = status
    local medium = FIXED_MEDIA[floor(second / 64) * 4 + floor(first / 64)]
    meter(bytes, i + 6, i + 7, CLASS.MEDIUM, text_value(medium))
    local codes = { first % 64, second % 64 }
    for k = 1, 2 do
      local code, historic = codes[k], codes[k] == HISTORIC_UNIT
      if historic then code = codes[3 - k] end
      local quantity, unit, exponent = unit_of(code)
      fixed_value(bytes, i + 4 + 4 * k, quantity, unit, exponent, band(status, 1) ~= 0, msb, historic)
    end
  end

  local function selection_text(bytes, i, msb)
    local identification = hex_digits(slice(bytes, i, 4, msb))
    local maker = number_of(slice(bytes, i + 4, 2, msb))
    local version, medium = bytes[i + 6].v, bytes[i + 7].v
    return format("identification %s, manufacturer %s, version %s, medium %s", identification,
                  maker == 0xFFFF and "any" or manufacturer_text(maker), version == 0xFF and "any" or version,
                  medium == 0xFF and "any" or MEDIA[medium] or format("0x%02X", medium))
  end

  local function application(bytes, i, last, ci)
    local msb = ci == 0x76 or ci == 0x77 or ci == 0x55 or ci == 0x56
    if ci == 0x72 or ci == 0x76 then
      variable_data(bytes, i, last, true, msb)
    elseif ci == 0x7A then
      variable_data(bytes, i, last, false, msb)
    elseif ci == 0x73 or ci == 0x77 then
      fixed_data(bytes, i, last, msb)
    elseif ci == 0x51 or ci == 0x55 then
      records(bytes, i, last, msb)
    elseif (ci == 0x52 or ci == 0x56) and last - i >= 7 then
      records(bytes, i + 8, last, msb)
    elseif ci == 0x50 and i <= last then
      field(bytes, i, i, CLASS.SUBCODE, bytes[i].v)
    elseif ci ~= 0x70 and ci ~= 0x71 then
      for k = i, last do field(bytes, k, k, CLASS.DATA, bytes[k].v) end
    end
  end

  local function control_class(control)
    if control == 0x40 then return CLASS.SND_NKE end
    if band(control, 0xDF) == 0x53 then return CLASS.SND_UD end
    if band(control, 0xDF) == 0x5A then return CLASS.REQ_UD1 end
    if band(control, 0xDF) == 0x5B then return CLASS.REQ_UD2 end
    if band(control, 0xCF) == 0x08 then return CLASS.RSP_UD end
    return CLASS.UNKNOWN_FRAME
  end

  local function frame_kind(bytes, control, address, ci, i, last)
    local cls, master = control_class(control), band(control, 0x40) ~= 0
    local text = tostring(address)
    if not ci then return cls, text end
    if master and (ci == 0x52 or ci == 0x56) and address == SELECTION_ADDRESS and last - i >= 7 then
      cls, text = CLASS.SELECTION, format("%s, %s", text, selection_text(bytes, i, ci == 0x56))
    elseif master and ci == 0x50 then
      cls = CLASS.APPLICATION_RESET
    elseif master and ci >= 0xB8 and ci <= 0xBF then
      cls, text = CLASS.BAUD_RATE, format("%s, %s baud", text, BAUD_RATES[ci - 0xB7])
    elseif not master and ci == 0x70 then
      local code = i <= last and bytes[i].v or 0
      cls, text = CLASS.APPLICATION_ERROR, format("%s, %s", text, APPLICATION_ERRORS[code] or format("code 0x%02X", code))
    elseif not master and ci == 0x71 and i <= last then
      cls, text = CLASS.ALARM, format("%s, 0x%02X", text, bytes[i].v)
    elseif not master and (ci == 0x72 or ci == 0x76 or ci == 0x73 or ci == 0x77) and last - i >= 3 then
      local msb = ci >= 0x76
      text = format("%s, identification %s", text, hex_digits(slice(bytes, i, 4, msb)))
    end
    return cls, text
  end

  local function control_fields(bytes, i, control)
    field(bytes, i, i, CLASS.CONTROL, control)
    local master = band(control, 0x40) ~= 0
    if band(control, 0x20) ~= 0 then field(bytes, i, i, master and CLASS.FCB or CLASS.ACD) end
    if band(control, 0x10) ~= 0 then field(bytes, i, i, master and CLASS.FCV or CLASS.DFC) end
  end

  local function expects_answer(control, address)
    local cls = control_class(control)
    return cls >= CLASS.SND_NKE and cls <= CLASS.REQ_UD2 and address ~= NO_REPLY_ADDRESS
  end

  local function frame(bytes)
    local long = bytes[1].v == LONG_START
    local at = long and 5 or 2
    local size = #bytes
    local control, address = bytes[at].v, bytes[at + 1].v
    local ci = long and bytes[at + 2].v or nil
    local data, last = at + 3, size - 2
    local check = size - 1
    local sum = 0
    for i = at, check - 1 do sum = sum + bytes[i].v end
    local right = sum % 256 == bytes[check].v
    bytes.master = band(control, 0x40) ~= 0
    if long then show(ROW_FIELDS, bytes[2], bytes[3], CLASS.LENGTH, bytes[2].v) end
    control_fields(bytes, at, control)
    field(bytes, at + 1, at + 1, CLASS.ADDRESS, address)
    if ci then field(bytes, at + 2, at + 2, CLASS.CONTROL_INFORMATION, ci) end
    if right and ci then application(bytes, data, last, ci) end
    field(bytes, check, check, CLASS.CHECKSUM, bytes[check].v)
    if not right then
      show(ROW_FRAMES, bytes[1], bytes[size], CLASS.WRONG_CHECK_FRAME, text_value(tostring(address)))
      fault(bytes[check], bytes[check], CLASS.WRONG_CHECKSUM, bytes[check].v)
      return
    end
    local cls, text = frame_kind(bytes, control, address, ci, data, last)
    show(ROW_FRAMES, bytes[1], bytes[size], cls, text_value(text))
    if not bytes.master then answer_seen = true end
    if bytes.master and expects_answer(control, address) then
      waiting = { from = floor(bytes[size].e + BITS_OF_STOP * uart_bit), control = control }
    end
  end

  local function refuse(first, last, cls, value)
    fault(first, last, cls, value)
    held, synced = {}, false
  end

  local function take(byte)
    held[#held + 1] = byte
    local start, count = held[1].v, #held
    if start == SINGLE then
      show(ROW_FRAMES, byte, byte, CLASS.ACK)
      held, answer_seen = {}, true
    elseif start == SHORT_START then
      if count == 5 then
        if byte.v ~= STOP then return refuse(byte, byte, CLASS.WRONG_STOP, byte.v) end
        local bytes = held
        held = {}
        frame(bytes)
      end
    elseif start == LONG_START then
      if count == 3 and held[2].v ~= held[3].v then
        return refuse(held[2], held[3], CLASS.LENGTHS_DIFFER, held[3].v)
      end
      if count == 3 and held[2].v < 3 then return refuse(held[2], held[3], CLASS.LENGTH_TOO_SMALL, held[2].v) end
      if count == 4 and byte.v ~= LONG_START then return refuse(byte, byte, CLASS.WRONG_SECOND_START, byte.v) end
      if count >= 4 and count == held[2].v + 6 then
        if byte.v ~= STOP then return refuse(byte, byte, CLASS.WRONG_STOP, byte.v) end
        local bytes = held
        held = {}
        frame(bytes)
      end
    else
      refuse(byte, byte, CLASS.UNKNOWN_START, byte.v)
    end
  end

  local function window_end()
    return floor(waiting.from + BITS_OF_ANSWER_WINDOW * uart_bit + SECONDS_OF_ANSWER_WINDOW * rate)
  end

  local function no_answer()
    if answer_seen then
      fault({ b = waiting.from }, { e = window_end() }, CLASS.NO_ANSWER, waiting.control)
    end
    waiting = nil
  end

  local function cut_frame()
    if #held > 0 then
      fault(held[1], held[#held], CLASS.CUT)
      held = {}
    end
  end

  local function data_item(byte, damaged)
    local pause = byte.b - (last_end > 0 and last_end + UART_BITS_OF_CHARACTER_END * uart_bit or uart_bit)
    if waiting then
      if byte.b - uart_bit > window_end() then no_answer() else waiting = nil end
    end
    if pause > BITS_OF_PAUSE_THAT_CUTS * uart_bit then
      cut_frame()
      synced = true
    end
    if damaged then
      if synced then fault(byte, byte, CLASS.DAMAGED, byte.v) end
      held, synced = {}, false
    elseif synced then
      take(byte)
    end
  end

  local heads, ended = {}, {}
  local function next_item(limit)
    local best
    for k = 1, 2 do
      if inputs[k] and not heads[k] and not ended[k] then
        local b, e, kind, value, flags = inputs[k].next(limit)
        if b == nil then
          ended[k] = true
        elseif kind ~= SILENCE then
          heads[k] = { b = b, e = e, kind = kind, v = value, flags = flags }
        end
      end
      if heads[k] and heads[k].e <= limit and (not best or heads[k].e < heads[best].e) then best = k end
    end
    if best then
      local head = heads[best]
      heads[best] = nil
      return head
    end
    if (ended[1] or not inputs[1]) and (ended[2] or not inputs[2]) then return nil end
    return { e = limit, kind = SILENCE }
  end

  local silent_to = 0
  local function wait_limit()
    if #held > 0 then
      return floor(last_end + (UART_BITS_OF_CHARACTER_END + BITS_OF_PAUSE_THAT_CUTS + 10) * uart_bit) + 1
    end
    if waiting then return window_end() + floor(10 * uart_bit) + 1 end
    return math.max(silent_to, last_end) + floor(rate) + 1
  end

  while true do
    local got = next_item(wait_limit())
    if not got then break end
    local settle_at
    if got.kind == SILENCE then
      silent_to = got.e
      cut_frame()
      if waiting and got.e >= window_end() + floor(10 * uart_bit) then no_answer() end
      settle_at = got.e - ceil(12 * uart_bit)
    elseif got.b >= last_end then
      if got.kind == DATA then
        uart_bit = (got.e - got.b) / 8
        data_item(got, band(got.flags, DAMAGED) ~= 0)
      elseif got.kind == BOUNDARY then
        waiting = nil
        if band(got.flags, DAMAGED) ~= 0 then held, synced = {}, false else cut_frame() end
      end
      last_end = got.e
    end
    if held[1] then
      settle_at = held[1].b
    elseif waiting then
      settle_at = waiting.from
    else
      settle_at = settle_at or last_end
    end
    sig.settle(math.max(settle_at, 0))
  end
end

local classes = {}
local function class(row, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end

class(ROW_FRAMES, CLASS.ACK, FRAME_NAMES[1], nil, "ok")
local FRAME_ROLES = {
  [CLASS.RSP_UD] = "data", [CLASS.APPLICATION_ERROR] = "error", [CLASS.ALARM] = "error",
  [CLASS.UNKNOWN_FRAME] = "error", [CLASS.WRONG_CHECK_FRAME] = "error",
}
for id = CLASS.SND_NKE, CLASS.WRONG_CHECK_FRAME do
  class(ROW_FRAMES, id, FRAME_NAMES[id + 1], "text", FRAME_ROLES[id] or "control")
end

class(ROW_FIELDS, CLASS.LENGTH, "Length", "decimal", "control")
class(ROW_FIELDS, CLASS.CONTROL, "C field", "hex", "control", 2)
class(ROW_FIELDS, CLASS.FCB, "FCB", nil, "info")
class(ROW_FIELDS, CLASS.FCV, "FCV", nil, "info")
class(ROW_FIELDS, CLASS.ACD, "ACD", nil, "info")
class(ROW_FIELDS, CLASS.DFC, "DFC", nil, "info")
class(ROW_FIELDS, CLASS.ADDRESS, "Address", "decimal", "address")
class(ROW_FIELDS, CLASS.CONTROL_INFORMATION, "CI field", "hex", "control", 2)
class(ROW_FIELDS, CLASS.SUBCODE, "Application reset subcode", "hex", "control", 2)
class(ROW_FIELDS, CLASS.DIF, "DIF", "hex", "control", 2)
class(ROW_FIELDS, CLASS.DIFE, "DIFE", "hex", "control", 2)
class(ROW_FIELDS, CLASS.VIF, "VIF", "hex", "control", 2)
class(ROW_FIELDS, CLASS.VIFE, "VIFE", "hex", "control", 2)
class(ROW_FIELDS, CLASS.UNIT_TEXT, "Unit text", "text", "data")
class(ROW_FIELDS, CLASS.DATA, "Data", "hex", "data", 2)
class(ROW_FIELDS, CLASS.CHECKSUM, "Checksum", "hex", "control", 2)

class(ROW_METER, CLASS.IDENTIFICATION, "Identification", "hex", "address", 8)
class(ROW_METER, CLASS.MANUFACTURER, "Manufacturer", "text", "info")
class(ROW_METER, CLASS.VERSION, "Version", "decimal", "info")
class(ROW_METER, CLASS.MEDIUM, "Medium", "text", "info")
class(ROW_METER, CLASS.ACCESS, "Access number", "decimal", "info")
class(ROW_METER, CLASS.STATUS, "Status", "text", "info")
class(ROW_METER, CLASS.SIGNATURE, "Signature", "hex", "control", 4)
class(ROW_METER, CLASS.ENCRYPTION, "Encryption mode", "decimal", "control")

local TEXTLESS = { ["More records follow"] = true, ["Global readout request"] = true }
for _, name in ipairs(QUANTITIES) do
  class(ROW_VALUES, CLASS_OF_QUANTITY[name], name, not TEXTLESS[name] and "text" or nil, "data")
end

class(ROW_ERRORS, CLASS.WRONG_CHECKSUM, "Wrong checksum", "hex", "error", 2)
class(ROW_ERRORS, CLASS.WRONG_STOP, "Wrong stop byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.LENGTHS_DIFFER, "Lengths differ", "decimal", "error")
class(ROW_ERRORS, CLASS.LENGTH_TOO_SMALL, "Length too small", "decimal", "error")
class(ROW_ERRORS, CLASS.WRONG_SECOND_START, "Wrong second start byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.UNKNOWN_START, "Unknown start byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.CUT, "Frame cut", nil, "error")
class(ROW_ERRORS, CLASS.NO_ANSWER, "No answer", "hex", "error", 2)
class(ROW_ERRORS, CLASS.RECORD_CUT, "Record cut", nil, "error")
class(ROW_ERRORS, CLASS.TOO_MANY_EXTENSIONS, "Too many extensions", nil, "error")
class(ROW_ERRORS, CLASS.RESERVED_DATA, "Reserved data field", "hex", "error", 2)
table.sort(classes, function(a, z) return a.id < z.id end)

decoder {
  name = "mbus",
  display = "M-Bus",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of M-Bus line", type = "words", width = 8, display = "Input" },
    { name = "answers", description = "bytes of second line, with answers", type = "words", width = 8, optional = true,
      display = "Answers" },
  },
  classes = classes,
  rows = {
    { id = ROW_FRAMES, name = "Frames" }, { id = ROW_FIELDS, name = "Fields" }, { id = ROW_METER, name = "Meter" },
    { id = ROW_VALUES, name = "Values" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts)
    return ceil(BITS_OF_LATEST_RESULT * facts.sample_rate_millihertz / 1000 / LOWEST_BIT_RATE
                + SECONDS_OF_ANSWER_WINDOW * facts.sample_rate_millihertz / 1000)
  end,
  decode = decode,
}
