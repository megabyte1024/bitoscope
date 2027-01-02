-- SPDX-License-Identifier: MIT

local ROW_SENTENCES, ROW_FIELDS, ROW_TEXT, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  OTHER = 0,
  GGA = 1, RMC = 2, GLL = 3, VTG = 4, GSA = 5, GSV = 6, ZDA = 7, HDT = 8, DPT = 9, DBT = 10, MWV = 11, VHW = 12,
  TEXT = 16,
  ADDRESS = 32, TIME = 33, LATITUDE = 34, LONGITUDE = 35, QUALITY = 36, SATELLITES = 37, HDOP = 38, ALTITUDE = 39,
  SEPARATION = 40, AGE = 41, STATION = 42, CHECKSUM = 43, STATUS = 44, SPEED = 45, COURSE = 46, DATE = 47,
  VARIATION = 48, MODE = 49, NAVIGATION = 50, SELECTION = 51, FIX = 52, SATELLITE = 53, PDOP = 54, VDOP = 55,
  SYSTEM = 56, MESSAGES = 57, MESSAGE = 58, SIGNAL = 59, ZONE = 60, HEADING = 61, DEPTH = 62, OFFSET = 63,
  MAXIMUM_RANGE = 64, WIND_ANGLE = 65, WIND_SPEED = 66, FIELD = 67,
  WRONG_CHECKSUM = 80, BAD_CHECKSUM = 81, NO_END = 82, NO_START = 83, NOT_ALLOWED = 84, DAMAGED = 85, TOO_LONG = 86,
}

local FIELD_NAMES = {
  ADDRESS = "Address", TIME = "Time", LATITUDE = "Latitude", LONGITUDE = "Longitude", QUALITY = "Quality",
  SATELLITES = "Satellites", HDOP = "HDOP", ALTITUDE = "Altitude", SEPARATION = "Geoid separation",
  AGE = "Age of differential data", STATION = "Station", CHECKSUM = "Checksum", STATUS = "Status", SPEED = "Speed",
  COURSE = "Course", DATE = "Date", VARIATION = "Magnetic variation", MODE = "Mode", NAVIGATION = "Navigation status",
  SELECTION = "Selection", FIX = "Fix", SATELLITE = "Satellite", PDOP = "PDOP", VDOP = "VDOP", SYSTEM = "System",
  MESSAGES = "Messages", MESSAGE = "Message", SIGNAL = "Signal", ZONE = "Local zone", HEADING = "Heading",
  DEPTH = "Depth", OFFSET = "Offset", MAXIMUM_RANGE = "Maximum range", WIND_ANGLE = "Wind angle",
  WIND_SPEED = "Wind speed", FIELD = "Field",
}

local TALKERS = {
  GP = "GPS", GL = "GLONASS", GA = "Galileo", GB = "BeiDou", BD = "BeiDou", GQ = "QZSS", QZ = "QZSS", GI = "NavIC",
  GN = "GNSS", HE = "gyro", SD = "depth sounder", WI = "weather instrument", II = "integrated instruments",
  IN = "integrated navigation",
}

local QUALITIES = {
  ["0"] = "no fix", ["1"] = "fix", ["2"] = "differential fix", ["3"] = "PPS fix", ["4"] = "RTK fixed",
  ["5"] = "RTK float", ["6"] = "dead reckoning", ["7"] = "manual input", ["8"] = "simulator",
}
local STATUSES = { A = "valid", V = "not valid" }
local MODES = {
  A = "autonomous", D = "differential", E = "estimated", F = "RTK float", M = "manual", N = "not valid",
  P = "precise", R = "RTK fixed", S = "simulator",
}
local SELECTIONS = { A = "automatic", M = "manual" }
local FIXES = { ["1"] = "no fix", ["2"] = "2D", ["3"] = "3D" }
local REFERENCES = { R = "relative", T = "true" }
local SPEED_UNITS = { N = "knots", K = "km/h", M = "m/s", S = "mph" }
local MONTHS = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" }

