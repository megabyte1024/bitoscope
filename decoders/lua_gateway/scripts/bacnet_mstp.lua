-- SPDX-License-Identifier: MIT

local ROW_FRAMES, ROW_FIELDS, ROW_NETWORK, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  RESERVED_FRAME = 11, PROPRIETARY_FRAME = 12,
  PREAMBLE = 16, FRAME_TYPE = 17, DESTINATION = 18, TO_ALL = 19, SOURCE = 20, LENGTH = 21, HEADER_CRC = 22, DATA = 23,
  DATA_CRC = 24, CRC32K = 25,
  WRONG_HEADER_CRC = 32, WRONG_DATA_CRC = 33, WRONG_CRC32K = 34, WRONG_CODING = 35, CUT = 36, DAMAGED = 37,
  TOO_LONG = 38, WRONG_EXTENDED_LENGTH = 39,
  VERSION = 48, CONTROL = 49, DNET = 50, DMAC = 51, SNET = 52, SMAC = 53, HOPS = 54, INVOKE = 55, OTHER_MESSAGE = 56,
  PROPRIETARY_MESSAGE = 57, OTHER_SERVICE = 58,
  APDU = 64, MESSAGE = 80, CONFIRMED = 128, UNCONFIRMED = 192,
}

local FRAME_TYPES = {
  [0] = { cls = 0, name = "Token", role = "control" },
  [1] = { cls = 1, name = "Poll for master", role = "control" },
  [2] = { cls = 2, name = "Reply to poll for master", role = "ok" },
  [3] = { cls = 3, name = "Test request", role = "data" },
  [4] = { cls = 4, name = "Test response", role = "data" },
  [5] = { cls = 5, name = "Data, answer expected", role = "data", npdu = true },
  [6] = { cls = 6, name = "Data, no answer expected", role = "data", npdu = true },
  [7] = { cls = 7, name = "Reply postponed", role = "info" },
  [32] = { cls = 8, name = "Extended data, answer expected", role = "data", npdu = true },
  [33] = { cls = 9, name = "Extended data, no answer expected", role = "data", npdu = true },
  [34] = { cls = 10, name = "IPv6 over MS/TP", role = "data" },
}

local APDU_TYPES = {
  [0] = "Confirmed request", [1] = "Unconfirmed request", [2] = "Simple ACK", [3] = "Complex ACK", [4] = "Segment ACK",
  [5] = "Error", [6] = "Reject", [7] = "Abort",
}

local CONFIRMED_SERVICES = {
  [0] = "Acknowledge alarm", [1] = "COV notification", [2] = "Event notification", [3] = "Get alarm summary",
  [4] = "Get enrollment summary", [5] = "Subscribe COV", [6] = "Atomic read file", [7] = "Atomic write file",
  [8] = "Add list element", [9] = "Remove list element", [10] = "Create object", [11] = "Delete object",
  [12] = "Read property", [14] = "Read property multiple", [15] = "Write property", [16] = "Write property multiple",
  [17] = "Device communication control", [18] = "Private transfer", [19] = "Text message",
  [20] = "Reinitialize device", [26] = "Read range", [27] = "Life safety operation", [28] = "Subscribe COV property",
  [29] = "Get event information",
}

local UNCONFIRMED_SERVICES = {
  [0] = "I-Am", [1] = "I-Have", [2] = "COV notification", [3] = "Event notification", [4] = "Private transfer",
  [5] = "Text message", [6] = "Time synchronization", [7] = "Who-Has", [8] = "Who-Is",
  [9] = "UTC time synchronization",
}

local NETWORK_MESSAGES = {
  [0] = "Who-Is-Router-To-Network", [1] = "I-Am-Router-To-Network", [2] = "I-Could-Be-Router-To-Network",
  [3] = "Reject-Message-To-Network", [4] = "Router-Busy-To-Network", [5] = "Router-Available-To-Network",
  [6] = "Initialize-Routing-Table", [7] = "Initialize-Routing-Table-ACK", [8] = "Establish-Connection-To-Network",
  [9] = "Disconnect-Connection-To-Network", [18] = "What-Is-Network-Number", [19] = "Network-Number-Is",
}

