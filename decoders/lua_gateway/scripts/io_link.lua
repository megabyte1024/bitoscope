-- SPDX-License-Identifier: MIT

local ROW_MESSAGES, ROW_FIELDS, ROW_ISDU, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  PD_READ = 0, PD_WRITE = 1, PROCESS = 2, IDLE = 3, PAGE_READ = 4, PAGE_WRITE = 5, COMMAND = 6, DIAG_READ = 7, DIAG_WRITE = 8,
  CONFIRM = 9, ISDU_READ = 10, ISDU_WRITE = 11, ISDU_ABORT = 12, WAKE_UP = 13,
  ADDRESS = 16, FLOW = 17, CHANNEL = 18, READ = 22, WRITE = 23, CHECKSUM = 24, TYPE = 25, PD_OUT = 26, PD_IN = 27, OD = 28,
  RAW = 29, PD_INVALID = 30, EVENT = 31,
  MASTER_CYCLE = 32, MIN_CYCLE = 33, CAPABILITY = 34, REVISION = 35, IN_BITS = 36, OUT_BITS = 37, VENDOR_MSB = 38,
  VENDOR_LSB = 39, VENDOR = 40, DEVICE_BYTE = 41, DEVICE = 42, FUNCTION_BYTE = 43, SYSTEM_COMMAND = 44, PARAMETER = 45,
  STATUS = 46, QUALIFIER = 47, CODE_HIGH = 48, CODE_LOW = 49,
  SERVICE = 50, LENGTH = 51, INDEX = 52, SUBINDEX = 53, ISDU_DATA = 54, CHKPDU = 55, ERROR_CODE = 56, ADDITIONAL_CODE = 57,
  FALLBACK = 64, MASTER_IDENT = 65, DEVICE_IDENT = 66, STARTUP = 67, OUTPUT_OPERATE = 68, OPERATE = 69, PREOPERATE = 70,
  ASK_INDEX = 80, ASK_SUBINDEX = 81, TELL_INDEX = 82, DATA_READ = 83, TEXT_READ = 84, NOTHING_READ = 85, WRITTEN = 86,
  READ_FAILED = 87, WRITE_FAILED = 88,
  WRONG_MASTER = 96, WRONG_DEVICE = 97, NO_ANSWER = 98, CUT = 99, DAMAGED = 100, WRONG_CHKPDU = 101,
}

local PROCESS_CHANNEL, PAGE_CHANNEL, DIAG_CHANNEL, ISDU_CHANNEL = 0, 1, 2, 3
local FLOW_START, FLOW_IDLE_1, FLOW_IDLE_2, FLOW_ABORT = 0x10, 0x11, 0x12, 0x1F

local COMMANDS = {
  [0x5A] = CLASS.FALLBACK, [0x95] = CLASS.MASTER_IDENT, [0x96] = CLASS.DEVICE_IDENT, [0x97] = CLASS.STARTUP,
  [0x98] = CLASS.OUTPUT_OPERATE, [0x99] = CLASS.OPERATE, [0x9A] = CLASS.PREOPERATE,
}

local ERROR_NAMES = {
  [0x8000] = "application error", [0x8011] = "index not available", [0x8012] = "subindex not available",
  [0x8020] = "service not available now", [0x8021] = "service not available, local control",
  [0x8022] = "service not available, Device control", [0x8023] = "access denied", [0x8030] = "value out of range",
  [0x8031] = "value above limit", [0x8032] = "value below limit", [0x8033] = "length overrun", [0x8034] = "length underrun",
  [0x8035] = "function not available", [0x8036] = "function unavailable now", [0x8040] = "invalid parameter set",
  [0x8041] = "inconsistent parameter set", [0x8082] = "application not ready",
}

local SERVICES = {
  [1] = "Write request", [2] = "Write request", [3] = "Write request", [4] = "Write failed", [5] = "Write response",
  [9] = "Read request", [10] = "Read request", [11] = "Read request", [12] = "Read failed", [13] = "Read response",
}
local RESPONSES = { [4] = true, [5] = true, [12] = true, [13] = true }

local OD_OF_PREOPERATE = { [0] = 1, 2, 8, 32 }
local OD_OF_OPERATE = { [0] = 1, [1] = 2, [4] = 1, [5] = 2, [6] = 8, [7] = 32 }
local OD_LENGTHS = { [1] = true, [2] = true, [8] = true, [32] = true }

