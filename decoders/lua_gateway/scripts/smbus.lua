-- SPDX-License-Identifier: MIT

local ROW_OPERATIONS, ROW_FIELDS, ROW_VALUES, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  QUICK_COMMAND = 0, SEND_BYTE = 1, RECEIVE_BYTE = 2, WRITE_BYTE = 3, WRITE_WORD = 4, READ_BYTE = 5, READ_WORD = 6,
  BLOCK_WRITE = 7, BLOCK_READ = 8, PROCESS_CALL = 9, BLOCK_PROCESS_CALL = 10, WRITE = 11, READ = 12, WRITE_AND_READ = 13,
  ALERT_RESPONSE = 14, HOST_NOTIFY = 15, INCOMPLETE = 16,
  ADDRESS = 32, HOST_ADDRESS = 33, ALERT_ADDRESS = 34, DEFAULT_ADDRESS = 35, COMMAND = 36, COUNT = 37, DATA = 38, PEC = 39,
  DATA_OR_PEC = 40,
  VALUE = 48,
  WRONG_PEC = 64, NO_ANSWER = 65, WRONG_LENGTH = 66, REFUSED = 67, DAMAGED = 68,
}

local OPERATIONS = {
  { CLASS.QUICK_COMMAND, "Quick command" }, { CLASS.SEND_BYTE, "Send byte" }, { CLASS.RECEIVE_BYTE, "Receive byte" },
  { CLASS.WRITE_BYTE, "Write byte" }, { CLASS.WRITE_WORD, "Write word" }, { CLASS.READ_BYTE, "Read byte" },
  { CLASS.READ_WORD, "Read word" }, { CLASS.BLOCK_WRITE, "Block write" }, { CLASS.BLOCK_READ, "Block read" },
  { CLASS.PROCESS_CALL, "Process call" }, { CLASS.BLOCK_PROCESS_CALL, "Block process call" }, { CLASS.WRITE, "Write" },
  { CLASS.READ, "Read" }, { CLASS.WRITE_AND_READ, "Write and read" }, { CLASS.ALERT_RESPONSE, "Alert response" },
  { CLASS.HOST_NOTIFY, "Host notify" },
}

local HOST, CHARGER, BATTERY, ALERT_RESPONSE, DEVICE_DEFAULT = 0x08, 0x09, 0x0B, 0x0C, 0x61

local ADDRESS_CLASS = { [HOST] = CLASS.HOST_ADDRESS, [ALERT_RESPONSE] = CLASS.ALERT_ADDRESS, [DEVICE_DEFAULT] = CLASS.DEFAULT_ADDRESS }
local ADDRESS_NAME = { [HOST] = " (host)", [ALERT_RESPONSE] = " (alert response)", [DEVICE_DEFAULT] = " (device default)" }

