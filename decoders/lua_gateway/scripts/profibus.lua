-- SPDX-License-Identifier: MIT

local ROW_TELEGRAMS, ROW_FIELDS, ROW_DP, ROW_ERRORS = 0, 1, 2, 3

local REQUEST_BIT, MORE_BIT, REGION_BIT = 0x40, 0x80, 0x40
local BROADCAST, MASTER_SAP, DATA_EXCHANGE = 127, 62, 0

local CLASS = {
  RESPONSE = 16, TOKEN = 32, SHORT_ACKNOWLEDGE = 33,
  START = 48, LENGTH = 49, REPEATED_LENGTH = 50, DESTINATION = 51, DESTINATION_EXTENDED = 52, SOURCE = 53,
  SOURCE_EXTENDED = 54, FC = 55, DESTINATION_SAP = 56, SOURCE_SAP = 57, DESTINATION_REGION = 58, SOURCE_REGION = 59,
  DATA = 60, FCS = 61, END = 62,
  WRONG_FCS = 64, WRONG_END = 65, LENGTHS_DIFFER = 66, LENGTH_RANGE = 67, WRONG_SECOND_START = 68,
  UNKNOWN_START = 69, DAMAGED = 70, CUT = 71,
  STATUS_1 = 80, STATUS_2 = 81, STATUS_3 = 82, MASTER_ADDRESS = 83, IDENT = 84, PRM_STATUS = 85, WATCHDOG_1 = 86,
  WATCHDOG_2 = 87, MINIMUM_TSDR = 88, GROUP_IDENT = 89, CONTROL_COMMAND = 90, GROUP_SELECT = 91, NEW_ADDRESS = 92,
  ADDRESS_LOCK = 93,
  DP = 96,
}

local SD1, SD2, SD3, SD4, SHORT, END_DELIMITER = 0x10, 0x68, 0xA2, 0xDC, 0xE5, 0x16
local FIXED_SIZES = { [SD1] = 6, [SD3] = 14, [SD4] = 3, [SHORT] = 1 }
local LEAST_LENGTH, MOST_LENGTH, BYTES_OUTSIDE_LENGTH = 4, 249, 6

local REQUESTS = {
  [3] = "Send data with acknowledge low", [4] = "Send data with no acknowledge low",
  [5] = "Send data with acknowledge high", [6] = "Send data with no acknowledge high", [9] = "Request FDL status",
  [12] = "Send and request data low", [13] = "Send and request data high", [14] = "Request identification",
  [15] = "Request LSAP status",
}
local RESPONSES = {
  [0] = "Acknowledge", [1] = "User error", [2] = "No resource", [3] = "Service not activated", [8] = "Response",
  [9] = "No data", [10] = "Response high", [12] = "Response, no resource", [13] = "Response high, no resource",
}
local SRD = { [12] = true, [13] = true }
local DATA_RESPONSE = { [8] = true, [10] = true }
local STATION_TYPES = { [0] = "slave", "master not ready", "master ready", "master in token ring" }

local SERVICES = {
  [DATA_EXCHANGE] = "Data exchange", [55] = "Set slave address", [56] = "Read inputs", [57] = "Read outputs",
  [58] = "Global control", [59] = "Get configuration", [60] = "Diagnosis", [61] = "Set parameters",
  [62] = "Check configuration",
}

local STATUS_1 = {
  [0] = "station non existent", "station not ready", "configuration fault", "extended diagnosis", "not supported",
  "invalid response", "parameter fault", "master lock",
}
local STATUS_2 = {
  [0] = "parameters requested", [1] = "static diagnosis", [3] = "watchdog on", [4] = "freeze mode",
  [5] = "sync mode", [7] = "deactivated",
}
local STATUS_3 = { [7] = "diagnosis overflow" }
local PRM_STATUS = { [3] = "watchdog", [4] = "freeze", [5] = "sync", [6] = "unlock", [7] = "lock" }
local CONTROL_COMMANDS = { [1] = "clear data", [2] = "unfreeze", [3] = "freeze", [4] = "unsync", [5] = "sync" }