local FRAME_BITS = 11
local PAUSE_BITS = 14
local PAUSE_BITS_AFTER_NO_ANSWER = 24
local MOST_BITS_INSIDE_REQUEST, LEAST_BITS_BEFORE_ANSWER, MOST_BITS_INSIDE_ANSWER = 4.5, 3.5, 6.5
local MOST_BYTES = 2 + 32 + 32 + 32 + 1
local BITS_OF_LATEST_RESULT = MOST_BYTES * (8 + PAUSE_BITS) + PAUSE_BITS + 9
local LOWEST_BIT_RATE = 4800
local SECONDS_OF_ISDU_TIMEOUT = 5
local SHORTEST_WAKE_UP_US, LONGEST_WAKE_UP_US = 70, 90

local floor, ceil, format, byte, min = math.floor, math.ceil, string.format, string.byte, math.min
local band, bxor, rshift = bit.band, bit.bxor, bit.rshift

local function text_value(text) return { byte(text, 1, -1) } end

local function compressed(sum)
  local six = 0
  for _, mask in ipairs({ 0xAA, 0x55, 0xC0, 0x30, 0x0C, 0x03 }) do
    local odd = band(sum, mask)
    odd = bxor(odd, rshift(odd, 4))
    odd = bxor(odd, rshift(odd, 2))
    six = six * 2 + band(bxor(odd, rshift(odd, 1)), 1)
  end
  return six
end

local function octets_of(code)
  if code == nil then return nil end
  return code >= 128 and band(code, 31) + 1 or ceil(band(code, 31) / 8)
end