local PMBUS = [[
code name written read kind
00 PAGE 1 1 page
01 OPERATION 1 1
02 ON_OFF_CONFIG 1 1
03 CLEAR_FAULTS 0 -
04 PHASE 1 1
05 PAGE_PLUS_WRITE b - page_plus
06 PAGE_PLUS_READ - p
07 ZONE_CONFIG 2 2
08 ZONE_ACTIVE 2 2
10 WRITE_PROTECT 1 1
11 STORE_DEFAULT_ALL 0 -
12 RESTORE_DEFAULT_ALL 0 - restore
13 STORE_DEFAULT_CODE 1 -
14 RESTORE_DEFAULT_CODE 1 - restore
15 STORE_USER_ALL 0 -
16 RESTORE_USER_ALL 0 - restore
17 STORE_USER_CODE 1 -
18 RESTORE_USER_CODE 1 - restore
19 CAPABILITY - 1
1A QUERY - p
1B SMBALERT_MASK 2 p
20 VOUT_MODE 1 1 vout_mode
21 VOUT_COMMAND 2 2 volt
22 VOUT_TRIM 2 2 volt_offset
23 VOUT_CAL_OFFSET 2 2 volt_offset
24 VOUT_MAX 2 2 volt
25 VOUT_MARGIN_HIGH 2 2 volt_limit
26 VOUT_MARGIN_LOW 2 2 volt_limit
27 VOUT_TRANSITION_RATE 2 2 mV/us
28 VOUT_DROOP 2 2 mOhm
29 VOUT_SCALE_LOOP 2 2 number
2A VOUT_SCALE_MONITOR 2 2 number
2B VOUT_MIN 2 2 volt
30 COEFFICIENTS - p
31 POUT_MAX 2 2 W
32 MAX_DUTY 2 2 %
33 FREQUENCY_SWITCH 2 2 kHz
34 POWER_MODE 1 1
35 VIN_ON 2 2 V
36 VIN_OFF 2 2 V
37 INTERLEAVE 2 2
38 IOUT_CAL_GAIN 2 2 mOhm
39 IOUT_CAL_OFFSET 2 2 A
3A FAN_CONFIG_1_2 1 1
3B FAN_COMMAND_1 2 2 RPM_or_%
3C FAN_COMMAND_2 2 2 RPM_or_%
3D FAN_CONFIG_3_4 1 1
3E FAN_COMMAND_3 2 2 RPM_or_%
3F FAN_COMMAND_4 2 2 RPM_or_%
40 VOUT_OV_FAULT_LIMIT 2 2 volt_limit
41 VOUT_OV_FAULT_RESPONSE 1 1
42 VOUT_OV_WARN_LIMIT 2 2 volt_limit
43 VOUT_UV_WARN_LIMIT 2 2 volt_limit
44 VOUT_UV_FAULT_LIMIT 2 2 volt_limit
45 VOUT_UV_FAULT_RESPONSE 1 1
46 IOUT_OC_FAULT_LIMIT 2 2 A
47 IOUT_OC_FAULT_RESPONSE 1 1
48 IOUT_OC_LV_FAULT_LIMIT 2 2 volt
49 IOUT_OC_LV_FAULT_RESPONSE 1 1
4A IOUT_OC_WARN_LIMIT 2 2 A
4B IOUT_UC_FAULT_LIMIT 2 2 A
4C IOUT_UC_FAULT_RESPONSE 1 1
4F OT_FAULT_LIMIT 2 2 C
50 OT_FAULT_RESPONSE 1 1
51 OT_WARN_LIMIT 2 2 C
52 UT_WARN_LIMIT 2 2 C
53 UT_FAULT_LIMIT 2 2 C
54 UT_FAULT_RESPONSE 1 1
55 VIN_OV_FAULT_LIMIT 2 2 V
56 VIN_OV_FAULT_RESPONSE 1 1
57 VIN_OV_WARN_LIMIT 2 2 V
58 VIN_UV_WARN_LIMIT 2 2 V
59 VIN_UV_FAULT_LIMIT 2 2 V
5A VIN_UV_FAULT_RESPONSE 1 1
5B IIN_OC_FAULT_LIMIT 2 2 A
5C IIN_OC_FAULT_RESPONSE 1 1
5D IIN_OC_WARN_LIMIT 2 2 A
5E POWER_GOOD_ON 2 2 volt_limit
5F POWER_GOOD_OFF 2 2 volt_limit
60 TON_DELAY 2 2 ms
61 TON_RISE 2 2 ms
62 TON_MAX_FAULT_LIMIT 2 2 ms
63 TON_MAX_FAULT_RESPONSE 1 1
64 TOFF_DELAY 2 2 ms
65 TOFF_FALL 2 2 ms
66 TOFF_MAX_WARN_LIMIT 2 2 ms
68 POUT_OP_FAULT_LIMIT 2 2 W
69 POUT_OP_FAULT_RESPONSE 1 1
6A POUT_OP_WARN_LIMIT 2 2 W
6B PIN_OP_WARN_LIMIT 2 2 W
78 STATUS_BYTE 1 1
79 STATUS_WORD 2 2
7A STATUS_VOUT 1 1
7B STATUS_IOUT 1 1
7C STATUS_INPUT 1 1
7D STATUS_TEMPERATURE 1 1
7E STATUS_CML 1 1
7F STATUS_OTHER 1 1
80 STATUS_MFR_SPECIFIC 1 1
81 STATUS_FANS_1_2 1 1
82 STATUS_FANS_3_4 1 1
83 READ_KWH_IN - 4
84 READ_KWH_OUT - 4
85 READ_KWH_CONFIG 2 2
86 READ_EIN - b
87 READ_EOUT - b
88 READ_VIN - 2 V
89 READ_IIN - 2 A
8A READ_VCAP - 2 V
8B READ_VOUT - 2 volt
8C READ_IOUT - 2 A
8D READ_TEMPERATURE_1 - 2 C
8E READ_TEMPERATURE_2 - 2 C
8F READ_TEMPERATURE_3 - 2 C
90 READ_FAN_SPEED_1 - 2 RPM
91 READ_FAN_SPEED_2 - 2 RPM
92 READ_FAN_SPEED_3 - 2 RPM
93 READ_FAN_SPEED_4 - 2 RPM
94 READ_DUTY_CYCLE - 2 %
95 READ_FREQUENCY - 2 kHz
96 READ_POUT - 2 W
97 READ_PIN - 2 W
98 PMBUS_REVISION - 1 revision
99 MFR_ID b b text
9A MFR_MODEL b b text
9B MFR_REVISION b b text
9C MFR_LOCATION b b text
9D MFR_DATE b b text
9E MFR_SERIAL b b text
9F APP_PROFILE_SUPPORT - b
A0 MFR_VIN_MIN 2 2 V
A1 MFR_VIN_MAX 2 2 V
A2 MFR_IIN_MAX 2 2 A
A3 MFR_PIN_MAX 2 2 W
A4 MFR_VOUT_MIN 2 2 V
A5 MFR_VOUT_MAX 2 2 V
A6 MFR_IOUT_MAX 2 2 A
A7 MFR_POUT_MAX 2 2 W
A8 MFR_TAMBIENT_MAX 2 2 C
A9 MFR_TAMBIENT_MIN 2 2 C
AA MFR_EFFICIENCY_LL b b
AB MFR_EFFICIENCY_HL b b
AC MFR_PIN_ACCURACY 1 1
AD IC_DEVICE_ID b b text
AE IC_DEVICE_REV b b text
C0 MFR_MAX_TEMP_1 2 2 C
C1 MFR_MAX_TEMP_2 2 2 C
C2 MFR_MAX_TEMP_3 2 2 C
FE MFR_SPECIFIC_COMMAND_EXT x x
FF PMBUS_COMMAND_EXT x x
]]