local PREAMBLE_1, PREAMBLE_2, PADDING_MASK = 0x55, 0xFF, 0x55
local HEADER_BYTES, BROADCAST = 8, 255
local FIRST_EXTENDED_TYPE, LAST_EXTENDED_TYPE, FIRST_PROPRIETARY_TYPE = 32, 127, 128
local MOST_DATA, LEAST_EXTENDED_LENGTH, MOST_EXTENDED_LENGTH = 501, 5, 2043
local CHECK_BYTES, EXTENDED_CHECK_BYTES = 2, 5
local MOST_BITS_BETWEEN_BYTES = 62
local BITS_TO_SEE_PAUSE = MOST_BITS_BETWEEN_BYTES + 10
local BITS_OF_LATEST_RESULT = 500
local LOWEST_BIT_RATE = 9600

local floor, ceil, format = math.floor, math.ceil, string.format
local band, bxor, rshift = bit.band, bit.bxor, bit.rshift

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function reflected_crc(crc, value, polynomial)
  crc = bxor(crc, value)
  for _ = 1, 8 do
    crc = band(crc, 1) == 1 and bxor(rshift(crc, 1), polynomial) or rshift(crc, 1)
  end
  return crc
end

local function header_crc_of(header)
  local crc = 0xFF
  for i = 3, HEADER_BYTES - 1 do crc = reflected_crc(crc, header[i].v, 0x81) end
  return 0xFF - crc
end

local function unstuff(state, stuffed)
  local value = bxor(stuffed, PADDING_MASK)
  if state.left > 0 then
    state.left = state.left - 1
    return value
  end
  local zero = state.zero_follows and 0 or nil
  state.bad = state.bad or value == 0
  state.left = value == 0 and 0 or value - 1
  state.zero_follows = value ~= 255
  return zero
end

local function new_unstuffer() return { left = 0, zero_follows = false, bad = false } end

