-- SPDX-License-Identifier: MIT

local ROW_SERVICES, ROW_FIELDS, ROW_RESULTS, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  REFUSED = 0, PENDING = 1, UNKNOWN_REQUEST = 2, UNKNOWN_ANSWER = 3,
  SERVICE = 16, KIND = 17, DATA_ID = 18, DATA = 19, ADDRESS = 20, SIZE = 21, REASON = 22, FAULT = 23, STATUS = 24,
  ROUTINE = 25, SEED = 26, KEY = 27, BLOCK = 28, FORMAT = 29, TIMES = 30, PARAMETER = 31, FRAME = 32, COUNT = 33,
  GROUP = 34, NO_ANSWER_WANTED = 35, MASK = 36,
  READ = 48, WRITTEN = 49, MEASURED = 50, FAULT_FOUND = 51, NO_FAULT = 52, SESSION = 53, VEHICLE = 54,
  TOO_SHORT = 64, DAMAGED = 65, NOT_ASKED = 66,
  FIRST_REQUEST = 256, FIRST_ANSWER = 512,
}

local SERVICES = {
  [0x01] = "Current data", [0x02] = "Data at fault", [0x03] = "Stored faults", [0x04] = "Clear faults",
  [0x05] = "Oxygen sensor test", [0x06] = "Test results", [0x07] = "Pending faults", [0x08] = "Control component",
  [0x09] = "Vehicle information", [0x0A] = "Permanent faults",
  [0x10] = "Session control", [0x11] = "ECU reset", [0x14] = "Clear fault memory", [0x19] = "Read fault memory",
  [0x22] = "Read data by ID", [0x23] = "Read memory", [0x24] = "Read scaling by ID", [0x27] = "Security access",
  [0x28] = "Communication control", [0x29] = "Authentication", [0x2A] = "Read data periodically",
  [0x2C] = "Define data ID", [0x2E] = "Write data by ID", [0x2F] = "Control input or output",
  [0x31] = "Routine control",
  [0x34] = "Request download", [0x35] = "Request upload", [0x36] = "Transfer data", [0x37] = "End transfer",
  [0x38] = "Request file transfer", [0x3D] = "Write memory", [0x3E] = "Tester present", [0x83] = "Access timing",
  [0x84] = "Secured data", [0x85] = "Control fault recording", [0x86] = "Response on event", [0x87] = "Link control",
}

local HAS_KIND = {}
for _, service in ipairs({ 0x10, 0x11, 0x19, 0x27, 0x28, 0x29, 0x2C, 0x31, 0x3E, 0x83, 0x85, 0x86, 0x87 }) do
  HAS_KIND[service] = true
end

local KINDS = {
  [0x10] = { "Default session", "Programming session", "Extended session", "Safety system session" },
  [0x11] = { "Hard reset", "Key off and on", "Soft reset", "Enable rapid power-down", "Disable rapid power-down" },
  [0x19] = { "Number of faults by status", "Faults by status", "Snapshot list", "Snapshot of fault",
             "Snapshot by record number", "Extended data of fault", "Number of faults by severity",
             "Faults by severity", "Severity of fault", "Supported faults", "First test failed",
             "First confirmed fault", "Most recent test failed", "Most recent confirmed fault",
             [0x14] = "Fault detection counters",
             [0x15] = "Permanent faults", [0x0F] = "Mirrored faults by status", [0x10] = "Mirrored extended data",
             [0x11] = "Number of mirrored faults by status", [0x12] = "Number of emission faults by status",
             [0x13] = "Emission faults by status", [0x16] = "Extended data by record number",
             [0x17] = "User memory faults by status", [0x18] = "User memory snapshot of fault",
             [0x19] = "User memory extended data of fault", [0x1A] = "Faults with extended data",
             [0x42] = "Harmonized OBD faults by status", [0x55] = "Harmonized OBD permanent faults",
             [0x56] = "Faults by readiness group" },
  [0x28] = { [0] = "Receive and send", "Receive only", "Send only", "Neither receive nor send" },
  [0x2C] = { "Define by data ID", "Define by address", "Clear" },
  [0x31] = { "Start", "Stop", "Ask for result" },
  [0x3E] = { [0] = "Present" },
  [0x83] = { "Read possible values", "Set default values", "Read active values", "Set given values" },
  [0x85] = { "On", "Off" },
  [0x87] = { "Check fixed bit rate", "Check given bit rate", "Switch bit rate" },
}