local IDENT = { CLASS.IDENT, size = 2 }
local NAMED_DATA = {
  ["60 response"] = {
    least = 6, { CLASS.STATUS_1, bits = STATUS_1 }, { CLASS.STATUS_2, bits = STATUS_2 },
    { CLASS.STATUS_3, bits = STATUS_3 }, { CLASS.MASTER_ADDRESS }, IDENT,
  },
  ["61 request"] = {
    least = 7, { CLASS.PRM_STATUS, bits = PRM_STATUS }, { CLASS.WATCHDOG_1 }, { CLASS.WATCHDOG_2 },
    { CLASS.MINIMUM_TSDR }, IDENT, { CLASS.GROUP_IDENT },
  },
  ["58 request"] = {
    least = 2, most = 2, { CLASS.CONTROL_COMMAND, bits = CONTROL_COMMANDS }, { CLASS.GROUP_SELECT },
  },
  ["55 request"] = { least = 4, { CLASS.NEW_ADDRESS }, IDENT, { CLASS.ADDRESS_LOCK } },
}

local BITS_OF_CHARACTER_END = 3
local BITS_OF_SYN_PAUSE = 31.5
local BITS_OF_PAUSE_THAT_CUTS = 8.5
local BITS_TO_SEE_PAUSE = 22
local BITS_OF_LATEST_RESULT = 5000
local LOWEST_BIT_RATE = 9600

local floor, ceil, format = math.floor, math.ceil, string.format
local band, rshift = bit.band, bit.rshift

local function text_value(text) return { string.byte(text, 1, -1) } end

local function flagged(value, names)
  local text = format("0x%02X", value)
  for i = 0, 7 do
    if names[i] and band(rshift(value, i), 1) == 1 then text = format("%s, %s", text, names[i]) end
  end
  return text_value(text)
end

local function destination_text(address) return address == BROADCAST and "all" or tostring(address) end