local function npdu_fields(data)
  local found, at, complete = {}, 1, true

  local function next_byte()
    complete = complete and data[at] ~= nil
    return data[at]
  end
  local function take(count)
    if at + count - 1 > #data then
      complete = false
      return nil
    end
    local number = 0
    for i = at, at + count - 1 do number = number * 256 + data[i] end
    at = at + count
    return number
  end
  local function field(cls, count, value)
    local first = at
    local number = take(count)
    if number ~= nil then found[#found + 1] = { first = first, last = at - 1, cls = cls, value = value or number } end
    return number
  end
  local function address(network_class, mac_class)
    if field(network_class, 2) == nil then return false end
    local length = take(1)
    if length == 0 then return true end
    return length ~= nil and field(mac_class, length, { unpack(data, at, at + length - 1) }) ~= nil
  end

  local function service(base, names)
    local code = next_byte()
    if code == nil then return end
    field(names[code] and base + code or CLASS.OTHER_SERVICE, 1)
  end
  local function network_message()
    local code = next_byte()
    if code == nil then return end
    local cls = NETWORK_MESSAGES[code] and CLASS.MESSAGE + code
    field(cls or (code >= 128 and CLASS.PROPRIETARY_MESSAGE or CLASS.OTHER_MESSAGE), 1)
  end
  local function apdu()
    local first = next_byte()
    if first == nil then return end
    local kind, segmented = floor(first / 16), band(first, 8) ~= 0
    if APDU_TYPES[kind] == nil then return end
    field(CLASS.APDU + kind, 1, kind)
    if kind == 1 then return service(CLASS.UNCONFIRMED, UNCONFIRMED_SERVICES) end
    if kind == 0 and take(1) == nil then return end
    if field(CLASS.INVOKE, 1) == nil then return end
    if (kind == 0 or kind == 3) and segmented and take(2) == nil then return end
    if kind == 0 or kind == 2 or kind == 3 or kind == 5 then service(CLASS.CONFIRMED, CONFIRMED_SERVICES) end
  end

  local function network_header()
    if field(CLASS.VERSION, 1) ~= 1 then return end
    local control = field(CLASS.CONTROL, 1)
    if control == nil then return end
    local routed = band(control, 0x20) ~= 0
    if routed and not address(CLASS.DNET, CLASS.DMAC) then return end
    if band(control, 0x08) ~= 0 and not address(CLASS.SNET, CLASS.SMAC) then return end
    if routed and field(CLASS.HOPS, 1) == nil then return end
    if band(control, 0x80) ~= 0 then network_message() else apdu() end
  end

  network_header()
  return found, complete
end

local function frame_text(frame)
  local text = format("%d to %s", frame.source, frame.destination == BROADCAST and "all" or tostring(frame.destination))
  if FRAME_TYPES[frame.type] == nil then text = format("%d, %s", frame.type, text) end
  local count = #frame.data
  if count > 0 then text = format("%s, %s byte%s", text, grouped(count), count == 1 and "" or "s") end
  return { string.byte(text, 1, -1) }
end

local function frame_class(type)
  local known = FRAME_TYPES[type]
  if known then return known.cls end
  return type >= FIRST_PROPRIETARY_TYPE and CLASS.PROPRIETARY_FRAME or CLASS.RESERVED_FRAME
end

local function decode(sig, emit, out)
  local input, put = sig.inputs["in"], out.packets
  local DATA, BOUNDARY, BEGIN, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.SILENCE, sig.DAMAGED

  local in_step = false
  local header, frame = {}, nil
  local last_end, bit_length = 0, 0

  local function field(first, last, cls, value) emit(first.b, last.e, ROW_FIELDS, cls, value or 0) end
  local function fault(first, last, cls, value) emit(first.b, last.e, ROW_ERRORS, cls, value or 0) end

  local function put_packet(b, e, kind, value, flags)
    if put ~= nil and frame.npdu then put(b, e, kind, value, flags) end
  end

  local function payload(value, item)
    local data = frame.data
    data[#data + 1] = value
    frame.spans[#data] = item
    field(item, item, CLASS.DATA, value)
    put_packet(item.b, item.e, DATA, value, 0)
    if not frame.npdu or frame.header_complete then return end
    local fields
    fields, frame.header_complete = npdu_fields(data)
    for _, found in ipairs(fields) do
      if found.last == #data then emit(frame.spans[found.first].b, item.e, ROW_NETWORK, found.cls, found.value) end
    end
  end

  local function sent_check()
    local check, sent = frame.check, 0
    if not frame.extended then return check[1].v + 256 * check[2].v end
    local state, count = new_unstuffer(), 0
    for _, item in ipairs(check) do
      local value = unstuff(state, item.v)
      if value ~= nil then
        sent = sent + value * 256 ^ count
        count = count + 1
      end
    end
    if state.bad or state.left > 0 or count ~= 4 then return 0 end
    return sent
  end

  local function finish(last)
    local right = true
    if frame.length > 0 then
      local first, sent = frame.check[1], sent_check()
      local computed = frame.extended and (-1 - frame.crc) % 2 ^ 32 or 0xFFFF - frame.crc
      right = sent == computed
      field(first, last, frame.extended and CLASS.CRC32K or CLASS.DATA_CRC, sent)
      if not right then
        fault(first, last, frame.extended and CLASS.WRONG_CRC32K or CLASS.WRONG_DATA_CRC, sent)
      elseif frame.extended and (frame.unstuffer.bad or frame.unstuffer.left > 0) then
        right = false
        fault(first, last, CLASS.WRONG_CODING)
      end
    end
    emit(frame.first.b, last.e, ROW_FRAMES, frame_class(frame.type), frame_text(frame))
    put_packet(frame.check[1] and frame.check[1].b or last.b, last.e, BOUNDARY, 0, right and 0 or DAMAGED)
    frame = nil
  end

  local function frame_byte(item)
    frame.count = frame.count + 1
    if frame.count <= frame.data_length then
      if not frame.extended then
        frame.crc = reflected_crc(frame.crc, item.v, 0x8408)
        return payload(item.v, item)
      end
      frame.crc = reflected_crc(frame.crc, item.v, 0xEB31D82E)
      local value = unstuff(frame.unstuffer, item.v)
      if value ~= nil then payload(value, item) end
      return
    end
    frame.check[#frame.check + 1] = item
    if frame.count == frame.length + CHECK_BYTES then finish(item) end
  end

  local function accept_header()
    local type, destination, source = header[3].v, header[4].v, header[5].v
    local length = 256 * header[6].v + header[7].v
    local first, last = header[1], header[HEADER_BYTES]
    local extended = type >= FIRST_EXTENDED_TYPE and type <= LAST_EXTENDED_TYPE
    if header_crc_of(header) ~= last.v then
      if in_step then fault(first, last, CLASS.WRONG_HEADER_CRC, last.v) end
      return false
    end
    in_step = true
    if not extended and length > MOST_DATA then
      fault(first, last, CLASS.TOO_LONG, length)
      return false
    end
    if extended and (length < LEAST_EXTENDED_LENGTH or length > MOST_EXTENDED_LENGTH) then
      fault(first, last, CLASS.WRONG_EXTENDED_LENGTH, length)
      return false
    end
    field(first, header[2], CLASS.PREAMBLE)
    field(header[3], header[3], CLASS.FRAME_TYPE, type)
    field(header[4], header[4], destination == BROADCAST and CLASS.TO_ALL or CLASS.DESTINATION, destination)
    field(header[5], header[5], CLASS.SOURCE, source)
    field(header[6], header[7], CLASS.LENGTH, length)
    field(last, last, CLASS.HEADER_CRC, last.v)
    local known = FRAME_TYPES[type]
    frame = {
      first = first, type = type, destination = destination, source = source, length = length, extended = extended,
      data_length = extended and length + CHECK_BYTES - EXTENDED_CHECK_BYTES or length, count = 0, data = {},
      spans = {}, check = {}, npdu = known ~= nil and known.npdu == true, unstuffer = new_unstuffer(),
      crc = extended and -1 or 0xFFFF,
    }
    put_packet(first.b, last.e, BEGIN, source * 256 + destination, 0)
    if length == 0 then finish(last) end
    return true
  end

  local function search_byte(item)
    local n = #header
    if n == 0 then
      if item.v == PREAMBLE_1 then header[1] = item end
    elseif n == 1 and item.v ~= PREAMBLE_2 then
      header = item.v == PREAMBLE_1 and { item } or {}
    else
      header[n + 1] = item
      if n + 1 < HEADER_BYTES then return end
      local taken = header
      local accepted = accept_header()
      header = {}
      if not accepted then
        for i = 2, HEADER_BYTES do search_byte(taken[i]) end
      end
    end
  end

  local function drop(b, e)
    if frame ~= nil then put_packet(b, e, BOUNDARY, 0, DAMAGED) end
    header, frame = {}, nil
  end

  local function cut()
    local first = frame and frame.first or (in_step and #header >= 2 and header[1])
    if first then fault(first, { e = last_end }, CLASS.CUT) end
    drop(last_end - 1, last_end)
  end

  local function data_item(item, damaged)
    if damaged then
      if in_step then fault(item, item, CLASS.DAMAGED, item.v) end
      return drop(item.b, item.e)
    end
    if frame ~= nil then frame_byte(item) else search_byte(item) end
  end

  while true do
    local pending = frame ~= nil or #header > 0
    local b, e, kind, value, flags = input.next(pending and floor(last_end + BITS_TO_SEE_PAUSE * bit_length) or nil)
    if b == nil then break end
    if kind == SILENCE then
      cut()
    else
      local damaged = band(flags, DAMAGED) ~= 0
      if kind == DATA then
        bit_length = (e - b) / 8
        if b - last_end > MOST_BITS_BETWEEN_BYTES * bit_length then cut() end
        data_item({ b = b, e = e, v = value }, damaged)
      elseif kind == BOUNDARY then
        if damaged then header, frame = {}, nil else cut() end
      end
      last_end = e
    end
    sig.settle(frame and frame.first.b or header[1] and header[1].b or last_end)
  end
end

local IN_FRAMES, IN_FIELDS, IN_NETWORK, IN_ERRORS = { ROW_FRAMES }, { ROW_FIELDS }, { ROW_NETWORK }, { ROW_ERRORS }

local classes = {}
local function class(rows, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = rows }
end

for _, known in pairs(FRAME_TYPES) do class(IN_FRAMES, known.cls, known.name, "text", known.role) end
class(IN_FRAMES, CLASS.RESERVED_FRAME, "Reserved frame type", "text", "info")
class(IN_FRAMES, CLASS.PROPRIETARY_FRAME, "Proprietary frame", "text", "info")

class(IN_FIELDS, CLASS.PREAMBLE, "Preamble", nil, "start")
class(IN_FIELDS, CLASS.FRAME_TYPE, "Frame type", "decimal", "control")
class(IN_FIELDS, CLASS.DESTINATION, "Destination", "decimal", "address")
class(IN_FIELDS, CLASS.TO_ALL, "Destination: all", nil, "address")
class(IN_FIELDS, CLASS.SOURCE, "Source", "decimal", "address")
class(IN_FIELDS, CLASS.LENGTH, "Length", "decimal", "control")
class(IN_FIELDS, CLASS.HEADER_CRC, "Header CRC", "hex", "control", 2)
class(IN_FIELDS, CLASS.DATA, "Data", "hex", "data", 2)
class(IN_FIELDS, CLASS.DATA_CRC, "Data CRC", "hex", "control", 4)
class(IN_FIELDS, CLASS.CRC32K, "CRC-32K", "hex", "control", 8)

class(IN_ERRORS, CLASS.WRONG_HEADER_CRC, "Wrong header CRC", "hex", "error", 2)
class(IN_ERRORS, CLASS.WRONG_DATA_CRC, "Wrong data CRC", "hex", "error", 4)
class(IN_ERRORS, CLASS.WRONG_CRC32K, "Wrong CRC-32K", "hex", "error", 8)
class(IN_ERRORS, CLASS.WRONG_CODING, "Wrong COBS coding", nil, "error")
class(IN_ERRORS, CLASS.CUT, "Frame cut", nil, "error")
class(IN_ERRORS, CLASS.DAMAGED, "Damaged byte", "hex", "error", 2)
class(IN_ERRORS, CLASS.TOO_LONG, "Data length above 501", "decimal", "error")
class(IN_ERRORS, CLASS.WRONG_EXTENDED_LENGTH, "Extended frame length out of range", "decimal", "error")

class(IN_NETWORK, CLASS.VERSION, "Version", "decimal", "control")
class(IN_NETWORK, CLASS.CONTROL, "Control", "hex", "control", 2)
class(IN_NETWORK, CLASS.DNET, "Destination network", "decimal", "address")
class(IN_NETWORK, CLASS.DMAC, "Destination MAC", "bytes", "address")
class(IN_NETWORK, CLASS.SNET, "Source network", "decimal", "address")
class(IN_NETWORK, CLASS.SMAC, "Source MAC", "bytes", "address")
class(IN_NETWORK, CLASS.HOPS, "Hop count", "decimal", "control")
class(IN_NETWORK, CLASS.INVOKE, "Invoke ID", "decimal", "control")
class(IN_NETWORK, CLASS.OTHER_MESSAGE, "Network message", "decimal", "control")
class(IN_NETWORK, CLASS.PROPRIETARY_MESSAGE, "Proprietary network message", "decimal", "control")
class(IN_NETWORK, CLASS.OTHER_SERVICE, "Service", "decimal", "data")
for kind, name in pairs(APDU_TYPES) do class(IN_NETWORK, CLASS.APDU + kind, name, nil, "control") end
for code, name in pairs(NETWORK_MESSAGES) do class(IN_NETWORK, CLASS.MESSAGE + code, name, nil, "control") end
for code, name in pairs(CONFIRMED_SERVICES) do class(IN_NETWORK, CLASS.CONFIRMED + code, name, nil, "data") end
for code, name in pairs(UNCONFIRMED_SERVICES) do class(IN_NETWORK, CLASS.UNCONFIRMED + code, name, nil, "data") end
table.sort(classes, function(a, z) return a.id < z.id end)

decoder {
  name = "bacnet_mstp",
  display = "BACnet MS/TP",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of MS/TP line", type = "words", width = 8, display = "Input" },
  },
  outputs = {
    { name = "packets", description = "NPDU of each data frame", type = "packets", width = 8, carries = "bacnet",
      display = "Packets" },
  },
  classes = classes,
  rows = {
    { id = ROW_FRAMES, name = "Frames" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_NETWORK, name = "Network" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts)
    return ceil(BITS_OF_LATEST_RESULT * facts.sample_rate_millihertz / 1000 / LOWEST_BIT_RATE)
  end,
  decode = decode,
}