local REFUSALS = {
  [0x10] = "General reject", [0x11] = "Service not supported", [0x12] = "Subfunction not supported",
  [0x13] = "Wrong length or format", [0x14] = "Answer too long", [0x21] = "Busy, repeat request",
  [0x22] = "Conditions not correct", [0x24] = "Wrong order of requests", [0x25] = "No answer from subnet",
  [0x26] = "Failure prevents execution", [0x31] = "Request out of range", [0x33] = "Security access denied",
  [0x34] = "Authentication required", [0x35] = "Wrong key", [0x36] = "Too many attempts",
  [0x37] = "Wait before next attempt",
  [0x38] = "Secured transmission required", [0x39] = "Secured transmission not allowed",
  [0x50] = "Certificate outside its time", [0x51] = "Certificate signature wrong",
  [0x52] = "Certificate chain not trusted", [0x53] = "Certificate of wrong type",
  [0x54] = "Certificate of wrong format",
  [0x55] = "Certificate of wrong content", [0x56] = "Certificate of wrong scope", [0x57] = "Certificate revoked",
  [0x58] = "Ownership not verified", [0x59] = "Challenge not calculated", [0x5A] = "Access rights not set",
  [0x5B] = "Session key not made", [0x5C] = "Configuration data not used", [0x5D] = "Deauthentication failed",
  [0x3A] = "Secured data not verified", [0x70] = "Upload or download not accepted", [0x71] = "Transfer suspended",
  [0x72] = "Programming failed", [0x73] = "Wrong block counter", [0x78] = "Answer pending",
  [0x7E] = "Subfunction not supported in this session", [0x7F] = "Service not supported in this session",
  [0x81] = "Engine speed too high", [0x82] = "Engine speed too low", [0x83] = "Engine is running",
  [0x84] = "Engine is not running", [0x85] = "Engine run time too short", [0x86] = "Temperature too high",
  [0x87] = "Temperature too low", [0x88] = "Vehicle speed too high", [0x89] = "Vehicle speed too low",
  [0x8A] = "Pedal position too high", [0x8B] = "Pedal position too low", [0x8C] = "Gearbox not in neutral",
  [0x8D] = "Gearbox not in gear", [0x8F] = "Brake not pressed", [0x90] = "Gear lever not in park",
  [0x91] = "Torque converter clutch locked", [0x92] = "Voltage too high", [0x93] = "Voltage too low",
  [0x94] = "Resource not available now",
}

local DATA_IDS = {
  [0xF180] = "Boot software", [0xF181] = "Application software", [0xF182] = "Application data",
  [0xF183] = "Boot software fingerprint", [0xF184] = "Application software fingerprint",
  [0xF185] = "Application data fingerprint", [0xF186] = "Active session", [0xF187] = "Spare part number",
  [0xF188] = "ECU software number", [0xF189] = "ECU software version", [0xF18A] = "Supplier",
  [0xF18B] = "Production date",
  [0xF18C] = "Serial number", [0xF18D] = "Supported function units", [0xF18E] = "Kit part number", [0xF190] = "VIN",
  [0xF191] = "ECU hardware number", [0xF192] = "Supplier hardware number", [0xF193] = "Supplier hardware version",
  [0xF194] = "Supplier software number", [0xF195] = "Supplier software version", [0xF196] = "Type approval number",
  [0xF197] = "System name", [0xF198] = "Workshop or tester", [0xF199] = "Programming date",
  [0xF19A] = "Calibration workshop or tester", [0xF19B] = "Calibration date", [0xF19C] = "Calibration equipment",
  [0xF19D] = "Installation date", [0xF19E] = "Diagnostic data file", [0xF19F] = "Entity", [0xFF00] = "UDS version",
}
local ROUTINES = { [0xFF00] = "Erase memory", [0xFF01] = "Check programming dependencies" }

local STATUS_BITS = { "test failed", "failed this cycle", "pending", "confirmed", "not tested since clear",
                      "failed since clear", "not tested this cycle", "warning lamp on" }

local DEGREES = "\194\176"
local INFORMATION = { [0x02] = "VIN", [0x04] = "Calibration ID", [0x06] = "Calibration check", [0x0A] = "ECU name" }
local ECU_NAME = 0x0A
local MOST_BYTES_SHOWN, MOST_TEXT_SHOWN, LEAST_TEXT = 32, 128, 4
local SECONDS_OF_LONGEST_FRAME = 0.02
local BYTES_OF_EXACT_NUMBER = 6
local EXTENDED_ID, HAS_ADDRESS = 2 ^ 31, 2 ^ 40
local SECONDS_OF_LONGEST_WAIT = 6
local UNKNOWN_PAIR, ASKS_ALL, SAME_PAIR, ASKS_FOR_THAT_DATA = 1, 2, 3.5, 2
local PHYSICAL_ADDRESSING, FUNCTIONAL_ADDRESSING = 0x18DA, 0x18DB

local floor, format, char, byte, concat, min = math.floor, string.format, string.char, string.byte, table.concat,
      math.min

local function percent(a) return format("%.1f %%", a * 100 / 255) end
local function trim(a) return format("%.1f %%", (a - 128) * 100 / 128) end
local function celsius(a) return format("%d %sC", a - 40, DEGREES) end
local function word(a, b) return a * 256 + b end

local function signed_word(a, b)
  local v = a * 256 + b
  return v >= 32768 and v - 65536 or v
end
local function ratio(a, b) return format("ratio %.3f", (a * 256 + b) / 32768) end

local FUEL_TRIMS = { "short term, bank 1", "long term, bank 1", "short term, bank 2", "long term, bank 2" }