local function telegram_of(bytes)
  local start = bytes[1].v
  if start == SHORT then return { start = start } end
  local at = start == SD2 and 5 or 2
  local telegram = {
    start = start, da_at = at, da = bytes[at].v % MORE_BIT, sa = bytes[at + 1].v % MORE_BIT,
    extensions = {}, saps = {},
  }
  if start == SD4 then return telegram end
  telegram.fc = bytes[at + 2].v
  telegram.request = band(telegram.fc, REQUEST_BIT) ~= 0
  telegram.code = telegram.fc % 16
  local data_at, fcs_at = at + 3, #bytes - 1
  for side = 1, 2 do
    local more = bytes[at + side - 1].v >= MORE_BIT
    while more and data_at < fcs_at do
      local value = bytes[data_at].v
      local region = band(value, REGION_BIT) ~= 0
      telegram.extensions[#telegram.extensions + 1] = { at = data_at, side = side, region = region, value = value % 64 }
      if not region then telegram.saps[side] = value % 64 end
      data_at, more = data_at + 1, value >= MORE_BIT
    end
  end
  telegram.data_at, telegram.count = data_at, fcs_at - data_at
  return telegram
end

local function telegram_kind(telegram)
  if telegram.start == SHORT then return CLASS.SHORT_ACKNOWLEDGE end
  local route = format("%d to %s", telegram.sa, destination_text(telegram.da))
  if telegram.start == SD4 then return CLASS.TOKEN, route end
  local names = telegram.request and REQUESTS or RESPONSES
  local cls = telegram.code + (telegram.request and 0 or CLASS.RESPONSE)
  local text = names[telegram.code] and route or format("%d, %s", telegram.code, route)
  local count = telegram.count
  if count > 0 then text = format("%s, %d byte%s", text, count, count == 1 and "" or "s") end
  return cls, text
end

local function service_of(telegram)
  if telegram.code == nil then return nil end
  if #telegram.extensions == 0 then
    local asks = telegram.request and SRD[telegram.code]
    local answers = not telegram.request and DATA_RESPONSE[telegram.code] and telegram.count > 0
    return (asks or answers) and DATA_EXCHANGE or nil
  end
  if #telegram.extensions ~= 2 then return nil end
  local own, master = telegram.saps[telegram.request and 1 or 2], telegram.saps[telegram.request and 2 or 1]
  if master == MASTER_SAP and own ~= DATA_EXCHANGE then return SERVICES[own] and own end
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED

  local in_step, lost = false, false
  local held = {}
  local last_end, bit_length = nil, 0
  local take

  local function field(first, last, cls, value) emit(first.b, last.e, ROW_FIELDS, cls, value or 0) end
  local function fault(first, last, cls, value) emit(first.b, last.e, ROW_ERRORS, cls, value or 0) end

  local function rescan()
    local rest = held
    held = {}
    for i = 2, #rest do take(rest[i]) end
  end

  local function refuse(first, last, cls, value)
    if not in_step then return rescan() end
    fault(first, last, cls, value)
    held, lost = {}, true
  end

  local function named_data(bytes, telegram, service)
    local layout = NAMED_DATA[format("%s %s", service, telegram.request and "request" or "response")]
    local at, count = telegram.data_at, telegram.count
    if layout == nil or count < layout.least or count > (layout.most or count) then return at end
    for _, part in ipairs(layout) do
      local size = part.size or 1
      local value = 0
      for i = at, at + size - 1 do value = value * 256 + bytes[i].v end
      if part.bits then value = flagged(value, part.bits) end
      field(bytes[at], bytes[at + size - 1], part[1], value)
      at = at + size
    end
    return at
  end

  local function show_fields(bytes, telegram, service)
    local function byte_field(i, cls, value) field(bytes[i], bytes[i], cls, value or bytes[i].v) end
    byte_field(1, CLASS.START)
    if telegram.start == SHORT then return end
    if telegram.start == SD2 then
      byte_field(2, CLASS.LENGTH)
      byte_field(3, CLASS.REPEATED_LENGTH)
      byte_field(4, CLASS.START)
    end
    local at = telegram.da_at
    byte_field(at, bytes[at].v >= MORE_BIT and CLASS.DESTINATION_EXTENDED or CLASS.DESTINATION, telegram.da)
    byte_field(at + 1, bytes[at + 1].v >= MORE_BIT and CLASS.SOURCE_EXTENDED or CLASS.SOURCE, telegram.sa)
    if telegram.start == SD4 then return end
    local fc = telegram.fc
    local meaning = telegram.request and format("FCB %d, FCV %d", band(rshift(fc, 5), 1), band(rshift(fc, 4), 1))
        or STATION_TYPES[band(rshift(fc, 4), 3)]
    byte_field(at + 2, CLASS.FC, text_value(format("0x%02X, %s", fc, meaning)))
    for _, extension in ipairs(telegram.extensions) do
      local destination = extension.side == 1
      local cls = extension.region and (destination and CLASS.DESTINATION_REGION or CLASS.SOURCE_REGION)
          or (destination and CLASS.DESTINATION_SAP or CLASS.SOURCE_SAP)
      byte_field(extension.at, cls, extension.value)
    end
    local first_plain = service and named_data(bytes, telegram, service) or telegram.data_at
    for i = first_plain, #bytes - 2 do byte_field(i, CLASS.DATA) end
    byte_field(#bytes - 1, CLASS.FCS)
    byte_field(#bytes, CLASS.END)
  end

  local function finish()
    local bytes = held
    local start = bytes[1].v
    local checked = start == SD1 or start == SD2 or start == SD3
    local fcs_right, end_right = true, true
    if checked then
      local sum = 0
      for i = start == SD2 and 5 or 2, #bytes - 2 do sum = sum + bytes[i].v end
      fcs_right, end_right = sum % 256 == bytes[#bytes - 1].v, bytes[#bytes].v == END_DELIMITER
    end
    if not in_step and not (checked and fcs_right and end_right) then return rescan() end
    in_step, held = true, {}
    local telegram = telegram_of(bytes)
    local service = fcs_right and end_right and service_of(telegram) or nil
    local first, last = bytes[1], bytes[#bytes]
    local cls, text = telegram_kind(telegram)
    emit(first.b, last.e, ROW_TELEGRAMS, cls, text and text_value(text) or 0)
    show_fields(bytes, telegram, service)
    if service then
      local slave = telegram.request and telegram.da or telegram.sa
      emit(first.b, last.e, ROW_DP, CLASS.DP + 2 * (service % 32) + (telegram.request and 0 or 1), slave)
    end
    if not fcs_right then fault(bytes[#bytes - 1], bytes[#bytes - 1], CLASS.WRONG_FCS, bytes[#bytes - 1].v) end
    if not end_right then
      fault(last, last, CLASS.WRONG_END, last.v)
      lost = true
    end
  end

  function take(item)
    if lost then return end
    held[#held + 1] = item
    local start, count = held[1].v, #held
    local size = FIXED_SIZES[start]
    if start == SD2 then
      if count >= 3 then
        local length, repeated = held[2].v, held[3].v
        if length ~= repeated then return refuse(held[2], held[3], CLASS.LENGTHS_DIFFER, repeated) end
        if length < LEAST_LENGTH or length > MOST_LENGTH then
          return refuse(held[2], held[3], CLASS.LENGTH_RANGE, length)
        end
        size = length + BYTES_OUTSIDE_LENGTH
      end
      if count == 4 and item.v ~= SD2 then return refuse(item, item, CLASS.WRONG_SECOND_START, item.v) end
    elseif size == nil then
      return refuse(item, item, CLASS.UNKNOWN_START, item.v)
    end
    if count == size then finish() end
  end

  local function end_telegram()
    while #held > 0 do
      if in_step then
        fault(held[1], held[#held], CLASS.CUT)
        held, in_step = {}, false
      else
        rescan()
      end
    end
    lost = false
  end

  local function data_item(item, damaged)
    local pause = item.b - (last_end and last_end + BITS_OF_CHARACTER_END * bit_length or bit_length)
    if pause > BITS_OF_PAUSE_THAT_CUTS * bit_length then end_telegram() end
    if pause > BITS_OF_SYN_PAUSE * bit_length then in_step = true end
    if not damaged then return take(item) end
    if in_step and not lost then fault(item, item, CLASS.DAMAGED, item.v) end
    held, lost = {}, true
  end

  while true do
    local b, e, kind, value, flags = input.next(#held > 0 and floor(last_end + BITS_TO_SEE_PAUSE * bit_length) or nil)
    if b == nil then break end
    if kind == SILENCE then
      end_telegram()
    else
      local damaged = band(flags, DAMAGED) ~= 0
      if kind == DATA then
        bit_length = (e - b) / 8
        data_item({ b = b, e = e, v = value }, damaged)
      elseif kind == BOUNDARY then
        if damaged then held = {} else end_telegram() end
      end
      last_end = e
    end
    sig.settle(held[1] and held[1].b or last_end)
  end
end

local classes = {}
local function class(row, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end

for code = 0, 15 do
  class(ROW_TELEGRAMS, code, REQUESTS[code] or "Request, reserved function", "text", "data")
  class(ROW_TELEGRAMS, CLASS.RESPONSE + code, RESPONSES[code] or "Response, reserved function", "text",
        DATA_RESPONSE[code] and "data" or "ok")
end
class(ROW_TELEGRAMS, CLASS.TOKEN, "Token", "text", "control")
class(ROW_TELEGRAMS, CLASS.SHORT_ACKNOWLEDGE, "Short acknowledge", nil, "ok")

class(ROW_FIELDS, CLASS.START, "Start delimiter", "hex", "start", 2)
class(ROW_FIELDS, CLASS.LENGTH, "Length", "decimal", "control")
class(ROW_FIELDS, CLASS.REPEATED_LENGTH, "Repeated length", "decimal", "control")
class(ROW_FIELDS, CLASS.DESTINATION, "Destination", "decimal", "address")
class(ROW_FIELDS, CLASS.DESTINATION_EXTENDED, "Destination with extension", "decimal", "address")
class(ROW_FIELDS, CLASS.SOURCE, "Source", "decimal", "address")
class(ROW_FIELDS, CLASS.SOURCE_EXTENDED, "Source with extension", "decimal", "address")
class(ROW_FIELDS, CLASS.FC, "FC", "text", "control")
class(ROW_FIELDS, CLASS.DESTINATION_SAP, "Destination SAP", "decimal", "address")
class(ROW_FIELDS, CLASS.SOURCE_SAP, "Source SAP", "decimal", "address")
class(ROW_FIELDS, CLASS.DESTINATION_REGION, "Destination region", "decimal", "address")
class(ROW_FIELDS, CLASS.SOURCE_REGION, "Source region", "decimal", "address")
class(ROW_FIELDS, CLASS.DATA, "Data", "hex", "data", 2)
class(ROW_FIELDS, CLASS.FCS, "FCS", "hex", "control", 2)
class(ROW_FIELDS, CLASS.END, "End delimiter", "hex", "control", 2)

class(ROW_FIELDS, CLASS.STATUS_1, "Station status 1", "text", "data")
class(ROW_FIELDS, CLASS.STATUS_2, "Station status 2", "text", "data")
class(ROW_FIELDS, CLASS.STATUS_3, "Station status 3", "text", "data")
class(ROW_FIELDS, CLASS.MASTER_ADDRESS, "Master address", "decimal", "address")
class(ROW_FIELDS, CLASS.IDENT, "Ident number", "hex", "data", 4)
class(ROW_FIELDS, CLASS.PRM_STATUS, "Station status", "text", "data")
class(ROW_FIELDS, CLASS.WATCHDOG_1, "Watchdog factor 1", "decimal", "data")
class(ROW_FIELDS, CLASS.WATCHDOG_2, "Watchdog factor 2", "decimal", "data")
class(ROW_FIELDS, CLASS.MINIMUM_TSDR, "Minimum TSDR", "decimal", "data")
class(ROW_FIELDS, CLASS.GROUP_IDENT, "Group ident", "hex", "data", 2)
class(ROW_FIELDS, CLASS.CONTROL_COMMAND, "Control command", "text", "data")
class(ROW_FIELDS, CLASS.GROUP_SELECT, "Group select", "hex", "data", 2)
class(ROW_FIELDS, CLASS.NEW_ADDRESS, "New address", "decimal", "address")
class(ROW_FIELDS, CLASS.ADDRESS_LOCK, "Address change lock", "decimal", "data")

class(ROW_ERRORS, CLASS.WRONG_FCS, "Wrong FCS", "hex", "error", 2)
class(ROW_ERRORS, CLASS.WRONG_END, "Wrong end delimiter", "hex", "error", 2)
class(ROW_ERRORS, CLASS.LENGTHS_DIFFER, "Lengths differ", "decimal", "error")
class(ROW_ERRORS, CLASS.LENGTH_RANGE, "Length out of range", "decimal", "error")
class(ROW_ERRORS, CLASS.WRONG_SECOND_START, "Wrong second start delimiter", "hex", "error", 2)
class(ROW_ERRORS, CLASS.UNKNOWN_START, "Unknown start delimiter", "hex", "error", 2)
class(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.CUT, "Telegram cut", nil, "error")

for service, name in pairs(SERVICES) do
  local cls = CLASS.DP + 2 * (service % 32)
  class(ROW_DP, cls, name .. " request", "decimal", "control")
  class(ROW_DP, cls + 1, name .. " response", "decimal", "data")
end
table.sort(classes, function(a, z) return a.id < z.id end)

decoder {
  name = "profibus",
  display = "PROFIBUS DP",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of PROFIBUS line", type = "words", width = 8, display = "Input" },
  },
  classes = classes,
  rows = {
    { id = ROW_TELEGRAMS, name = "Telegrams" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_DP, name = "DP" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts)
    return ceil(BITS_OF_LATEST_RESULT * facts.sample_rate_millihertz / 1000 / LOWEST_BIT_RATE)
  end,
  decode = decode,
}