local SMART_BATTERY = [[
code name written read kind
00 ManufacturerAccess 2 2
01 RemainingCapacityAlarm 2 2 capacity
02 RemainingTimeAlarm 2 2 minutes
03 BatteryMode 2 2 battery_mode
04 AtRate 2 2 rate
05 AtRateTimeToFull - 2 minutes_charging
06 AtRateTimeToEmpty - 2 minutes_discharging
07 AtRateOK - 2 yes_no
08 Temperature - 2 tenth_kelvin
09 Voltage - 2 battery_mV
0A Current - 2 battery_mA
0B AverageCurrent - 2 battery_mA
0C MaxError - 2 percent
0D RelativeStateOfCharge - 2 percent
0E AbsoluteStateOfCharge - 2 percent
0F RemainingCapacity - 2 capacity
10 FullChargeCapacity - 2 capacity
11 RunTimeToEmpty - 2 minutes_discharging
12 AverageTimeToEmpty - 2 minutes_discharging
13 AverageTimeToFull - 2 minutes_charging
14 ChargingCurrent - 2 charger_mA
15 ChargingVoltage - 2 charger_mV
16 BatteryStatus - 2
17 CycleCount - 2 count
18 DesignCapacity - 2 capacity
19 DesignVoltage - 2 battery_mV
1A SpecificationInfo - 2 specification
1B ManufactureDate - 2 date
1C SerialNumber - 2
20 ManufacturerName - b text
21 DeviceName - b text
22 DeviceChemistry - b text
23 ManufacturerData - b
2F OptionalMfgFunction5 b b
3C OptionalMfgFunction4 2 2
3D OptionalMfgFunction3 2 2
3E OptionalMfgFunction2 2 2
3F OptionalMfgFunction1 2 2
]]

local SMART_CHARGER = [[
code name written read kind
14 ChargingCurrent 2 - charger_mA
15 ChargingVoltage 2 - charger_mV
16 AlarmWarning 2 -
]]

local SMART_HOST = [[
code name written read kind
16 AlarmWarning 2 -
]]

local LINEAR_UNITS = {
  ["V"] = " V", ["A"] = " A", ["W"] = " W", ["C"] = " \u{B0}C", ["%"] = " %", ["kHz"] = " kHz", ["ms"] = " ms", ["RPM"] = " RPM",
  ["RPM_or_%"] = " RPM or %", ["mOhm"] = " m\u{3A9}", ["mV/us"] = " mV/\u{B5}s", ["number"] = "",
}

local VOUT_FORMATS = { [1] = "VID code", [2] = "direct format", [3] = "half precision" }
local EVERY_PAGE = 0xFF
local NO_PAGE_SEEN = -1

local READ_BIT = 128
local MOST_BYTES_OF_PART = 258
local SECONDS_OF_LONGEST_CLOCK_LOW = 0.035
local TRANSFERS_THAT_PROVE = 3
local POWER_OF_TEN = { [0] = 1, 10, 100, 1000, 10000, 100000 }

local floor, format, byte, char, max, min, ceil = math.floor, string.format, string.byte, string.char, math.max, math.min, math.ceil
local concat = table.concat
local bxor, band, lshift = bit.bxor, bit.band, bit.lshift

local function table_of_commands(text)
  local commands = {}
  for line in text:gmatch("[^\n]+") do
    local code, name, written, read, kind = line:match("^(%x%x) (%S+) (%S) (%S) ?(%S*)$")
    if code then commands[tonumber(code, 16)] = { name = name, written = written, read = read, kind = kind } end
  end
  return commands
end

local function pmbus_commands()
  local commands = table_of_commands(PMBUS)
  for k = 0, 15 do commands[0xB0 + k] = { name = format("USER_DATA_%02d", k), written = "b", read = "b", kind = "" } end
  for code = 0xC4, 0xFD do commands[code] = { name = format("MFR_SPECIFIC_%02X", code), written = "x", read = "x", kind = "" } end
  return commands
end

local CRC8 = {}
for value = 0, 255 do
  local rest = value
  for _ = 1, 8 do rest = band(rest >= 128 and bxor(lshift(rest, 1), 0x07) or lshift(rest, 1), 0xFF) end
  CRC8[value] = rest
end