local PARAMETERS = {
  [0x01] = { "Status", 4, function(a)
    local faults = a % 128
    return format("warning lamp %s, %d fault%s", a >= 128 and "on" or "off", faults, faults == 1 and "" or "s")
  end },
  [0x02] = { "Fault that froze data", 2 },
  [0x03] = { "Fuel system status", 2 },
  [0x04] = { "Engine load", 1, percent },
  [0x05] = { "Coolant temperature", 1, celsius },
  [0x0A] = { "Fuel pressure", 1, function(a) return a * 3 .. " kPa" end },
  [0x0B] = { "Intake pressure", 1, function(a) return a .. " kPa" end },
  [0x0C] = { "Engine speed", 2, function(a, b) return format("%.2f rpm", word(a, b) / 4) end },
  [0x0D] = { "Vehicle speed", 1, function(a) return a .. " km/h" end },
  [0x0E] = { "Ignition advance", 1, function(a) return format("%.1f%s", a / 2 - 64, DEGREES) end },
  [0x0F] = { "Intake air temperature", 1, celsius },
  [0x10] = { "Air flow", 2, function(a, b) return format("%.2f g/s", word(a, b) / 100) end },
  [0x11] = { "Throttle position", 1, percent },
  [0x12] = { "Secondary air status", 1 },
  [0x13] = { "Oxygen sensors present", 1 },
  [0x1C] = { "OBD standard", 1 },
  [0x1D] = { "Oxygen sensors present", 1 },
  [0x1E] = { "Auxiliary input status", 1 },
  [0x1F] = { "Run time since start", 2, function(a, b) return word(a, b) .. " s" end },
  [0x21] = { "Distance with warning lamp on", 2, function(a, b) return word(a, b) .. " km" end },
  [0x22] = { "Fuel rail pressure above intake", 2, function(a, b) return format("%.1f kPa", word(a, b) * 0.079) end },
  [0x23] = { "Fuel rail pressure", 2, function(a, b) return word(a, b) * 10 .. " kPa" end },
  [0x2C] = { "Exhaust gas recirculation", 1, percent },
  [0x2D] = { "Exhaust gas recirculation error", 1, trim },
  [0x2E] = { "Evaporative purge", 1, percent },
  [0x2F] = { "Fuel level", 1, percent },
  [0x30] = { "Warm-ups since faults cleared", 1, function(a) return tostring(a) end },
  [0x31] = { "Distance since faults cleared", 2, function(a, b) return word(a, b) .. " km" end },
  [0x32] = { "Evaporative system pressure", 2, function(a, b) return format("%.2f Pa", signed_word(a, b) / 4) end },
  [0x33] = { "Air pressure", 1, function(a) return a .. " kPa" end },
  [0x41] = { "Status this drive cycle", 4 },
  [0x42] = { "Supply voltage", 2, function(a, b) return format("%.3f V", word(a, b) / 1000) end },
  [0x43] = { "Absolute load", 2, function(a, b) return format("%.1f %%", word(a, b) * 100 / 255) end },
  [0x44] = { "Commanded air-fuel ratio", 2, function(a, b) return format("%.3f", word(a, b) / 32768) end },
  [0x45] = { "Relative throttle position", 1, percent },
  [0x46] = { "Ambient temperature", 1, celsius },
  [0x47] = { "Absolute throttle position B", 1, percent },
  [0x48] = { "Absolute throttle position C", 1, percent },
  [0x49] = { "Accelerator pedal position D", 1, percent },
  [0x4A] = { "Accelerator pedal position E", 1, percent },
  [0x4B] = { "Accelerator pedal position F", 1, percent },
  [0x4C] = { "Commanded throttle", 1, percent },
  [0x4D] = { "Time with warning lamp on", 2, function(a, b) return word(a, b) .. " min" end },
  [0x4E] = { "Time since faults cleared", 2, function(a, b) return word(a, b) .. " min" end },
  [0x4F] = { "Highest values used", 4 },
  [0x50] = { "Highest air flow used", 4 },
  [0x51] = { "Fuel type", 1 },
  [0x52] = { "Ethanol in fuel", 1, percent },
  [0x53] = { "Absolute evaporative system pressure", 2, function(a, b) return format("%.3f kPa", word(a,
      b) / 200) end },
  [0x54] = { "Evaporative system pressure", 2, function(a, b) return signed_word(a, b) .. " Pa" end },
  [0x55] = { "Second sensor trim short term, banks 1 and 3", 2 },
  [0x56] = { "Second sensor trim long term, banks 1 and 3", 2 },
  [0x57] = { "Second sensor trim short term, banks 2 and 4", 2 },
  [0x58] = { "Second sensor trim long term, banks 2 and 4", 2 },
  [0x59] = { "Fuel rail absolute pressure", 2, function(a, b) return word(a, b) * 10 .. " kPa" end },
  [0x5A] = { "Relative accelerator position", 1, percent },
  [0x5B] = { "Hybrid battery charge", 1, percent },
  [0x5C] = { "Oil temperature", 1, celsius },
  [0x5D] = { "Injection timing", 2, function(a, b) return format("%.2f%s", word(a, b) / 128 - 210, DEGREES) end },
  [0x5F] = { "Emission standard", 1 },
  [0x5E] = { "Fuel rate", 2, function(a, b) return format("%.2f L/h", word(a, b) / 20) end },
}
for i, name in ipairs(FUEL_TRIMS) do PARAMETERS[0x05 + i] = { "Fuel trim " .. name, 1, trim } end
for i = 0, 7 do
  PARAMETERS[0x14 + i] = { "Oxygen sensor " .. i + 1, 2, function(a) return format("%.3f V", a / 200) end }
  PARAMETERS[0x20 * i] = { "Supported parameters", 4 }
  PARAMETERS[0x24 + i] = { "Oxygen sensor " .. i + 1, 4, function(a, b, c, d)
    return format("%s, %.3f V", ratio(a, b), (c * 256 + d) * 8 / 65536)
  end }
  PARAMETERS[0x34 + i] = { "Oxygen sensor " .. i + 1, 4, function(a, b, c, d)
    return format("%s, %.3f mA", ratio(a, b), (c * 256 + d) / 256 - 128)
  end }