local function cycle_text(value)
  if value == 0 then return "none" end
  local base, times = floor(value / 64), value % 64
  if base == 3 then return format("reserved 0x%02X", value) end
  local tenths = base == 0 and times or base == 1 and 64 + 4 * times or 320 + 16 * times
  return format("%d.%d ms", floor(tenths / 10), tenths % 10)
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local rate = sig.facts.sample_rate_millihertz
  local options = sig.facts.options
  local od_option, in_option, out_option = tonumber(options.on_request), tonumber(options.pd_in), tonumber(options.pd_out)
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED
  local isdu_timeout = SECONDS_OF_ISDU_TIMEOUT * rate / 1000

  local group, damaged = {}, false
  local reading = false
  local last_end, pause, unit = nil, 0, 0
  local bits_before_message = PAUSE_BITS
  local page = {}
  local learned = {}
  local isdu, request = nil, nil

  local function field(item, cls, value) emit(item.b, item.e, ROW_FIELDS, cls, value or 0) end
  local function part(item, from, to, cls, value)
    local one_bit = (item.e - item.b) / 8
    emit(item.b + floor(from * one_bit), item.b + floor(to * one_bit), ROW_FIELDS, cls, value or 0)
  end
  local function fault(b, e, cls, value) emit(b, e, ROW_ERRORS, cls, value) end

  local function head()
    local mc, ckt = group[1].value, group[2].value
    return { mc = mc, read = mc >= 128, channel = band(rshift(mc, 5), 3), address = mc % 32, type = rshift(ckt, 6) }
  end

  local function right(from, to, check_at)
    local sum = 0x52
    for k = from, to do
      local value = group[k].value
      sum = bxor(sum, k == check_at and band(value, 0xC0) or value)
    end
    return compressed(sum) == group[check_at].value % 64
  end
  local function master_right(length) return right(1, length, 2) end
  local function device_right(length, total) return right(length + 1, total, total) end

  local function capability()
    local value = page[3]
    if value == nil then return nil, nil end
    return OD_OF_PREOPERATE[band(rshift(value, 4), 3)], OD_OF_OPERATE[band(rshift(value, 1), 7)]
  end

  local function declared_lengths()
    local _, operate = capability()
    return out_option or octets_of(page[6]), od_option or operate, in_option or octets_of(page[5])
  end

  local function shape_key(message)
    return format("%d %s %s", message.type, tostring(message.read), tostring(message.channel == PROCESS_CHANNEL))
  end

  local function shapes_of(message)
    local read = message.read
    if message.type == 0 then return { { length = read and 2 or 3, total = 4 } } end
    local shapes = {}
    local function add(k, m, n)
      shapes[#shapes + 1] = { length = 2 + k + (read and 0 or m), total = 3 + k + m + n }
    end
    if message.type == 1 and message.channel == PROCESS_CHANNEL then
      shapes[1] = { length = read and 2 or 4, total = 5 }
    elseif message.type == 1 then
      local preoperate, operate = capability()
      if od_option then
        add(0, od_option, 0)
      else
        if preoperate and preoperate > 1 then add(0, preoperate, 0) end
        if operate and operate > 1 and operate ~= preoperate then add(0, operate, 0) end
      end
    elseif message.type == 2 then
      local k, m, n = declared_lengths()
      if k and m and n then add(k, m, n) end
    end
    if #shapes == 0 then shapes[1] = learned[shape_key(message)] end
    return shapes
  end

  local function split(message, length, total)
    local read = message.read
    if message.type == 0 then return 0, 1, 0 end
    if message.type == 1 and message.channel == PROCESS_CHANNEL then
      if read then return 0, 0, 2 end
      return 2, 0, 0
    end
    if message.type == 1 then return 0, read and total - 3 or length - 2, 0 end
    local k, m, n = declared_lengths()
    local seen_read, seen_write = learned["2 true false"], learned["2 false false"]
    k = k or (seen_read and seen_read.length - 2)
    n = n or (seen_write and seen_write.total - seen_write.length - 1)
    local seen = seen_read or seen_write
    m = m or (k and n and seen and seen.total - 3 - k - n)
    local proven_pd = read and length - 2 or total - length - 1
    local mixed = read and total - length - 1 or length - 2
    local known_pd
    if read then known_pd = n else known_pd = k end
    local candidates = { m or false, known_pd and mixed - known_pd or false, mixed == 1 and 1 or false,
                         read and proven_pd == 0 and mixed == 2 and 1 or false }
    for _, od in ipairs(candidates) do
      if od and OD_LENGTHS[od] and od <= mixed then
        if read then return proven_pd, od, mixed - od end
        return mixed - od, od, proven_pd
      end
    end
    if read then return proven_pd, nil, nil end
    return nil, nil, proven_pd
  end

  local function page_field(item, address, write)
    local value = item.value
    if address == 0 then
      field(item, write and COMMANDS[value] or CLASS.OD, value)
    elseif address == 1 or address == 2 then
      field(item, address == 1 and CLASS.MASTER_CYCLE or CLASS.MIN_CYCLE, text_value(cycle_text(value)))
    elseif address == 5 or address == 6 then
      local bits = value >= 128 and 8 * (band(value, 31) + 1) or band(value, 31)
      field(item, address == 5 and CLASS.IN_BITS or CLASS.OUT_BITS, bits)
    elseif address == 8 and page[7] then
      field(item, CLASS.VENDOR, page[7] * 256 + value)
    elseif address == 11 and page[9] and page[10] then
      field(item, CLASS.DEVICE, page[9] * 65536 + page[10] * 256 + value)
    else
      local by_address = {
        [3] = CLASS.CAPABILITY, [4] = CLASS.REVISION, [7] = CLASS.VENDOR_MSB, [8] = CLASS.VENDOR_LSB,
        [9] = CLASS.DEVICE_BYTE, [10] = CLASS.DEVICE_BYTE, [11] = CLASS.DEVICE_BYTE, [12] = CLASS.FUNCTION_BYTE,
        [13] = CLASS.FUNCTION_BYTE, [15] = CLASS.SYSTEM_COMMAND,
      }
      field(item, by_address[address] or address >= 16 and CLASS.PARAMETER or CLASS.OD, value)
    end
  end

  local function diagnosis_class(address)
    if address == 0 then return CLASS.STATUS end
    if address > 18 then return CLASS.OD end
    return ({ CLASS.QUALIFIER, CLASS.CODE_HIGH, CLASS.CODE_LOW })[(address - 1) % 3 + 1]
  end

  local function request_result(bytes, header)
    local service = rshift(bytes[1], 4)
    local form = service % 8
    if #bytes < header + (form == 3 and 2 or 1) + (form == 1 and 0 or 1) + 1 then return nil end
    local index, at = bytes[header + 1], header + 2
    if form == 3 then index, at = index * 256 + bytes[at], at + 1 end
    local sub = 0
    if form ~= 1 then sub, at = bytes[at], at + 1 end
    request = { write = service < 8, index = index }
    local text = format("index 0x%04X", index)
    if sub ~= 0 then text = format("%s, subindex %d", text, sub) end
    if not request.write then
      if sub == 0 then return CLASS.ASK_INDEX, index end
      return CLASS.ASK_SUBINDEX, text_value(text)
    end
    for k = at, #bytes - 1 do text = format("%s%s%02X", text, k == at and ", data " or " ", bytes[k]) end
    return CLASS.TELL_INDEX, text_value(text)
  end

  local function response_result(bytes, header)
    local service = rshift(bytes[1], 4)
    if service == 5 then return CLASS.WRITTEN, 0 end
    if service == 4 or service == 12 then
      local code = (bytes[header + 1] or 0) * 256 + (bytes[header + 2] or 0)
      local name = ERROR_NAMES[code] or (rshift(code, 8) == 0x81 and "vendor specific")
      local text = format(name and "0x%04X, %s" or "0x%04X", code, name)
      return service == 4 and CLASS.WRITE_FAILED or CLASS.READ_FAILED, text_value(text)
    end
    local data = {}
    for k = header + 1, #bytes - 1 do data[#data + 1] = bytes[k] end
    if #data == 0 then return CLASS.NOTHING_READ, 0 end
    local is_text = request and not request.write and request.index >= 0x10 and request.index <= 0x1A
    return is_text and CLASS.TEXT_READ or CLASS.DATA_READ, data
  end

  local function finish_isdu(last)
    local bytes, check = isdu.bytes, 0
    for _, value in ipairs(bytes) do check = bxor(check, value) end
    if check ~= 0 then
      fault(last.b, last.e, CLASS.WRONG_CHKPDU, last.value)
    else
      local result = RESPONSES[rshift(bytes[1], 4)] and response_result or request_result
      local cls, value = result(bytes, isdu.header)
      if cls then emit(isdu.b, last.e, ROW_ISDU, cls, value) end
    end
    isdu = nil
  end

  local function isdu_byte(item)
    local bytes = isdu.bytes
    bytes[#bytes + 1] = item.value
    local at = #bytes
    if at == 1 then
      local short = item.value % 16
      isdu.header = short == 1 and 2 or 1
      isdu.length = short ~= 1 and short or nil
      return field(item, CLASS.SERVICE, text_value(SERVICES[rshift(item.value, 4)]))
    end
    if at == 2 and isdu.header == 2 then
      isdu.length = item.value
      field(item, CLASS.LENGTH, item.value)
      if item.value < 3 then isdu = nil end
      return
    end
    local service, after = rshift(bytes[1], 4), at - isdu.header
    local cls = CLASS.ISDU_DATA
    if at == isdu.length then
      cls = CLASS.CHKPDU
    elseif service == 4 or service == 12 then
      cls = after == 1 and CLASS.ERROR_CODE or CLASS.ADDITIONAL_CODE
    elseif not RESPONSES[service] then
      local index_bytes = service % 8 == 3 and 2 or 1
      if after <= index_bytes then
        cls = CLASS.INDEX
      elseif after == index_bytes + 1 and service % 8 ~= 1 then
        cls = CLASS.SUBINDEX
      end
    end
    field(item, cls, item.value)
    if at == isdu.length then finish_isdu(item) end
  end

  local function isdu_segment(message, first, count)
    local flow, fresh = message.address, false
    if flow == FLOW_START then
      local od = group[first]
      local service = rshift(od.value, 4)
      isdu = nil
      if SERVICES[service] and (RESPONSES[service] == true) == message.read and od.value % 16 ~= 0 then
        isdu, fresh = { read = message.read, flow = 0, b = od.b, bytes = {} }, true
      elseif message.read and (od.value == 0 or od.value == 1) then
        field(od, CLASS.SERVICE, text_value(od.value == 0 and "No service" or "Device busy"))
        first, count = first + 1, count - 1
      end
    elseif isdu and isdu.read == message.read and flow == (isdu.flow + 1) % 16 then
      isdu.flow, fresh = flow, true
    elseif not (isdu and isdu.read == message.read and flow == isdu.flow) then
      isdu = nil
    end
    if isdu then isdu.last = group[#group].e end
    for k = first, first + count - 1 do
      if isdu and fresh then
        isdu_byte(group[k])
      else
        field(group[k], CLASS.OD, group[k].value)
      end
    end
  end

  local function on_request(message, first, count, good)
    local channel, address = message.channel, message.address
    if channel == ISDU_CHANNEL and good then return isdu_segment(message, first, count) end
    local from = first
    if channel == PAGE_CHANNEL then
      page_field(group[first], address, not message.read)
      if good and message.read then page[address] = group[first].value end
      from = first + 1
    elseif channel == DIAG_CHANNEL and (message.read or address ~= 0) then
      field(group[first], diagnosis_class(address), group[first].value)
      from = first + 1
    end
    for k = from, first + count - 1 do field(group[k], CLASS.OD, group[k].value) end
  end

  local function plain(from, to, cls)
    for k = from, to do field(group[k], cls, group[k].value) end
  end

  local function message_class(message)
    local channel, address, read = message.channel, message.address, message.read
    if channel == PROCESS_CHANNEL then return read and CLASS.PD_READ or CLASS.PD_WRITE, address end
    if channel == PAGE_CHANNEL then return read and CLASS.PAGE_READ or CLASS.PAGE_WRITE, address end
    if channel == DIAG_CHANNEL then
      if read then return CLASS.DIAG_READ, address end
      if address == 0 then return CLASS.CONFIRM, 0 end
      return CLASS.DIAG_WRITE, address
    end
    if address == FLOW_IDLE_1 or address == FLOW_IDLE_2 then return message.type == 2 and CLASS.PROCESS or CLASS.IDLE, 0 end
    if address == FLOW_ABORT then return CLASS.ISDU_ABORT, 0 end
    return read and CLASS.ISDU_READ or CLASS.ISDU_WRITE, address
  end

  local function show(message, length, total, good)
    local answered = total > length
    local k, m, n = split(message, length, answered and total or length + 1)
    local cls, value = message_class(message)
    if cls == CLASS.PAGE_WRITE and message.address == 0 and m then cls, value = CLASS.COMMAND, group[3 + k].value end
    emit(group[1].b, group[total].e, ROW_MESSAGES, cls, value)
    local mc, ckt = group[1], group[2]
    local flow = message.channel == ISDU_CHANNEL
    part(mc, 0, 5, flow and CLASS.FLOW or CLASS.ADDRESS, message.address)
    part(mc, 5, 7, CLASS.CHANNEL + message.channel)
    part(mc, 7, 8, message.read and CLASS.READ or CLASS.WRITE)
    part(ckt, 0, 6, CLASS.CHECKSUM, ckt.value % 64)
    part(ckt, 6, 8, CLASS.TYPE, message.type)
    if message.channel == ISDU_CHANNEL and good and not m then isdu = nil end
    if k then
      plain(3, 2 + k, CLASS.PD_OUT)
      if not message.read and m and m > 0 then on_request(message, 3 + k, m, good) end
    else
      plain(3, length, CLASS.RAW)
    end
    if not answered then return end
    if message.read and not m then
      plain(length + 1, total - 1, CLASS.RAW)
    else
      local od = message.read and m or 0
      if od > 0 then on_request(message, length + 1, od, good) end
      plain(length + 1 + od, total - 1, CLASS.PD_IN)
    end
    local cks = group[total]
    part(cks, 0, 6, CLASS.CHECKSUM, cks.value % 64)
    if band(cks.value, 0x40) ~= 0 then part(cks, 6, 7, CLASS.PD_INVALID) end
    if band(cks.value, 0x80) ~= 0 then part(cks, 7, 8, CLASS.EVENT) end
  end

  local function accept(message, length, total)
    learned[shape_key(message)] = { length = length, total = total }
    show(message, length, total, true)
  end

  local function show_wrong(message, length, total)
    show(message, length, total, false)
    if not master_right(length) then fault(group[2].b, group[2].e, CLASS.WRONG_MASTER, group[2].value % 64) end
    if total > length and not device_right(length, total) then
      fault(group[total].b, group[total].e, CLASS.WRONG_DEVICE, group[total].value % 64)
    end
  end

  local function gaps_within(from, to, bits)
    local one_bit = (group[1].e - group[1].b) / 8
    for k = from, to do
      if group[k].b - group[k - 1].e > bits * one_bit then return false end
    end
    return true
  end

  local function answer_follows(length, total)
    local one_bit = (group[1].e - group[1].b) / 8
    return gaps_within(2, length, MOST_BITS_INSIDE_REQUEST) and gaps_within(length + 2, total, MOST_BITS_INSIDE_ANSWER) and
      group[length + 1].b - group[length].e >= LEAST_BITS_BEFORE_ANSWER * one_bit
  end

  local function proven_length(count)
    local found, fits = nil, 0
    for length = 2, count - 1 do
      if master_right(length) and device_right(length, count) and answer_follows(length, count) then
        found, fits = length, fits + 1
      end
    end
    return fits == 1 and found or nil
  end

  local function judge()
    local count = #group
    if count == 1 then return fault(group[1].b, group[1].e, CLASS.CUT, group[1].value) end
    local message = head()
    if count == 2 and not message.read then return fault(group[1].b, group[2].e, CLASS.CUT, message.mc) end
    if message.type == 0 then count = min(count, 4) end
    local shapes = shapes_of(message)
    local exact, may_be_request_alone, all_longer = nil, #shapes == 0, #shapes > 0
    for _, shape in ipairs(shapes) do
      if shape.total == count then
        if master_right(shape.length) and device_right(shape.length, count) then return accept(message, shape.length, count) end
        exact = shape
      end
      may_be_request_alone = may_be_request_alone or shape.length == count
      all_longer = all_longer and shape.total > count
    end
    if not exact and message.type ~= 0 then
      local length = proven_length(count)
      if length then return accept(message, length, count) end
    end
    if exact then return show_wrong(message, exact.length, count) end
    may_be_request_alone = may_be_request_alone and gaps_within(2, count, MOST_BITS_INSIDE_REQUEST)
    if may_be_request_alone and master_right(count) then
      show(message, count, count, false)
      bits_before_message = PAUSE_BITS_AFTER_NO_ANSWER
      fault(group[1].b, group[count].e, CLASS.NO_ANSWER, message.mc)
    elseif may_be_request_alone and (#shapes > 0 or count == 2) then
      show_wrong(message, count, count)
    elseif all_longer then
      for _, shape in ipairs(shapes) do
        if shape.length < count and master_right(shape.length) then
          show(message, shape.length, shape.length, false)
          break
        end
      end
      fault(group[1].b, group[count].e, CLASS.CUT, message.mc)
    end
  end

  local function forget_group() group, damaged = {}, false end

  local function expire_isdu()
    if isdu and group[1].b - isdu.last > isdu_timeout then isdu = nil end
  end

  local function finish()
    if #group > 0 and not damaged then
      expire_isdu()
      judge()
    end
    forget_group()
    reading = false
  end

  local function complete_by_count()
    local count = #group
    if damaged or count < 4 then return end
    local message = head()
    local shapes = shapes_of(message)
    local shape = shapes[1]
    if #shapes == 1 and shape.total == count and master_right(shape.length) and device_right(shape.length, count) then
      expire_isdu()
      accept(message, shape.length, count)
      forget_group()
    end
  end

  local function data(b, e, value, broken)
    unit = (e - b) / 8
    pause = PAUSE_BITS * unit
    if #group > 0 and b - last_end > pause then finish() end
    if #group == 0 then
      reading = reading or b - (last_end or FRAME_BITS * unit) > bits_before_message * unit
      bits_before_message = PAUSE_BITS
    end
    if broken then fault(b, e, CLASS.DAMAGED, value) end
    if not reading then return end
    if #group == MOST_BYTES then
      reading = false
      return forget_group()
    end
    group[#group + 1] = { b = b, e = e, value = value }
    damaged = damaged or broken
    complete_by_count()
  end

  local function boundary(b, e, cut)
    if cut then
      if #group > 0 and b - last_end > pause then finish() end
      forget_group()
    else
      finish()
      local length = (e - b) * 1e9
      if length >= SHORTEST_WAKE_UP_US * rate and length <= LONGEST_WAKE_UP_US * rate then
        emit(b, e, ROW_MESSAGES, CLASS.WAKE_UP)
      end
    end
    reading = false
  end

  while true do
    local b, e, kind, value, flags = input.next(#group > 0 and floor(last_end + pause + 9 * unit) or nil)
    if b == nil then break end
    if kind == SILENCE then
      finish()
    else
      if kind == DATA then
        data(b, e, value, band(flags, DAMAGED) ~= 0)
      elseif kind == BOUNDARY then
        boundary(b, e, band(flags, DAMAGED) ~= 0)
      end
      last_end = e
    end
    local mark = group[1] and group[1].b or last_end
    sig.settle(isdu and min(mark, isdu.b) or mark)
  end

  if #group > 0 and sig.sample_count() - last_end > pause then finish() end
end

local function class(id, row, name, format_name, role, digits)
  return { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end

local function messages(id, name, format_name, role) return class(id, ROW_MESSAGES, name, format_name, role, format_name and 2) end
local function fields(id, name, format_name, role, digits) return class(id, ROW_FIELDS, name, format_name, role, digits) end
local function byte_field(id, name, role) return fields(id, name, "hex", role or "data", 2) end
local function errors(id, name) return class(id, ROW_ERRORS, name, "hex", "error", 2) end
local function isdu_class(id, name, format_name, role, digits) return class(id, ROW_ISDU, name, format_name, role, digits) end

local function lengths(values)
  local allowed = { { value = "auto", display = "Automatic" } }
  for _, value in ipairs(values) do allowed[#allowed + 1] = tostring(value) end
  return allowed
end

local PD_LENGTHS = {}
for octets = 0, 32 do PD_LENGTHS[#PD_LENGTHS + 1] = octets end

local function length_option(name, description, shown, values)
  return { name = name, description = description, type = "string", default_value = "auto", allowed_values = lengths(values),
           display = shown }
end

decoder {
  name = "io_link",
  display = "IO-Link",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of IO-Link line", type = "words", width = 8, display = "Input" },
  },
  options = {
    length_option("on_request", "bytes of on-request data in one message, if capture does not show it",
                  "On-request data bytes", { 1, 2, 8, 32 }),
    length_option("pd_in", "bytes of process data from Device, if capture does not show it", "Process data bytes in",
                  PD_LENGTHS),
    length_option("pd_out", "bytes of process data to Device, if capture does not show it", "Process data bytes out",
                  PD_LENGTHS),
  },
  classes = {
    messages(CLASS.PD_READ, "Read process data", "hex", "data"),
    messages(CLASS.PD_WRITE, "Write process data", "hex", "data"),
    messages(CLASS.PROCESS, "Process data", nil, "data"),
    messages(CLASS.IDLE, "Idle", nil, "info"),
    messages(CLASS.PAGE_READ, "Read page", "hex", "address"),
    messages(CLASS.PAGE_WRITE, "Write page", "hex", "address"),
    messages(CLASS.COMMAND, "Master command", "hex", "control"),
    messages(CLASS.DIAG_READ, "Read diagnosis", "hex", "control"),
    messages(CLASS.DIAG_WRITE, "Write diagnosis", "hex", "control"),
    messages(CLASS.CONFIRM, "Event confirmation", nil, "control"),
    messages(CLASS.ISDU_READ, "Read ISDU", "hex", "address"),
    messages(CLASS.ISDU_WRITE, "Write ISDU", "hex", "address"),
    messages(CLASS.ISDU_ABORT, "Abort ISDU", nil, "control"),
    messages(CLASS.WAKE_UP, "Wake-up", nil, "start"),
    byte_field(CLASS.ADDRESS, "Address", "address"),
    byte_field(CLASS.FLOW, "FlowCTRL", "address"),
    fields(CLASS.CHANNEL + PROCESS_CHANNEL, "Process channel", nil, "control"),
    fields(CLASS.CHANNEL + PAGE_CHANNEL, "Page channel", nil, "control"),
    fields(CLASS.CHANNEL + DIAG_CHANNEL, "Diagnosis channel", nil, "control"),
    fields(CLASS.CHANNEL + ISDU_CHANNEL, "ISDU channel", nil, "control"),
    fields(CLASS.READ, "Read", nil, "control"),
    fields(CLASS.WRITE, "Write", nil, "control"),
    byte_field(CLASS.CHECKSUM, "Checksum", "ok"),
    fields(CLASS.TYPE, "M-sequence type", "decimal", "info"),
    byte_field(CLASS.PD_OUT, "PD out"),
    byte_field(CLASS.PD_IN, "PD in"),
    byte_field(CLASS.OD, "OD"),
    byte_field(CLASS.RAW, "Data byte"),
    fields(CLASS.PD_INVALID, "PD invalid", nil, "error"),
    fields(CLASS.EVENT, "Event", nil, "error"),
    fields(CLASS.MASTER_CYCLE, "MasterCycleTime", "text", "info"),
    fields(CLASS.MIN_CYCLE, "MinCycleTime", "text", "info"),
    byte_field(CLASS.CAPABILITY, "M-sequence capability", "info"),
    byte_field(CLASS.REVISION, "RevisionID", "info"),
    fields(CLASS.IN_BITS, "PD in bits", "decimal", "info"),
    fields(CLASS.OUT_BITS, "PD out bits", "decimal", "info"),
    byte_field(CLASS.VENDOR_MSB, "Vendor ID MSB", "info"),
    byte_field(CLASS.VENDOR_LSB, "Vendor ID LSB", "info"),
    fields(CLASS.VENDOR, "Vendor ID", "hex", "info", 4),
    byte_field(CLASS.DEVICE_BYTE, "Device ID byte", "info"),
    fields(CLASS.DEVICE, "Device ID", "hex", "info", 6),
    byte_field(CLASS.FUNCTION_BYTE, "Function ID byte", "info"),
    byte_field(CLASS.SYSTEM_COMMAND, "System command", "control"),
    byte_field(CLASS.PARAMETER, "Vendor parameter"),
    byte_field(CLASS.STATUS, "Status code", "info"),
    byte_field(CLASS.QUALIFIER, "Event qualifier", "info"),
    byte_field(CLASS.CODE_HIGH, "Event code high"),
    byte_field(CLASS.CODE_LOW, "Event code low"),
    fields(CLASS.SERVICE, "", "text", "control"),
    fields(CLASS.LENGTH, "Length", "decimal", "info"),
    byte_field(CLASS.INDEX, "Index", "address"),
    byte_field(CLASS.SUBINDEX, "Subindex", "address"),
    byte_field(CLASS.ISDU_DATA, "ISDU data"),
    byte_field(CLASS.CHKPDU, "CHKPDU", "ok"),
    byte_field(CLASS.ERROR_CODE, "ErrorCode", "error"),
    byte_field(CLASS.ADDITIONAL_CODE, "AdditionalCode", "error"),
    fields(CLASS.FALLBACK, "Fallback", nil, "control"),
    fields(CLASS.MASTER_IDENT, "MasterIdent", nil, "control"),
    fields(CLASS.DEVICE_IDENT, "DeviceIdent", nil, "control"),
    fields(CLASS.STARTUP, "DeviceStartup", nil, "control"),
    fields(CLASS.OUTPUT_OPERATE, "ProcessDataOutputOperate", nil, "control"),
    fields(CLASS.OPERATE, "DeviceOperate", nil, "control"),
    fields(CLASS.PREOPERATE, "DevicePreoperate", nil, "control"),
    isdu_class(CLASS.ASK_INDEX, "Read index", "hex", "address", 4),
    isdu_class(CLASS.ASK_SUBINDEX, "Read", "text", "address"),
    isdu_class(CLASS.TELL_INDEX, "Write", "text", "address"),
    isdu_class(CLASS.DATA_READ, "Read response", "bytes", "data"),
    isdu_class(CLASS.TEXT_READ, "Read response", "text", "data"),
    isdu_class(CLASS.NOTHING_READ, "Read response", nil, "data"),
    isdu_class(CLASS.WRITTEN, "Write response", nil, "ok"),
    isdu_class(CLASS.READ_FAILED, "Read failed", "text", "error"),
    isdu_class(CLASS.WRITE_FAILED, "Write failed", "text", "error"),
    errors(CLASS.WRONG_MASTER, "Wrong checksum of master"),
    errors(CLASS.WRONG_DEVICE, "Wrong checksum of device"),
    errors(CLASS.NO_ANSWER, "No answer"),
    errors(CLASS.CUT, "Message cut"),
    errors(CLASS.DAMAGED, "Damaged byte"),
    errors(CLASS.WRONG_CHKPDU, "Wrong check byte of ISDU"),
  },
  rows = {
    { id = ROW_MESSAGES, name = "Messages" }, { id = ROW_FIELDS, name = "Fields" }, { id = ROW_ISDU, name = "ISDU" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts)
    return ceil(facts.sample_rate_millihertz / 1000 * BITS_OF_LATEST_RESULT / LOWEST_BIT_RATE)
  end,
  decode = decode,
}