local DEGREE = "\u{B0}"
local LONGEST_BY_STANDARD, LONGEST_KEPT = 82, 1024
local DOLLAR, EXCLAMATION, STAR, COMMA, BACKSLASH, CR, LF = 36, 33, 42, 44, 92, 13, 10

local floor, format, byte, char, concat = math.floor, string.format, string.byte, string.char, table.concat
local bxor = bit.bxor

local function text_value(s) return { byte(s, 1, -1) } end

local function grouped(number)
  local text = tostring(number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function number(s)
  local sign, whole, rest = s:match("^(%-?)([1-9]%d*)(%.?%d*)$")
  if whole then return sign .. grouped(whole) .. rest end
  return s
end

local function count(s) return (s:match("^0*(%d+)$")) or s end

local function time_text(s)
  local h, m, sec = s:match("^(%d%d)(%d%d)(%d%d%.?%d*)$")
  if h then return format("%s:%s:%s UTC", h, m, sec) end
  return s
end

local function coordinate(value, hemisphere)
  local degrees, minutes = value:match("^(%d*)(%d%d%.?%d*)$")
  local text
  if degrees and degrees ~= "" then
    text = format("%s%s%s'", count(degrees), DEGREE, minutes)
  else
    text = value
  end
  if hemisphere ~= "" then text = text == "" and hemisphere or text .. " " .. hemisphere end
  return text
end

local function date_text(day, month, year)
  local name = MONTHS[tonumber(month:match("^%d%d?$"))]
  if name and day:match("^%d%d?$") and year:match("^%d+$") then
    return format("%s %s %s", count(day), name, year)
  end
  return format("%s.%s.%s", day, month, year)
end

local function with_unit(value, unit)
  if value == "" then return nil end
  if unit == DEGREE then return number(value) .. unit end
  return number(value) .. " " .. unit
end

local function named(map)
  return function(a)
    if a == "" then return nil end
    return map[a] or a
  end
end

local function plain(a) if a ~= "" then return a end end
local function numbered(a) if a ~= "" then return number(a) end end
local function counted(a) if a ~= "" then return count(a) end end
local function measured(unit) return function(a) return with_unit(a, unit) end end
local function course(reference) return function(a)
  if a ~= "" then return number(a) .. DEGREE .. " " .. reference end
end end

local function group(cls, take, format_of, key) return { cls = cls, take = take, format = format_of, key = key } end

local function position(cls, key)
  return group(cls, 2, function(value, hemisphere)
    if value == "" and hemisphere == "" then return nil end
    return coordinate(value, hemisphere)
  end, key)
end

local TIME = group(CLASS.TIME, 1, function(a) if a ~= "" then return time_text(a) end end, "time")
local LATITUDE = position(CLASS.LATITUDE, "latitude")
local LONGITUDE = position(CLASS.LONGITUDE, "longitude")
local STATUS = group(CLASS.STATUS, 1, named(STATUSES), "status")
local MODE = group(CLASS.MODE, 1, named(MODES))

local function satellite(id, elevation, azimuth, strength)
  if azimuth == nil or (id == "" and elevation == "" and azimuth == "" and strength == "") then return nil end
  local parts = { id }
  if elevation ~= "" then parts[#parts + 1] = "elevation " .. elevation .. DEGREE end
  if azimuth ~= "" then parts[#parts + 1] = "azimuth " .. azimuth .. DEGREE end
  if strength and strength ~= "" then parts[#parts + 1] = strength .. " dBHz" end
  return concat(parts, ", ")
end

local function variation(value, direction)
  if value == "" then return nil end
  local text = number(value) .. DEGREE
  if direction ~= "" then text = text .. " " .. direction end
  return text
end

local function speed_with(unit_of)
  return function(value, unit)
    if value == "" then return nil end
    local name = unit_of[unit]
    return name and number(value) .. " " .. name or number(value)
  end
end

local function join(parts)
  local present = {}
  for k = 1, parts.n do
    if parts[k] then present[#present + 1] = parts[k] end
  end
  return concat(present, ", ")
end

local function list(...) return { n = select("#", ...), ... } end

local function labeled(label, value) return value and label .. " " .. value end

local function satellites(n) return n and n .. (n == "1" and " satellite" or " satellites") end

local KINDS = {
  GGA = {
    title = "GNSS position fix", cls = CLASS.GGA,
    groups = {
      TIME, LATITUDE, LONGITUDE, group(CLASS.QUALITY, 1, named(QUALITIES), "quality"),
      group(CLASS.SATELLITES, 1, counted, "satellites"), group(CLASS.HDOP, 1, numbered),
      group(CLASS.ALTITUDE, 2, measured("m")), group(CLASS.SEPARATION, 2, measured("m")),
      group(CLASS.AGE, 1, measured("s")), group(CLASS.STATION, 1, plain),
    },
    summary = function(v)
      return list(v.latitude, v.longitude, v.quality, satellites(v.satellites))
    end,
  },
  RMC = {
    title = "Recommended minimum data", cls = CLASS.RMC,
    groups = {
      TIME, STATUS, LATITUDE, LONGITUDE, group(CLASS.SPEED, 1, measured("knots"), "speed"),
      group(CLASS.COURSE, 1, measured(DEGREE), "course"),
      group(CLASS.DATE, 1, function(a)
        local d, m, y = a:match("^(%d%d)(%d%d)(%d%d)$")
        if d then return date_text(d, m, y) end
        return plain(a)
      end),
      group(CLASS.VARIATION, 2, variation), MODE, group(CLASS.NAVIGATION, 1, plain),
    },
    summary = function(v)
      return list(v.latitude, v.longitude, v.speed, labeled("course", v.course), v.status)
    end,
  },
  GLL = {
    title = "Geographic position", cls = CLASS.GLL,
    groups = { LATITUDE, LONGITUDE, TIME, STATUS, MODE },
    summary = function(v) return list(v.latitude, v.longitude, v.status) end,
  },
  VTG = {
    title = "Course and speed", cls = CLASS.VTG,
    groups = {
      group(CLASS.COURSE, 2, course("true"), "course"), group(CLASS.COURSE, 2, course("magnetic")),
      group(CLASS.SPEED, 2, measured("knots"), "knots"), group(CLASS.SPEED, 2, measured("km/h"), "kmh"), MODE,
    },
    summary = function(v)
      return list(v.course and "course " .. v.course:gsub(" true$", ""), v.knots, v.kmh)
    end,
  },
  GSA = {
    title = "Satellites in use", cls = CLASS.GSA,
    groups = { group(CLASS.SELECTION, 1, named(SELECTIONS)), group(CLASS.FIX, 1, named(FIXES), "fix") },
    summary = function(v)
      return list(v.fix and (v.fix == "no fix" and v.fix or v.fix .. " fix"),
                  satellites(tostring(v.used or 0)), labeled("PDOP", v.pdop), labeled("HDOP", v.hdop),
                  labeled("VDOP", v.vdop))
    end,
  },
  GSV = {
    title = "Satellites in view", cls = CLASS.GSV,
    groups = {
      group(CLASS.MESSAGES, 1, counted, "messages"), group(CLASS.MESSAGE, 1, counted, "message"),
      group(CLASS.SATELLITES, 1, counted, "satellites"),
    },
    rest = {
      cls = CLASS.SATELLITE, take = 4,
      format = function(id, elevation, azimuth, strength)
        if elevation == nil then return id ~= "" and id or nil, CLASS.SIGNAL end
        return satellite(id, elevation, azimuth, strength)
      end,
    },
    summary = function(v)
      return list(satellites(v.satellites),
                  v.message and v.messages and format("message %s of %s", v.message, v.messages))
    end,
  },
  ZDA = {
    title = "Date and time", cls = CLASS.ZDA,
    groups = {
      TIME,
      group(CLASS.DATE, 3, function(d, m, y)
        if d == "" and m == "" and y == "" then return nil end
        return date_text(d, m, y)
      end, "date"),
      group(CLASS.ZONE, 2, function(h, m)
        if h == "" and m == "" then return nil end
        if m == "" then return h .. " h" end
        return format("%s h %s min", h, m)
      end),
    },
    summary = function(v) return list(v.date, v.time) end,
  },
  HDT = {
    title = "True heading", cls = CLASS.HDT,
    groups = { group(CLASS.HEADING, 2, course("true"), "heading") },
    summary = function(v) return list(v.heading and (v.heading:gsub(" true$", ""))) end,
  },
  DPT = {
    title = "Depth", cls = CLASS.DPT,
    groups = {
      group(CLASS.DEPTH, 1, measured("m"), "depth"), group(CLASS.OFFSET, 1, measured("m"), "offset"),
      group(CLASS.MAXIMUM_RANGE, 1, measured("m")),
    },
    summary = function(v) return list(v.depth, labeled("offset", v.offset)) end,
  },
  DBT = {
    title = "Depth below transducer", cls = CLASS.DBT,
    groups = {
      group(CLASS.DEPTH, 2, measured("ft"), "feet"), group(CLASS.DEPTH, 2, measured("m"), "meters"),
      group(CLASS.DEPTH, 2, measured("fathoms"), "fathoms"),
    },
    summary = function(v) return list(v.meters or v.feet or v.fathoms) end,
  },
  MWV = {
    title = "Wind", cls = CLASS.MWV,
    groups = {
      group(CLASS.WIND_ANGLE, 2, function(a, r)
        if a == "" then return nil end
        local text = number(a) .. DEGREE
        if r ~= "" then text = text .. ", " .. (REFERENCES[r] or r) end
        return text
      end, "angle"),
      group(CLASS.WIND_SPEED, 2, speed_with(SPEED_UNITS), "speed"), STATUS,
    },
    summary = function(v)
      local angle, reference = (v.angle or ""):match("^([^,]*),? ?(.*)$")
      return list(angle ~= "" and angle or nil, v.speed, reference ~= "" and reference or nil,
                  v.status == "not valid" and v.status or nil)
    end,
  },
  VHW = {
    title = "Water speed and heading", cls = CLASS.VHW,
    groups = {
      group(CLASS.HEADING, 2, course("true"), "true_heading"),
      group(CLASS.HEADING, 2, course("magnetic"), "magnetic"),
      group(CLASS.SPEED, 2, measured("knots"), "knots"), group(CLASS.SPEED, 2, measured("km/h"), "kmh"),
    },
    summary = function(v) return list(v.true_heading, v.magnetic, v.knots, v.kmh) end,
  },
}

for _ = 1, 12 do
  KINDS.GSA.groups[#KINDS.GSA.groups + 1] = group(CLASS.SATELLITE, 1, plain, "used")
end
for _, extra in ipairs({
  group(CLASS.PDOP, 1, numbered, "pdop"), group(CLASS.HDOP, 1, numbered, "hdop"),
  group(CLASS.VDOP, 1, numbered, "vdop"), group(CLASS.SYSTEM, 1, plain),
}) do
  KINDS.GSA.groups[#KINDS.GSA.groups + 1] = extra
end
local UNKNOWN_FIELD = group(CLASS.FIELD, 1, plain)

local function kind_of(address)
  if #address ~= 5 or address:sub(1, 1) == "P" then return nil end
  return KINDS[address:sub(3)]
end

local function title_text(s, checksum_note)
  local kind = kind_of(s.address)
  local text, cls
  if kind then
    local talker = s.address:sub(1, 2)
    local parts = join(kind.summary(s.values))
    text = (TALKERS[talker] or talker) .. (parts == "" and "" or ", " .. parts)
    cls = kind.cls
  else
    local fields = s.commas == 1 and "1 field" or grouped(s.commas) .. " fields"
    local name = s.address:sub(1, 1) == "P" and "Proprietary " .. s.address or s.address
    text = (name == "" and "" or name .. ", ") .. fields
    cls = CLASS.OTHER
  end
  if checksum_note then text = text .. ", " .. checksum_note end
  if checksum_note == "wrong checksum" and kind then return CLASS.OTHER, kind.title .. ": " .. text end
  return cls, text
end

local function decode(sig, emit)
  local BOUNDARY = sig.BOUNDARY
  local input = sig.inputs["in"]
  local width = input.width
  if width ~= 7 and width ~= 8 then error("NMEA 0183 needs words of 7 or 8 bits", 0) end

  local sentence = nil
  local seen, quiet, in_tag = false, false, false

  local function fault(b, e, cls, text) emit(b, e, ROW_ERRORS, cls, text and text_value(text) or 0) end

  local function show_group(s, g, e)
    local text, cls = g.format(unpack(s.raw, 1, g.take))
    if text then
      emit(s.group_begin, e, ROW_FIELDS, cls or g.cls, text_value(text))
      if g.key == "used" then
        s.values.used = (s.values.used or 0) + 1
      elseif g.key then
        s.values[g.key] = text
      end
    end
  end

  local function field_ended(s, e, last)
    local value = concat(s.field)
    s.field = {}
    if s.address == nil then
      s.address = value
      if value ~= "" then emit(s.field_begin, e, ROW_FIELDS, CLASS.ADDRESS, text_value(value)) end
      s.field_begin = nil
      s.kind = kind_of(value)
      s.index = 1
      return
    end
    local kind = s.kind
    local g = kind and (kind.groups[s.index] or kind.rest) or UNKNOWN_FIELD
    s.raw[#s.raw + 1] = value
    if value ~= "" then
      s.group_begin = s.group_begin or s.field_begin
    end
    s.field_begin = nil
    if #s.raw == g.take or last then
      if not (kind and g == kind.rest) then
        for k = #s.raw + 1, g.take do s.raw[k] = "" end
      end
      if s.group_begin then show_group(s, g, e) end
      s.raw, s.group_begin = {}, nil
      s.index = s.index + 1
    end
  end

  local function checksum_of(s, cr_end)
    if s.star == nil then return "no checksum" end
    local digits = concat(s.digits)
    if not digits:match("^%x%x$") then
      fault(s.star, cr_end, CLASS.BAD_CHECKSUM)
      return "wrong checksum"
    end
    local sent = tonumber(digits, 16)
    emit(s.star, cr_end, ROW_FIELDS, CLASS.CHECKSUM, text_value(format("0x%02X", sent)))
    if sent ~= s.sum then
      fault(s.star, cr_end, CLASS.WRONG_CHECKSUM, format("0x%02X, 0x%02X expected", sent, s.sum))
      return "wrong checksum"
    end
  end

  local function finish(s, e)
    if s.star == nil then
      field_ended(s, e, true)
    end
    local note = checksum_of(s, e)
    local cls, text = title_text(s, note)
    emit(s.begin, e, ROW_SENTENCES, cls, text_value(text))
    emit(s.begin, e, ROW_TEXT, CLASS.TEXT, text_value(concat(s.characters)))
    if #s.characters + 2 > LONGEST_BY_STANDARD then
      fault(s.begin, e, CLASS.TOO_LONG, grouped(#s.characters + 2))
    end
  end

  local function start(b, e, value)
    if sentence then fault(sentence.begin, e, CLASS.NO_END) end
    sentence = { begin = b, characters = { char(value) }, field = {}, raw = {}, values = {}, sum = 0, commas = 0,
                 digits = {} }
    seen, quiet, in_tag = true, false, false
  end

  local function inside(b, e, value)
    local s = sentence
    if value == CR or value == LF then
      finish(s, e)
      sentence = nil
      return
    end
    if #s.characters >= LONGEST_KEPT then
      fault(s.begin, e, CLASS.NO_END)
      sentence, quiet = nil, true
      return
    end
    s.characters[#s.characters + 1] = char(value)
    if s.star then
      s.digits[#s.digits + 1] = char(value)
      return
    end
    if value == STAR then
      field_ended(s, e, true)
      s.star = b
      return
    end
    s.sum = bxor(s.sum, value)
    if value == COMMA then
      s.commas = s.commas + 1
      field_ended(s, e, false)
    else
      s.field_begin = s.field_begin or b
      s.field[#s.field + 1] = char(value)
    end
  end

  local function outside(b, e, value)
    if value == CR or value == LF then
      quiet, in_tag = false, false
    elseif value == BACKSLASH then
      in_tag = not in_tag
    elseif seen and not quiet and not in_tag then
      fault(b, e, CLASS.NO_START)
      quiet = true
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    local damaged = flags % 2 == 1
    if kind == BOUNDARY then
      if not damaged then
        if sentence then fault(sentence.begin, e, CLASS.NO_END) end
        quiet = true
      end
      sentence, in_tag = nil, false
    elseif damaged then
      fault(b, e, CLASS.DAMAGED)
      sentence, quiet = nil, true
    elseif value == DOLLAR or value == EXCLAMATION then
      start(b, e, value)
    elseif value ~= CR and value ~= LF and (value < 32 or value > 126) then
      if seen and (sentence or not quiet) then fault(b, e, CLASS.NOT_ALLOWED, format("0x%02X", value)) end
      sentence, quiet = nil, true
    elseif sentence then
      inside(b, e, value)
    else
      outside(b, e, value)
    end
    sig.settle(sentence and sentence.begin or b)
  end
end

local function classes()
  local all = {
    { id = CLASS.OTHER, name = "", format = "text", role = "data", rows = { ROW_SENTENCES } },
    { id = CLASS.TEXT, name = "", format = "text", role = "data", rows = { ROW_TEXT } },
  }
  local function add(row, id, name, role, format_name)
    all[#all + 1] = { id = id, name = name, role = role, format = format_name, rows = { row } }
  end
  for _, kind in pairs(KINDS) do add(ROW_SENTENCES, kind.cls, kind.title, "data", "text") end
  for key, name in pairs(FIELD_NAMES) do
    add(ROW_FIELDS, CLASS[key], name, key == "ADDRESS" and "address" or "data", "text")
  end
  add(ROW_ERRORS, CLASS.WRONG_CHECKSUM, "Wrong checksum", "error", "text")
  add(ROW_ERRORS, CLASS.BAD_CHECKSUM, "Checksum not two hex digits", "error")
  add(ROW_ERRORS, CLASS.NO_END, "Sentence without end", "error")
  add(ROW_ERRORS, CLASS.NO_START, "Text without start", "error")
  add(ROW_ERRORS, CLASS.NOT_ALLOWED, "Character not allowed", "error", "text")
  add(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "error")
  add(ROW_ERRORS, CLASS.TOO_LONG, "Sentence longer than 82 characters", "info", "text")
  table.sort(all, function(a, b) return a.id < b.id end)
  return all
end

decoder {
  name = "nmea0183",
  display = "NMEA 0183",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = { { name = "in", description = "bytes of NMEA 0183 line", type = "words", display = "Input" } },
  classes = classes(),
  rows = { { id = ROW_SENTENCES, name = "Sentences" }, { id = ROW_FIELDS, name = "Fields" },
           { id = ROW_TEXT, name = "Text" }, { id = ROW_ERRORS, name = "Errors" } },
  decode = decode,
}