end
for i = 0, 3 do
  PARAMETERS[0x3C + i] = { "Catalyst temperature " .. i + 1, 2, function(a, b)
    return format("%.1f %sC", (a * 256 + b) / 10 - 40, DEGREES)
  end }
end

local function text_value(s) return { byte(s, 1, -1) } end

local function named(value, digits, name)
  local number = format("0x%0" .. digits .. "X", value)
  return name ~= nil and number .. " " .. name or number
end

local function hex_text(bytes, first, last)
  local shown = {}
  for i = first, min(last, first + MOST_BYTES_SHOWN - 1) do shown[#shown + 1] = format("%02X", bytes[i]) end
  local all = concat(shown, " ")
  local count = last - first + 1
  return count > MOST_BYTES_SHOWN and format("%s ... (%d bytes)", all, count) or all
end

local function readable_text(bytes, first, last)
  local stop = last
  while stop >= first and (bytes[stop] == 0 or bytes[stop] == 0xFF) do stop = stop - 1 end
  if stop - first + 1 < LEAST_TEXT then return nil end
  local shown = {}
  for i = first, stop do
    if bytes[i] < 0x20 or bytes[i] > 0x7E then return nil end
    if i < first + MOST_TEXT_SHOWN then shown[#shown + 1] = char(bytes[i]) end
  end
  local all = '"' .. concat(shown) .. '"'
  local count = stop - first + 1
  return count > MOST_TEXT_SHOWN and format("%s ... (%d bytes)", all, count) or all
end

local function data_text(bytes, first, last)
  if last < first then return "empty" end
  return readable_text(bytes, first, last) or hex_text(bytes, first, last)
end

local function text_without_gaps(bytes, first, last)
  local kept = {}
  for i = first, last do
    if bytes[i] ~= 0 then kept[#kept + 1] = bytes[i] end
  end
  return data_text(kept, 1, #kept)
end

local function big_endian(bytes, first, last)
  local v = 0
  for i = first, last do v = v * 256 + bytes[i] end
  return v
end

local function number_text(bytes, first, last)
  local shown = {}
  for i = first, last do shown[#shown + 1] = format("%02X", bytes[i]) end
  return "0x" .. concat(shown)
end

local function size_text(bytes, first, last)
  if last - first + 1 > BYTES_OF_EXACT_NUMBER then return number_text(bytes, first, last) end
  return format("%.0f", big_endian(bytes, first, last))
end

local function fault_text(high, low, detail)
  local code = format("%s%d%X%02X", char(byte("PCBU", floor(high / 64) + 1)), floor(high / 16) % 4, high % 16, low)
  return detail ~= nil and format("%s-%02X", code, detail) or code
end

local function status_text(status)
  local set = {}
  for i, name in ipairs(STATUS_BITS) do
    if floor(status / 2 ^ (i - 1)) % 2 == 1 then set[#set + 1] = name end
  end
  return #set > 0 and concat(set, ", ") or "nothing set"
end

local function kind_of_id(header)
  local id = header % EXTENDED_ID
  if header >= HAS_ADDRESS then return "addressed" end
  if header < EXTENDED_ID then return id >= 0x7E0 and id <= 0x7EF and "obd" or id == 0x7DF and "all" or "other" end
  local group = floor(id / 0x10000)
  return group == PHYSICAL_ADDRESSING and "physical" or group == FUNCTIONAL_ADDRESSING and "all" or "other"
end

local function are_pair(request, answer)
  local kind = kind_of_id(request)
  if kind ~= kind_of_id(answer) or kind == "other" or kind == "all" then return nil end
  if kind == "obd" then return request + 8 == answer end
  local request_id, answer_id = request % EXTENDED_ID, answer % EXTENDED_ID
  if kind == "physical" then
    return request_id % 256 == floor(answer_id / 256) % 256 and floor(request_id / 256) % 256 == answer_id % 256
  end
  local request_address, answer_address = floor(request / 2 ^ 32) % 256, floor(answer / 2 ^ 32) % 256
  return request_id % 256 == answer_address and answer_id % 256 == request_address
end

local function asks_for(request, data_id)
  for i = 2, #request - 1, 2 do
    if word(request[i], request[i + 1]) == data_id then return true end
  end
  return false
end

local function kind_text(service, kind)
  if service == 0x27 then
    return format(kind % 2 == 1 and "Request seed, level %d" or "Send key, level %d", floor((kind + 1) / 2))
  end
  local names = KINDS[service]
  return named(kind, 2, names ~= nil and names[kind] or nil)
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, BEGIN, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.DAMAGED

  local begin, stop, sender = nil, 0, 0
  local bytes, begins, ends = {}, {}, {}
  local asked = {}
  local longest_wait = SECONDS_OF_LONGEST_WAIT * sig.facts.sample_rate_millihertz / 1000

  local function field(first, last, cls, value) emit(begins[first], ends[last], ROW_FIELDS, cls, value or 0) end
  local function words(first, last, cls, s) field(first, last, cls, text_value(s)) end
  local function whole(row, cls, value) emit(begin, stop, row, cls, value or 0) end
  local function result(cls, s) whole(ROW_RESULTS, cls, text_value(s)) end
  local function part_result(first, last, cls, s) emit(begins[first], ends[last], ROW_RESULTS, cls, text_value(s)) end
  local function data(first, last)
    if last >= first then words(first, last, CLASS.DATA, data_text(bytes, first, last)) end
  end
  local function has(count)
    if #bytes >= count then return true end
    whole(ROW_ERRORS, CLASS.TOO_SHORT, #bytes + count * 2 ^ 32)
    return false
  end

  local function data_id(at)
    local id = word(bytes[at], bytes[at + 1])
    words(at, at + 1, CLASS.DATA_ID, named(id, 4, DATA_IDS[id]))
    return id
  end
  local function id_text(id)
    return DATA_IDS[id] ~= nil and format("0x%04X (%s)", id, DATA_IDS[id]) or format("0x%04X", id)
  end
  local function address_and_size(at)
    local lengths = bytes[at]
    local size_bytes, address_length = floor(lengths / 16), lengths % 16
    if address_length == 0 or not has(at + address_length + size_bytes) then return at + 1 end
    words(at + 1, at + address_length, CLASS.ADDRESS, number_text(bytes, at + 1, at + address_length))
    local first = at + address_length + 1
    if size_bytes > 0 then
      words(first, first + size_bytes - 1, CLASS.SIZE, size_text(bytes, first, first + size_bytes - 1))
    end
    return first + size_bytes
  end

  local function fault_with_status(at)
    local code = fault_text(bytes[at], bytes[at + 1], bytes[at + 2])
    words(at, at + 2, CLASS.FAULT, code)
    words(at + 3, at + 3, CLASS.STATUS, status_text(bytes[at + 3]))
    part_result(at, at + 3, CLASS.FAULT_FOUND, code .. ": " .. status_text(bytes[at + 3]))
  end

  local function remember(service)
    asked[service] = asked[service] or {}
    asked[service][sender] = { bytes = bytes, time = stop }
  end
  local function likelihood(request_id, request, data_id)
    local pair = are_pair(request_id, sender)
    local score = UNKNOWN_PAIR
    if pair then
      score = SAME_PAIR
    elseif kind_of_id(request_id) == "all" then
      score = ASKS_ALL
    elseif pair == false then
      return 0
    end
    return score + (data_id ~= nil and asks_for(request.bytes, data_id) and ASKS_FOR_THAT_DATA or 0)
  end
  local function likely_questions(service, data_id)
    local likely, best_score = {}, 0
    for request_id, request in pairs(asked[service] or {}) do
      if begin - request.time > longest_wait then
        asked[service][request_id] = nil
      else
        local score = likelihood(request_id, request, data_id)
        if score > best_score then likely, best_score = {}, score end
        if score > 0 and score == best_score then likely[#likely + 1] = request_id end
      end
    end
    return likely
  end
  local function question_of(service, data_id)
    local likely = likely_questions(service, data_id)
    if #likely ~= 1 then return nil end
    local question = asked[service][likely[1]].bytes
    if kind_of_id(likely[1]) ~= "all" then asked[service][likely[1]] = nil end
    return question
  end
  local function wait_longer(service)
    for _, request_id in ipairs(likely_questions(service)) do asked[service][request_id].time = stop end
  end

  local function place_before(data_id, first)
    for i = first, #bytes - 1 do
      if word(bytes[i], bytes[i + 1]) == data_id then return i - 1 end
    end
    return nil
  end

  local function read_answer()
    local request = question_of(0x22, word(bytes[2], bytes[3]))
    local ids, next_id = {}, 1
    if request ~= nil then
      for i = 2, #request - 1, 2 do ids[#ids + 1] = word(request[i], request[i + 1]) end
    end
    local at = 2
    while at + 1 <= #bytes do
      local id = data_id(at)
      local place = nil
      for i = next_id, #ids do
        if ids[i] == id then
          place = i
          break
        end
      end
      if request ~= nil and not asks_for(request, id) then whole(ROW_ERRORS, CLASS.NOT_ASKED, id) end
      next_id = (place or next_id) + 1
      local last = nil
      for i = next_id, #ids do
        last = last or place_before(ids[i], at + 3)
      end
      last = last or #bytes
      data(at + 2, last)
      part_result(at, last, CLASS.READ, id_text(id) .. " = " .. data_text(bytes, at + 2, last))
      at = last + 1
    end
  end

  local function fault_memory_answer(kind)
    if (kind == 0x01 or kind == 0x07 or kind == 0x11 or kind == 0x12) and has(6) then
      field(3, 3, CLASS.MASK, bytes[3])
      field(5, 6, CLASS.COUNT, word(bytes[5], bytes[6]))
    elseif kind == 0x02 or (kind >= 0x0A and kind <= 0x0F) or kind == 0x13 or kind == 0x15 then
      if not has(3) then return end
      field(3, 3, CLASS.MASK, bytes[3])
      for at = 4, #bytes - 3, 4 do fault_with_status(at) end
      if #bytes == 3 then whole(ROW_RESULTS, CLASS.NO_FAULT) end
      if #bytes > 3 and (#bytes - 3) % 4 ~= 0 then has(#bytes + 4 - (#bytes - 3) % 4) end
    elseif (kind == 0x04 or kind == 0x06) and #bytes >= 6 then
      fault_with_status(3)
      data(7, #bytes)
    else
      data(3, #bytes)
    end
  end

  local function parameter(id, first, at, last)
    local known = PARAMETERS[id]
    if known == nil then
      data(at, last)
      part_result(first, last, CLASS.MEASURED, format("0x%02X = %s", id, hex_text(bytes, at, last)))
      return last + 1
    end
    local stop_at = min(at + known[2] - 1, last)
    data(at, stop_at)
    if stop_at - at + 1 < known[2] then
      has(at + known[2] - 1)
      return last + 1
    end
    local shown
    if id == 0x02 then
      shown = fault_text(bytes[at], bytes[at + 1])
    elseif known[3] ~= nil then
      shown = known[3](bytes[at], bytes[at + 1], bytes[at + 2], bytes[at + 3])
    else
      shown = hex_text(bytes, at, stop_at)
    end
    part_result(first, stop_at, CLASS.MEASURED, known[1] .. " = " .. shown)
    return stop_at + 1
  end
  local function parameter_field(at)
    local known = PARAMETERS[bytes[at]]
    words(at, at, CLASS.PARAMETER, named(bytes[at], 2, known ~= nil and known[1] or nil))
  end

  local function obd_request(service)
    if service == 0x01 then
      for i = 2, #bytes do parameter_field(i) end
    elseif service == 0x02 then
      for i = 2, #bytes, 2 do
        parameter_field(i)
        if i < #bytes then field(i + 1, i + 1, CLASS.FRAME, bytes[i + 1]) end
      end
    elseif service == 0x09 then
      for i = 2, #bytes do words(i, i, CLASS.PARAMETER, named(bytes[i], 2, INFORMATION[bytes[i]])) end
    else
      data(2, #bytes)
    end
  end
  local function obd_faults()
    if not has(2) then return end
    field(2, 2, CLASS.COUNT, bytes[2])
    if bytes[2] == 0 then whole(ROW_RESULTS, CLASS.NO_FAULT) end
    if not has(2 + 2 * bytes[2]) then return end
    for i = 1, bytes[2] do
      local at = 1 + 2 * i
      local code = fault_text(bytes[at], bytes[at + 1])
      words(at, at + 1, CLASS.FAULT, code)
      part_result(at, at + 1, CLASS.FAULT_FOUND, code)
    end
  end
  local function vehicle_information()
    if not has(2) then return end
    local id = bytes[2]
    words(2, 2, CLASS.PARAMETER, named(id, 2, INFORMATION[id]))
    if id % 32 == 0 or #bytes < 4 then
      data(3, #bytes)
      return
    end
    field(3, 3, CLASS.COUNT, bytes[3])
    data(4, #bytes)
    local each = (#bytes - 3) / bytes[3]
    if INFORMATION[id] == nil or bytes[3] == 0 or each % 1 ~= 0 then return end
    for i = 0, bytes[3] - 1 do
      local first, last = 4 + i * each, 3 + (i + 1) * each
      local text = id == ECU_NAME and text_without_gaps(bytes, first, last) or data_text(bytes, first, last)
      part_result(first, last, CLASS.VEHICLE, INFORMATION[id] .. " = " .. text)
    end
  end
  local function obd_answer(service)
    if service == 0x01 then
      local at = 2
      while at <= #bytes do
        parameter_field(at)
        at = parameter(bytes[at], at, at + 1, #bytes)
      end
    elseif service == 0x02 then
      local at = 2
      while at + 1 <= #bytes do
        parameter_field(at)
        field(at + 1, at + 1, CLASS.FRAME, bytes[at + 1])
        at = parameter(bytes[at], at, at + 2, #bytes)
      end
    elseif service == 0x03 or service == 0x07 or service == 0x0A then
      obd_faults()
    elseif service == 0x09 then
      vehicle_information()
    else
      data(2, #bytes)
    end
  end

  local function sub_function(service, is_request)
    if not has(2) then return nil end
    local kind = bytes[2] % 128
    words(2, 2, CLASS.KIND, kind_text(service, kind))
    if is_request and bytes[2] >= 128 then field(2, 2, CLASS.NO_ANSWER_WANTED) end
    return kind
  end

  local function request(service)
    local kind = HAS_KIND[service] and sub_function(service, true) or nil
    if service < 0x10 then
      obd_request(service)
    elseif service == 0x22 then
      if has(3) then
        for i = 2, #bytes - 1, 2 do data_id(i) end
      end
    elseif service == 0x2E or service == 0x24 or service == 0x2F then
      if has(3) then
        data_id(2)
        data(4, #bytes)
      end
    elseif service == 0x31 and has(4) then
      local id = word(bytes[3], bytes[4])
      words(3, 4, CLASS.ROUTINE, named(id, 4, ROUTINES[id]))
      data(5, #bytes)
    elseif service == 0x27 and kind ~= nil then
      if #bytes > 2 then words(3, #bytes, kind % 2 == 1 and CLASS.DATA or CLASS.KEY, hex_text(bytes, 3, #bytes)) end
    elseif service == 0x14 then
      if has(4) then words(2, 4, CLASS.GROUP, format("0x%06X", big_endian(bytes, 2, 4))) end
    elseif service == 0x23 or service == 0x3D then
      if has(2) then data(address_and_size(2), #bytes) end
    elseif service == 0x34 or service == 0x35 then
      if has(3) then
        field(2, 2, CLASS.FORMAT, bytes[2])
        address_and_size(3)
      end
    elseif service == 0x36 then
      if has(2) then
        field(2, 2, CLASS.BLOCK, bytes[2])
        data(3, #bytes)
      end
    elseif service == 0x19 and kind ~= nil then
      if (kind <= 0x02 or kind == 0x0F or (kind >= 0x11 and kind <= 0x13)) and #bytes >= 3 then
        field(3, 3, CLASS.MASK, bytes[3])
      elseif (kind == 0x04 or kind == 0x06) and #bytes >= 5 then
        words(3, 5, CLASS.FAULT, fault_text(bytes[3], bytes[4], bytes[5]))
        data(6, #bytes)
      else
        data(3, #bytes)
      end
    else
      data(kind ~= nil and 3 or 2, #bytes)
    end
  end

  local function answer(service)
    local kind = HAS_KIND[service] and sub_function(service, false) or nil
    if service < 0x10 then
      obd_answer(service)
    elseif service == 0x10 and kind ~= nil then
      if #bytes >= 6 then
        words(3, 6, CLASS.TIMES, format("%d ms, %d ms after pending", word(bytes[3], bytes[4]), word(bytes[5],
              bytes[6]) * 10))
      end
      result(CLASS.SESSION, KINDS[0x10][kind] or named(kind, 2))
    elseif service == 0x22 then
      if has(3) then read_answer() end
    elseif service == 0x2E then
      if has(3) then
        local id = data_id(2)
        local question = question_of(service, id)
        if question ~= nil and #question >= 3 and word(question[2], question[3]) == id then
          result(CLASS.WRITTEN, id_text(id) .. " = " .. data_text(question, 4, #question))
        else
          result(CLASS.WRITTEN, id_text(id))
        end
      end
    elseif service == 0x24 or service == 0x2F then
      if has(3) then
        data_id(2)
        data(4, #bytes)
      end
    elseif service == 0x31 and has(4) then
      local id = word(bytes[3], bytes[4])
      words(3, 4, CLASS.ROUTINE, named(id, 4, ROUTINES[id]))
      data(5, #bytes)
    elseif service == 0x27 and kind ~= nil then
      if #bytes > 2 then words(3, #bytes, CLASS.SEED, hex_text(bytes, 3, #bytes)) end
    elseif service == 0x19 and kind ~= nil then
      fault_memory_answer(kind)
    elseif (service == 0x34 or service == 0x35) and #bytes >= 3 then
      local last = 2 + floor(bytes[2] / 16)
      if last > 2 and last <= 8 and has(last) then
        words(3, last, CLASS.SIZE, size_text(bytes, 3, last))
      end
    elseif service == 0x36 then
      if has(2) then
        field(2, 2, CLASS.BLOCK, bytes[2])
        data(3, #bytes)
      end
    else
      data(kind ~= nil and 3 or 2, #bytes)
    end
  end

  local function refusal()
    if not has(3) then return end
    local service, reason = bytes[2], bytes[3]
    local name = SERVICES[service] or named(service, 2)
    local why = named(reason, 2, REFUSALS[reason])
    if reason == 0x78 then
      whole(ROW_SERVICES, CLASS.PENDING, text_value(name))
      wait_longer(service)
    else
      whole(ROW_SERVICES, CLASS.REFUSED, text_value(name .. ": " .. why))
      question_of(service)
    end
    words(2, 2, CLASS.SERVICE, name)
    words(3, 3, CLASS.REASON, why)
  end

  local function message()
    local first = bytes[1]
    if first == nil then return end
    if first == 0x7F then
      refusal()
      return
    end
    local is_answer = floor(first / 64) % 2 == 1
    local service = is_answer and first - 64 or first
    if SERVICES[service] == nil then
      whole(ROW_SERVICES, is_answer and CLASS.UNKNOWN_ANSWER or CLASS.UNKNOWN_REQUEST, service)
      data(2, #bytes)
      return
    end
    whole(ROW_SERVICES, (is_answer and CLASS.FIRST_ANSWER or CLASS.FIRST_REQUEST) + service)
    if is_answer then
      answer(service)
    else
      request(service)
      if service == 0x22 or service == 0x2E then remember(service) end
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      begin, sender = b, value
      bytes, begins, ends = {}, {}, {}
    elseif kind == DATA then
      local n = #bytes + 1
      bytes[n], begins[n], ends[n] = value, b, e
    elseif kind == BOUNDARY and begin ~= nil then
      stop = e
      if flags % (2 * DAMAGED) >= DAMAGED then
        whole(ROW_ERRORS, CLASS.DAMAGED)
      else
        message()
      end
      begin = nil
    end
    sig.settle(begin or b)
  end
end

local IN_SERVICES, IN_FIELDS, IN_RESULTS, IN_ERRORS = { ROW_SERVICES }, { ROW_FIELDS }, { ROW_RESULTS }, { ROW_ERRORS }

local classes = {
  { id = CLASS.REFUSED, name = "Refused", format = "text", role = "error", rows = IN_SERVICES },
  { id = CLASS.PENDING, name = "Answer pending", format = "text", role = "info", rows = IN_SERVICES },
  { id = CLASS.UNKNOWN_REQUEST, name = "Unknown request", format = "hex", hex_digits = 2, role = "info",
      rows = IN_SERVICES },
  { id = CLASS.UNKNOWN_ANSWER, name = "Unknown answer to", format = "hex", hex_digits = 2, role = "info",
      rows = IN_SERVICES },
  { id = CLASS.SERVICE, name = "Service", format = "text", role = "control", rows = IN_FIELDS },
  { id = CLASS.KIND, name = "Kind", format = "text", role = "control", rows = IN_FIELDS },
  { id = CLASS.DATA_ID, name = "Data ID", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.DATA, name = "Data", format = "text", role = "data", rows = IN_FIELDS },
  { id = CLASS.ADDRESS, name = "Address", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.SIZE, name = "Size", format = "text", role = "info", rows = IN_FIELDS },
  { id = CLASS.REASON, name = "Reason", format = "text", role = "error", rows = IN_FIELDS },
  { id = CLASS.FAULT, name = "Fault code", format = "text", role = "error", rows = IN_FIELDS },
  { id = CLASS.STATUS, name = "Status", format = "text", role = "info", rows = IN_FIELDS },
  { id = CLASS.ROUTINE, name = "Routine", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.SEED, name = "Seed", format = "text", role = "data", rows = IN_FIELDS },
  { id = CLASS.KEY, name = "Key", format = "text", role = "data", rows = IN_FIELDS },
  { id = CLASS.BLOCK, name = "Block", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS.FORMAT, name = "Data format", format = "hex", hex_digits = 2, role = "info", rows = IN_FIELDS },
  { id = CLASS.TIMES, name = "Answer within", format = "text", role = "info", rows = IN_FIELDS },
  { id = CLASS.PARAMETER, name = "Parameter", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.FRAME, name = "Frame", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS.COUNT, name = "Count", format = "decimal", role = "info", rows = IN_FIELDS },
  { id = CLASS.GROUP, name = "Group", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.NO_ANSWER_WANTED, name = "No answer wanted", role = "info", rows = IN_FIELDS },
  { id = CLASS.MASK, name = "Status mask", format = "hex", hex_digits = 2, role = "info", rows = IN_FIELDS },
  { id = CLASS.READ, name = "Read", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.WRITTEN, name = "Written", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.MEASURED, name = "Measured", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.FAULT_FOUND, name = "Fault", format = "text", role = "error", rows = IN_RESULTS },
  { id = CLASS.NO_FAULT, name = "No faults", role = "ok", rows = IN_RESULTS },
  { id = CLASS.SESSION, name = "Session", format = "text", role = "control", rows = IN_RESULTS },
  { id = CLASS.VEHICLE, name = "Vehicle", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.TOO_SHORT, name = "Too short", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
  { id = CLASS.DAMAGED, name = "Damaged message", role = "error", rows = IN_ERRORS },
  { id = CLASS.NOT_ASKED, name = "Data ID not asked for", format = "hex", hex_digits = 4, role = "error",
      rows = IN_ERRORS },
}
for service = 0, 0xFF do
  local name = SERVICES[service]
  if name ~= nil then
    classes[#classes + 1] = { id = CLASS.FIRST_REQUEST + service, name = name, role = "control", rows = IN_SERVICES }
    classes[#classes + 1] = { id = CLASS.FIRST_ANSWER + service, name = "Answer to " .. name, role = "ok",
                              rows = IN_SERVICES }
  end
end

decoder {
  name = "uds",
  display = "UDS",
  version = "0.6.0",
  protocols = { "isotp" },
  inputs = {
    { name = "in", description = "ISO-TP messages", type = "packets", width = 8, display = "Input" },
  },
  classes = classes,
  rows = {
    { id = ROW_SERVICES, name = "Services" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_RESULTS, name = "Results" }, { id = ROW_ERRORS, name = "Errors" },
  },
  told_late_rows = { ROW_FIELDS, ROW_RESULTS },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_FRAME) end,
  decode = decode,
}