local function grouped(number)
  return (format("%.0f", number):reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function bytes_text(n) return grouped(n) .. (n == 1 and " byte" or " bytes") end

local function signed(value, bits)
  local range = 2 ^ bits
  return value >= range / 2 and value - range or value
end

local function signed_grouped(number) return (number < 0 and "-" or "") .. grouped(math.abs(number)) end

local function digits_for_steps_of(exponent)
  if exponent >= 0 then return 0 end
  return max(min(-exponent, 2), ceil(-exponent * math.log(2) / math.log(10)))
end

local function scaled_text(mantissa, exponent)
  local digits = digits_for_steps_of(exponent)
  local power = POWER_OF_TEN[digits]
  local shown = floor(math.abs(mantissa) * power * 2 ^ exponent + 0.5)
  local whole = floor(shown / power)
  local text = (mantissa < 0 and "-" or "") .. grouped(whole)
  if digits == 0 then return text end
  return text .. "." .. format("%0" .. digits .. "d", shown - whole * power)
end

local function word_text(word) return format("0x%04X", word) end

local function listed(bytes, first)
  local out = {}
  for k = first, #bytes do out[#out + 1] = format("%02X", bytes[k]) end
  return #out > 0 and concat(out, " ") or "no bytes"
end

local function latin_text(bytes, first)
  if #bytes < first then return "no text" end
  local out = {}
  for k = first, #bytes do
    local c = bytes[k]
    out[#out + 1] = c < 0x80 and char(c) or char(0xC0 + floor(c / 64), 0x80 + c % 64)
  end
  return concat(out)
end

local VALUE_TEXT = {}

function VALUE_TEXT.page(device, word)
  device.page = word
  return format("0x%02X", word)
end

function VALUE_TEXT.restore(device)
  device.modes = {}
end

function VALUE_TEXT.vout_mode(device, mode, _, writing)
  local page = device.page or NO_PAGE_SEEN
  if writing and page == EVERY_PAGE then device.modes = {} end
  device.modes[page] = mode
  local parameter, kind = mode % 32, floor(mode / 32) % 4
  local limits = mode >= 128 and ", limits relative" or ""
  if kind == 0 then return format("linear, exponent %d", signed(parameter, 5)) .. limits end
  if kind == 1 then return format("VID code, table %d", parameter) .. limits end
  return (kind == 2 and "direct" or "half precision") .. limits
end

function VALUE_TEXT.page_plus(device, _, bytes)
  local page, code, mode = bytes[1], bytes[2], bytes[3]
  if code == 0x20 and mode ~= nil then
    if page == EVERY_PAGE then device.modes = {} end
    device.modes[page] = mode
  end
  return listed(bytes, 1)
end

local function mode_of(device) return device.modes[device.page or NO_PAGE_SEEN] or device.modes[EVERY_PAGE] end

local function in_volt_format(device, word, mantissa, relative)
  local mode = mode_of(device)
  if mode == nil then return word_text(word) .. " (VOUT_MODE not known)" end
  local other = VOUT_FORMATS[floor(mode / 32) % 4]
  if other then return format("%s (%s)", word_text(word), other) end
  return scaled_text(mantissa, signed(mode % 32, 5)) .. (relative and mode >= 128 and " x VOUT_COMMAND" or " V")
end

function VALUE_TEXT.volt(device, word) return in_volt_format(device, word, word, false) end
function VALUE_TEXT.volt_limit(device, word) return in_volt_format(device, word, word, true) end
function VALUE_TEXT.volt_offset(device, word) return in_volt_format(device, word, signed(word, 16), false) end

for kind, unit in pairs(LINEAR_UNITS) do
  VALUE_TEXT[kind] = function(device, word)
    local mode = mode_of(device)
    local other = mode and floor(mode / 32) % 4 >= 2 and VOUT_FORMATS[floor(mode / 32) % 4]
    if other then return format("%s (%s)", word_text(word), other) end
    return scaled_text(signed(word % 2048, 11), signed(floor(word / 2048), 5)) .. unit
  end
end

function VALUE_TEXT.revision(_, value)
  local first, second = floor(value / 16), value % 16
  if first > 3 or second > 3 then return format("0x%02X", value) end
  return format("part I 1.%d, part II 1.%d", first, second)
end

function VALUE_TEXT.text(_, _, bytes) return latin_text(bytes, 1) end

function VALUE_TEXT.battery_mode(device, word)
  device.in_power = word >= 0x8000
  return word_text(word)
end

function VALUE_TEXT.capacity(device, word)
  if device.in_power then return grouped(word * 10 * device.volt_scale * device.current_scale) .. " mWh" end
  return grouped(word * device.current_scale) .. " mAh"
end

function VALUE_TEXT.rate(device, word)
  local rate = signed(word, 16)
  if device.in_power then return signed_grouped(rate * 10 * device.volt_scale * device.current_scale) .. " mW" end
  return signed_grouped(rate * device.current_scale) .. " mA"
end

function VALUE_TEXT.battery_mV(device, word) return grouped(word * device.volt_scale) .. " mV" end
function VALUE_TEXT.battery_mA(device, word) return signed_grouped(signed(word, 16) * device.current_scale) .. " mA" end
function VALUE_TEXT.charger_mV(_, word) return word == 0xFFFF and "no limit" or grouped(word) .. " mV" end
function VALUE_TEXT.charger_mA(_, word) return word == 0xFFFF and "no limit" or grouped(word) .. " mA" end
function VALUE_TEXT.minutes(_, word) return grouped(word) .. " min" end
function VALUE_TEXT.minutes_charging(_, word) return word == 0xFFFF and "not charging" or grouped(word) .. " min" end
function VALUE_TEXT.minutes_discharging(_, word) return word == 0xFFFF and "not discharging" or grouped(word) .. " min" end
function VALUE_TEXT.percent(_, word) return grouped(word) .. " %" end
function VALUE_TEXT.count(_, word) return grouped(word) end
function VALUE_TEXT.yes_no(_, word) return word ~= 0 and "yes" or "no" end

function VALUE_TEXT.tenth_kelvin(_, word)
  local hundredths = word * 10 - 27315
  local size = math.abs(hundredths)
  return format("%s%s.%02d \u{B0}C", hundredths < 0 and "-" or "", grouped(floor(size / 100)), size % 100)
end

local SPECIFICATION_VERSIONS = { "1.0", "1.1", "1.1 with PEC" }

function VALUE_TEXT.specification(device, word)
  local version = SPECIFICATION_VERSIONS[floor(word / 16) % 16]
  local volt, current = floor(word / 256) % 16, floor(word / 4096)
  if version == nil or volt > 3 or current > 3 then return word_text(word) end
  device.volt_scale, device.current_scale = POWER_OF_TEN[volt], POWER_OF_TEN[current]
  return format("version %s, voltage x %s, current x %s", version, grouped(device.volt_scale), grouped(device.current_scale))
end

function VALUE_TEXT.date(_, word)
  local year, month, day = 1980 + floor(word / 512), floor(word / 32) % 16, word % 32
  if month < 1 or month > 12 or day < 1 then return word_text(word) end
  return format("%04d-%02d-%02d", year, month, day)
end

local function value_text(entry, device, bytes, writing)
  local word = (bytes[1] or 0) + 256 * (bytes[2] or 0)
  local special = VALUE_TEXT[entry.kind]
  if special then return special(device, word, bytes, writing) end
  local form = writing and entry.written or entry.read
  if form == "0" then return nil end
  if form == "1" then return format("0x%02X", word) end
  if form == "2" then return word_text(word) end
  if form == "4" then return format("0x%02X%02X%02X%02X", bytes[4], bytes[3], bytes[2], bytes[1]) end
  return listed(bytes, 1)
end

local function evidence() return { verdict = nil, run = 0, misses = 0, keys = {} } end

local function found(seen, key, proof)
  seen.misses = 0
  if seen.verdict == "yes" then return end
  if not seen.keys[key] then
    seen.keys[key] = true
    seen.run = seen.run + 1
  end
  if seen.run >= TRANSFERS_THAT_PROVE or (proof and seen.verdict == nil) then
    seen.verdict, seen.run, seen.keys = "yes", 0, {}
  end
end

local function missed(seen)
  seen.run, seen.keys = 0, {}
  seen.misses = seen.misses + 1
  if seen.verdict ~= "yes" or seen.misses >= TRANSFERS_THAT_PROVE then seen.verdict, seen.misses = "no", 0 end
end

local function new_device()
  return { pec = evidence(), blocks = evidence(), fitting = 0, not_fitting = 0, page = nil, modes = {},
           in_power = false, volt_scale = 1, current_scale = 1 }
end

local function crc_over(rest, bytes, count)
  for k = 1, count do rest = CRC8[bxor(rest, bytes[k])] end
  return rest
end

local function addresses_in(text)
  local found = {}
  for word in text:gmatch("[^%s,]+") do
    local digits = word:match("^0[xX](%x%x?)$") or word:match("^(%x%x?)$")
    local address = digits and tonumber(digits, 16)
    if not address or address > 0x7F then
      return nil, format("'%s' is no address: PMBus addresses are 00 to 7F in hexadecimal, or 'all'", word)
    end
    found[#found + 1] = address
  end
  if #found == 0 then return nil, "PMBus addresses are missing: give some, 00 to 7F in hexadecimal, or 'all'" end
  return found
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local options = sig.facts.options
  local pec_option = options.pec
  local everybody = nil
  local by_address = {}
  if options.commands == "pmbus" then
    local commands = pmbus_commands()
    if options.pmbus_addresses == "all" then
      everybody = commands
    else
      for _, address in ipairs(addresses_in(options.pmbus_addresses)) do by_address[address] = commands end
    end
  end
  if options.commands == "smart_battery" then
    by_address = { [BATTERY] = table_of_commands(SMART_BATTERY), [CHARGER] = table_of_commands(SMART_CHARGER),
                   [HOST] = table_of_commands(SMART_HOST) }
  end
  local DATA, BOUNDARY, BEGIN = sig.DATA, sig.BOUNDARY, sig.BEGIN
  local DAMAGED, NOT_ACKNOWLEDGED = sig.DAMAGED, sig.NOT_ACKNOWLEDGED

  local devices = {}
  local message = nil
  local waiting = nil

  local function has(flags, flag) return flags % (2 * flag) >= flag end
  local function text_value(s) return { byte(s, 1, -1) } end
  local function fault(b, e, cls, text) emit(b, e, ROW_ERRORS, cls, text and text_value(text) or 0) end
  local function operation(m, cls, text) emit(m.begin, m.e, ROW_OPERATIONS, cls, text_value(text)) end
  local function address_text(address) return format("0x%02X%s", address, ADDRESS_NAME[address] or "") end

  local function show_address(part, address)
    emit(part.b, part.e, ROW_FIELDS, ADDRESS_CLASS[address] or CLASS.ADDRESS, address)
  end

  local function show_bytes(part, first_class, count_at, last_class)
    for k = 1, #part.bytes do
      local cls = CLASS.DATA
      local value = part.bytes[k]
      if k == #part.bytes and last_class then
        cls = last_class
      elseif k == count_at then
        cls = CLASS.COUNT
      elseif k == 1 and first_class then
        cls = first_class
        if cls == CLASS.ADDRESS then value = floor(value / 2) end
      end
      emit(part.begins[k], part.ends[k], ROW_FIELDS, cls, value)
    end
  end

  local function show_fields(m, shape, last_class)
    local w, r = m.w, m.r
    if w then
      show_address(w, m.address)
      show_bytes(w, shape.first, shape.count_written, not r and last_class or nil)
    end
    if r then
      show_address(r, m.address)
      show_bytes(r, shape.first_read, shape.count_read, last_class)
    end
  end

  local function show_long_part(m)
    m.streaming = true
    show_fields(m, { first = m.w and m.r and #m.w.bytes == 1 and CLASS.COMMAND or nil })
  end

  local function entry_of(address, code)
    local commands = everybody or by_address[address]
    return commands and code and commands[code]
  end

  local function expected_length(entry, m)
    local form = m.r and entry.read or entry.written
    local sent, answer = m.w.bytes, m.r and m.r.bytes
    if form == "p" then
      if sent[2] ~= #sent - 2 then return nil end
      return answer[1] and 1 + answer[1]
    end
    if m.r and #sent ~= 1 then return nil end
    if form == "b" then
      local count = m.r and answer[1] or not m.r and sent[2] or nil
      return count and 1 + count
    end
    return tonumber(form)
  end

  local function key_of(m)
    return (m.w and concat(m.w.bytes, " ") or "") .. "/" .. (m.r and concat(m.r.bytes, " ") or "")
  end

  local function right_pec(m)
    local rest = 0
    local w, r = m.w, m.r
    if w then rest = crc_over(CRC8[m.address * 2], w.bytes, #w.bytes - (r and 0 or 1)) end
    if r then rest = crc_over(CRC8[bxor(rest, m.address * 2 + 1)], r.bytes, #r.bytes - 1) end
    return rest
  end

  local function block_fits(m, pec_bytes)
    local w, r = m.w, m.r
    if w == nil then return false end
    local sent = w.bytes
    if r == nil then return #sent - pec_bytes >= 3 and sent[2] == #sent - pec_bytes - 2 end
    local answer = r.bytes
    local read_fits = #answer - pec_bytes >= 2 and answer[1] == #answer - pec_bytes - 1
    if #sent == 1 then return read_fits end
    return read_fits and sent[2] == #sent - 2 and (#sent > 2 or #answer - pec_bytes >= 3)
  end

  local function shape_of(m, pec_bytes, label, as_block)
    local w, r = m.w, m.r
    local to = address_text(m.address) .. ", "
    local sent = w and w.count - (r and 0 or pec_bytes)
    local read = r and r.count - pec_bytes
    if r == nil then
      local bytes = w.bytes
      if sent == 0 then return { cls = CLASS.QUICK_COMMAND, text = to .. "write" } end
      if m.address == HOST and sent == 3 then
        return { cls = CLASS.HOST_NOTIFY, first = CLASS.ADDRESS,
                 text = format("from 0x%02X, 0x%02X%02X", floor(bytes[1] / 2), bytes[3], bytes[2]) }
      end
      local command = to .. label
      if as_block then
        return { cls = CLASS.BLOCK_WRITE, first = CLASS.COMMAND, count_written = 2, text = command .. ", " .. bytes_text(sent - 2) }
      end
      if sent == 1 then return { cls = CLASS.SEND_BYTE, first = CLASS.COMMAND, text = command } end
      if sent == 2 then return { cls = CLASS.WRITE_BYTE, first = CLASS.COMMAND, text = format("%s, 0x%02X", command, bytes[2]) } end
      if sent == 3 then
        return { cls = CLASS.WRITE_WORD, first = CLASS.COMMAND, text = format("%s, 0x%02X%02X", command, bytes[3], bytes[2]) }
      end
      if m.named then return { cls = CLASS.WRITE, first = CLASS.COMMAND, text = command .. ", " .. bytes_text(sent - 1) } end
      return { cls = CLASS.WRITE, text = to .. bytes_text(sent) }
    end
    local answer = r.bytes
    if w == nil then
      if read == 0 then return { cls = CLASS.QUICK_COMMAND, text = to .. "read" } end
      if m.address == ALERT_RESPONSE and read == 1 then
        return { cls = CLASS.ALERT_RESPONSE, first_read = CLASS.ADDRESS, text = format("from 0x%02X", floor(answer[1] / 2)) }
      end
      if read == 1 then return { cls = CLASS.RECEIVE_BYTE, text = format("%s0x%02X", to, answer[1]) } end
      return { cls = CLASS.READ, text = to .. bytes_text(read) }
    end
    local command = label and to .. label
    if sent == 1 then
      if as_block then
        return { cls = CLASS.BLOCK_READ, first = CLASS.COMMAND, count_read = 1, text = command .. ", " .. bytes_text(read - 1) }
      end
      if read == 1 then return { cls = CLASS.READ_BYTE, first = CLASS.COMMAND, text = format("%s, 0x%02X", command, answer[1]) } end
      if read == 2 then
        return { cls = CLASS.READ_WORD, first = CLASS.COMMAND, text = format("%s, 0x%02X%02X", command, answer[2], answer[1]) }
      end
      return { cls = CLASS.READ, first = CLASS.COMMAND, text = command .. ", " .. bytes_text(read) }
    end
    if as_block then
      return { cls = CLASS.BLOCK_PROCESS_CALL, first = CLASS.COMMAND, count_written = 2, count_read = 1,
               text = format("%s, %s, answer %s", command, bytes_text(sent - 2), bytes_text(read - 1)) }
    end
    if sent == 3 and read == 2 then
      local bytes = w.bytes
      return { cls = CLASS.PROCESS_CALL, first = CLASS.COMMAND,
               text = format("%s, 0x%02X%02X, answer 0x%02X%02X", command, bytes[3], bytes[2], answer[2], answer[1]) }
    end
    return { cls = CLASS.WRITE_AND_READ, text = format("%s%s written, %s read", to, bytes_text(sent), bytes_text(read)) }
  end

  local function more_than_word(m, pec_bytes)
    if m.w == nil then return false end
    if m.r == nil then return m.w.count - pec_bytes > 3 end
    local read = m.r.count - pec_bytes
    return m.w.count == 1 and read > 2 or m.w.count > 1 and not (m.w.count == 3 and read == 2)
  end

  local function data_of(entry, m, pec_bytes)
    local part = m.r or m.w
    local form = m.r and entry.read or entry.written
    local first = (m.r and 1 or 2) + ((form == "b" or form == "p") and 1 or 0)
    local data = {}
    for k = first, #part.bytes - pec_bytes do data[#data + 1] = part.bytes[k] end
    return data
  end

  local function show_wrong_pec(m, expected)
    local part = m.r or m.w
    local last = #part.bytes
    fault(part.begins[last], part.ends[last], CLASS.WRONG_PEC, format("0x%02X, 0x%02X expected", part.bytes[last], expected))
  end

  local function finish_known(m, device, entry, pec_bytes, expected)
    local form = m.r and entry.read or entry.written
    local wrong = pec_bytes == 1 and (m.r or m.w).bytes[#(m.r or m.w).bytes] ~= expected
    m.named = true
    local shape = shape_of(m, pec_bytes, entry.name, form == "b" or form == "p")
    show_fields(m, shape, pec_bytes == 1 and CLASS.PEC or nil)
    operation(m, shape.cls, shape.text)
    if wrong then
      show_wrong_pec(m, expected)
      return
    end
    local text = value_text(entry, device, data_of(entry, m, pec_bytes), m.r == nil)
    if text then emit(m.begin, m.e, ROW_VALUES, CLASS.VALUE, text_value(entry.name .. ": " .. text)) end
  end

  local function wrong_length_text(entry, m, pec_bytes, length)
    local form = m.r and entry.read or entry.written
    local came = (m.r and m.r.count or m.w.count - 1) - pec_bytes
    if form ~= "b" and form ~= "p" then return format("%s, %s in place of %s", entry.name, bytes_text(came), form) end
    local written_count = form == "p" and m.w.bytes[2]
    if written_count and written_count ~= m.w.count - 2 then
      return format("%s, count %d, %s written", entry.name, written_count, bytes_text(m.w.count - 2))
    end
    if length == nil then return entry.name .. ", no count" end
    return format("%s, count %d, %s", entry.name, length - 1, bytes_text(came - 1))
  end

  local function finish_other(m, device, label, expected)
    local last = m.r or m.w
    local pec_bytes, maybe = 0, false
    if expected and pec_option == "yes" then
      pec_bytes = 1
    elseif expected then
      if last.bytes[#last.bytes] == expected then
        found(device.pec, key_of(m), block_fits(m, 1))
      else
        missed(device.pec)
      end
      local right = last.bytes[#last.bytes] == expected
      if device.pec.verdict == "yes" and (right or block_fits(m, 1) or not (block_fits(m, 0) and more_than_word(m, 0))) then
        pec_bytes = 1
      else
        maybe = right and device.pec.verdict == nil
      end
    end

    local as_block = false
    if not m.streaming and block_fits(m, pec_bytes) then
      if more_than_word(m, pec_bytes) then found(device.blocks, key_of(m), false) end
      as_block = more_than_word(m, pec_bytes) and device.blocks.verdict ~= "no"
    elseif more_than_word(m, pec_bytes) then
      missed(device.blocks)
    end

    local shape = shape_of(m, pec_bytes, label, as_block)
    local text = shape.text
    if maybe then
      local other = shape_of(m, 1, label, false)
      text = format("%s (or %s with PEC)", text, OPERATIONS[other.cls + 1][2]:lower())
    elseif (shape.cls == CLASS.WRITE_WORD or shape.cls == CLASS.READ_WORD) and block_fits(m, pec_bytes) and
      device.blocks.verdict ~= "no" and not m.named then
      text = text .. " (or block of 1 byte)"
    end
    if not m.streaming then show_fields(m, shape, pec_bytes == 1 and CLASS.PEC or maybe and CLASS.DATA_OR_PEC or nil) end
    operation(m, shape.cls, text)
    if pec_bytes == 1 and last.bytes[#last.bytes] ~= expected then show_wrong_pec(m, expected) end
    return pec_bytes
  end

  local function label_of(entry, code, device)
    if entry and device.fitting > device.not_fitting then return entry.name end
    return code and format("command 0x%02X", code)
  end

  local function finish(m)
    local device = devices[m.address] or new_device()
    devices[m.address] = device
    local code = m.w and (m.w.bytes[1] or m.refused)
    local entry = entry_of(m.address, code)
    if m.cut then
      if not m.streaming then show_fields(m, { first = CLASS.COMMAND }) end
      operation(m, CLASS.INCOMPLETE, address_text(m.address) .. (code and ", " .. label_of(entry, code, device) or ""))
      return
    end

    local last = m.r or m.w
    local eligible = not m.streaming and pec_option ~= "no" and last.count >= 2
    local expected = eligible and right_pec(m) or nil
    local form = entry and (m.r and entry.read or entry.written)
    if entry == nil or form == "x" then
      finish_other(m, device, label_of(entry, code, device), expected)
      return
    end

    local length = not m.streaming and form ~= "-" and expected_length(entry, m) or nil
    local came = m.r and m.r.count or m.w.count - 1
    local pec_bytes = nil
    if length and came == length and pec_option ~= "yes" then
      pec_bytes = 0
    elseif length and came == length + 1 and expected then
      local right = last.bytes[#last.bytes] == expected
      if right or pec_option == "yes" or device.pec.verdict == "yes" then pec_bytes = 1 end
    elseif length == 0 and came == 0 then
      pec_bytes = 0
    end
    if pec_bytes then
      device.fitting = device.fitting + 1
      if device.fitting >= device.not_fitting then
        if expected and pec_bytes == 1 and last.bytes[#last.bytes] == expected then
          found(device.pec, key_of(m), true)
        elseif expected then
          missed(device.pec)
        end
        finish_known(m, device, entry, pec_bytes, expected)
        return
      end
    else
      device.not_fitting = device.not_fitting + 1
    end
    m.named = device.fitting > device.not_fitting
    local shown_pec = finish_other(m, device, label_of(entry, code, device), expected)
    local knows_direction = form ~= "-" and (form == "p" or m.r == nil or m.w.count == 1)
    if m.named and pec_bytes == nil and knows_direction then
      fault(m.begin, m.e, CLASS.WRONG_LENGTH, wrong_length_text(entry, m, shown_pec, length))
    end
  end

  local function finish_waiting(without_its_answer)
    local m = waiting
    waiting = nil
    if m == nil then return end
    m.cut = without_its_answer
    finish(m)
  end

  local function begin_part(b, e, value, flags)
    message = nil
    local address_was_cut = has(flags, DAMAGED)
    if address_was_cut then
      finish_waiting(true)
      return
    end
    local address, reading = value % READ_BIT, value >= READ_BIT
    local answered = not has(flags, NOT_ACKNOWLEDGED)
    local start_was_cut = waiting and b >= waiting.e
    local is_answer = waiting and not start_was_cut and reading and waiting.address == address
    if is_answer and answered then
      message, waiting = waiting, nil
    else
      finish_waiting(start_was_cut or is_answer)
      if not answered then
        if address == ALERT_RESPONSE and reading then
          emit(b, e, ROW_OPERATIONS, CLASS.ALERT_RESPONSE, text_value("nobody"))
        else
          emit(b, e, ROW_ERRORS, CLASS.NO_ANSWER, address)
        end
        return
      end
      message = { begin = b, e = e, address = address, cut = false, streaming = false }
    end
    local part = { b = b, e = e, bytes = {}, begins = {}, ends = {}, count = 0 }
    message.last = part
    message[reading and "r" or "w"] = part
    if message.streaming then show_address(part, address) end
  end

  local function data(b, e, value, flags)
    local m = message
    if m == nil then return end
    local part = m.last
    if part == m.w and has(flags, NOT_ACKNOWLEDGED) then
      m.cut, m.refused = true, m.refused or value
      emit(b, e, ROW_ERRORS, CLASS.REFUSED, value)
      return
    end
    part.count = part.count + 1
    if m.streaming then
      emit(b, e, ROW_FIELDS, CLASS.DATA, value)
      return
    end
    local k = part.count
    part.bytes[k], part.begins[k], part.ends[k] = value, b, e
    if k > MOST_BYTES_OF_PART then show_long_part(m) end
  end

  local function end_part(b, e, value, flags)
    local m = message
    message = nil
    if m == nil then return end
    m.e = e
    if has(flags, DAMAGED) then
      m.cut = true
      fault(b, e, CLASS.DAMAGED)
    end
    if value == 1 and m.r == nil and not m.cut then
      waiting = m
    else
      finish(m)
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      begin_part(b, e, value, flags)
    elseif kind == DATA then
      data(b, e, value, flags)
    elseif kind == BOUNDARY then
      end_part(b, e, value, flags)
    end
    local open = message or waiting
    sig.settle(open and min(open.begin, b) or b)
  end
  finish_waiting(true)
end

local IN_OPERATIONS, IN_FIELDS, IN_VALUES, IN_ERRORS = { ROW_OPERATIONS }, { ROW_FIELDS }, { ROW_VALUES }, { ROW_ERRORS }

local function classes()
  local all = {}
  for _, entry in ipairs(OPERATIONS) do
    all[#all + 1] = { id = entry[1], name = entry[2], format = "text", role = "control", rows = IN_OPERATIONS }
  end
  for _, class in ipairs({
    { id = CLASS.INCOMPLETE, name = "Incomplete", format = "text", role = "info", rows = IN_OPERATIONS },
    { id = CLASS.ADDRESS, name = "Address", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.HOST_ADDRESS, name = "Host address", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.ALERT_ADDRESS, name = "Alert response address", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.DEFAULT_ADDRESS, name = "Device default address", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.COMMAND, name = "Command", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
    { id = CLASS.COUNT, name = "Count", format = "decimal", role = "info", rows = IN_FIELDS },
    { id = CLASS.DATA, name = "Data byte", format = "hex", hex_digits = 2, role = "data", rows = IN_FIELDS },
    { id = CLASS.PEC, name = "PEC", format = "hex", hex_digits = 2, role = "info", rows = IN_FIELDS },
    { id = CLASS.DATA_OR_PEC, name = "Data byte or PEC", format = "hex", hex_digits = 2, role = "data", rows = IN_FIELDS },
    { id = CLASS.VALUE, name = "", format = "text", role = "data", rows = IN_VALUES },
    { id = CLASS.WRONG_PEC, name = "Wrong PEC", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_ANSWER, name = "No answer from", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_LENGTH, name = "Wrong length", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.REFUSED, name = "Byte refused", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.DAMAGED, name = "Damaged", role = "error", rows = IN_ERRORS },
  }) do all[#all + 1] = class end
  return all
end

decoder {
  name = "smbus",
  display = "SMBus",
  version = "0.6.0",
  protocols = { "i2c" },
  inputs = {
    { name = "in", description = "I\u{B2}C transfers", type = "packets", width = 8, display = "Input" },
  },
  options = {
    { name = "pec", description = "packet error code behind each transfer; auto: found by itself", type = "string",
      default_value = "auto", allowed_values = { { value = "auto", display = "Automatic" }, "yes", "no" }, display = "PEC" },
    { name = "commands", description = "names and values of command codes", type = "string", default_value = "none",
      allowed_values = { "none", { value = "pmbus", display = "PMBus" }, { value = "smart_battery", display = "Smart battery" } },
      display = "Commands" },
    { name = "pmbus_addresses", description = "devices with PMBus commands, in hexadecimal, such as 40 58, or all",
      type = "string", default_value = "all", display = "PMBus addresses" },
  },
  classes = classes(),
  rows = {
    { id = ROW_OPERATIONS, name = "Operations" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_VALUES, name = "Values" }, { id = ROW_ERRORS, name = "Errors" },
  },
  check = function(facts)
    if facts.options.commands ~= "pmbus" or facts.options.pmbus_addresses == "all" then return end
    local _, mistake = addresses_in(facts.options.pmbus_addresses)
    return mistake
  end,
  told_late_rows = { ROW_FIELDS },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_CLOCK_LOW) end,
  decode = decode,
}
