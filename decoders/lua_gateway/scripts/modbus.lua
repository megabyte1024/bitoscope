-- SPDX-License-Identifier: MIT

local ROW_FRAMES, ROW_FIELDS, ROW_ERRORS, ROW_OTHER = 0, 1, 2, 3

local CLASS = {
  REQUEST = 0, ANSWER = 1, EITHER = 2, OTHER = 3,
  DEVICE = 8, FUNCTION = 9, START = 10, COUNT = 11, BYTE_COUNT = 12, REGISTER = 13, VALUE = 14, COILS = 15, DATA = 16,
  EXCEPTION_CODE = 17, CRC = 18, LRC = 19, SUB_FUNCTION = 20, AND_MASK = 21, OR_MASK = 22, ADDRESS = 23,
  WRONG_CRC = 32, WRONG_LRC = 33, TOO_SHORT = 34, TOO_LONG = 35, PAUSE_INSIDE = 36, EXCEPTION = 37, DAMAGED = 38,
  MISFIT = 39, NOT_HEX = 40, ODD_DIGITS = 41, NO_END = 42, PAUSE_ABOVE = 43, NO_PAUSE = 44, NOT_8_BITS = 45,
  COUNT_GROUPED = 24,
}

local NAMES = {
  [1] = "Read coils", [2] = "Read discrete inputs", [3] = "Read holding registers", [4] = "Read input registers",
  [5] = "Write single coil", [6] = "Write single register", [7] = "Read exception status", [8] = "Diagnostics",
  [11] = "Get comm event counter", [12] = "Get comm event log", [15] = "Write multiple coils",
  [16] = "Write multiple registers", [17] = "Report server ID", [20] = "Read file record", [21] = "Write file record",
  [22] = "Mask write register", [23] = "Read/write multiple registers", [24] = "Read FIFO queue",
  [43] = "Read device identification",
}
local WRITES = { [5] = true, [6] = true, [8] = true, [15] = true, [16] = true, [21] = true, [22] = true }

local EXCEPTIONS = {
  [1] = "illegal function", [2] = "illegal data address", [3] = "illegal data value", [4] = "server device failure",
  [5] = "acknowledge", [6] = "server device busy", [7] = "negative acknowledge", [8] = "memory parity error",
  [10] = "gateway path unavailable", [11] = "gateway target device failed to respond",
}

local DIAGNOSTICS = {
  [0] = "return query data", [1] = "restart communications option", [2] = "return diagnostic register",
  [3] = "change ASCII input delimiter", [4] = "force listen only mode", [10] = "clear counters and diagnostic register",
  [11] = "return bus message count", [12] = "return bus communication error count", [13] = "return exception error count",
  [14] = "return server message count", [15] = "return server no response count", [16] = "return server NAK count",
  [17] = "return server busy count", [18] = "return bus character overrun count", [20] = "clear overrun counter and flag",
}

local IDENTIFICATION = { [1] = "basic", [2] = "regular", [3] = "extended", [4] = "one object" }

local SECONDS_OF_LONGEST_RTU_FRAME = 3
local SECONDS_OF_LONGEST_ASCII_FRAME = 10
local SECONDS_OF_PAUSE_INSIDE_JOINED_FRAME = 0.1
local CHARACTERS_THAT_SHOW_SILENCE = 2
local LONGEST_RTU_FRAME = 256
local LONGEST_ASCII_FRAME = 513
local SHORTEST_RTU_FRAME = 4
local MEI_CANOPEN, MEI_DEVICE_IDENTIFICATION = 13, 14
local LISTEN_ONLY_MODE = 4

local floor, format, byte, min, char = math.floor, string.format, string.byte, math.min, string.char
local bxor, band, rshift = bit.bxor, bit.band, bit.rshift

local function text_value(s) return { byte(s, 1, -1) } end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function counted(n, what) return grouped(n) .. " " .. what .. (n == 1 and "" or "s") end

local function hex4(n) return format("0x%04X", n) end
local function hex2(n) return format("0x%02X", n) end

local function crc_with(crc, value)
  crc = bxor(crc, value)
  for _ = 1, 8 do
    if band(crc, 1) == 1 then crc = bxor(rshift(crc, 1), 0xA001) else crc = rshift(crc, 1) end
  end
  return crc
end

local function word(p, i) return p[i] * 256 + p[i + 1] end

local function field(f, cls, at, length, value) f[#f + 1] = { cls = cls, at = at, length = length, value = value } end

local function words_from(f, p, from, cls)
  for i = from, #p - 1, 2 do field(f, cls, i, 2, word(p, i)) end
end

local function bytes_from(f, p, from, cls)
  for i = from, #p do field(f, cls, i, 1, p[i]) end
end

local function diagnostics(p)
  local n = #p
  if n < 5 or (n - 3) % 2 ~= 0 then return nil end
  local sub = word(p, 2)
  if sub ~= 0 and n ~= 5 then return nil end
  local f = {}
  field(f, CLASS.SUB_FUNCTION, 2, 2, sub)
  words_from(f, p, 4, CLASS.VALUE)
  local data = n == 5 and hex4(word(p, 4)) or counted((n - 3) / 2, "word")
  return { fields = f, sub = sub, text = (DIAGNOSTICS[sub] or ("sub-function " .. hex4(sub))) .. ", " .. data }
end

local function file_records_read(p)
  local n = #p
  if n < 2 or p[2] ~= n - 2 or p[2] < 7 or p[2] > 0xF5 or p[2] % 7 ~= 0 then return nil end
  local f = {}
  field(f, CLASS.BYTE_COUNT, 2, 1, p[2])
  for i = 3, n, 7 do
    if p[i] ~= 6 then return nil end
    bytes_from(f, { unpack(p, 1, i) }, i, CLASS.DATA)
    words_from(f, { unpack(p, 1, i + 6) }, i + 1, CLASS.VALUE)
  end
  return { fields = f, text = counted((n - 2) / 7, "record") }
end

local function file_records_data(p)
  local n = #p
  if n < 2 or p[2] ~= n - 2 or p[2] < 2 then return nil end
  local f = {}
  field(f, CLASS.BYTE_COUNT, 2, 1, p[2])
  local i, records = 3, 0
  while i <= n do
    local length = p[i]
    if length < 1 or length % 2 ~= 1 or i + length > n or p[i + 1] ~= 6 then return nil end
    field(f, CLASS.BYTE_COUNT, i, 1, length)
    field(f, CLASS.DATA, i + 1, 1, 6)
    words_from(f, { unpack(p, 1, i + length) }, i + 2, CLASS.REGISTER)
    i = i + length + 1
    records = records + 1
  end
  return { fields = f, text = counted(records, "record") }
end

local function file_records_written(p)
  local n = #p
  if n < 2 or p[2] ~= n - 2 or p[2] < 9 then return nil end
  local f = {}
  field(f, CLASS.BYTE_COUNT, 2, 1, p[2])
  local i, records = 3, 0
  while i <= n do
    if i + 6 > n or p[i] ~= 6 then return nil end
    local length = word(p, i + 5)
    local last = i + 6 + 2 * length
    if length < 1 or last > n then return nil end
    field(f, CLASS.DATA, i, 1, 6)
    words_from(f, { unpack(p, 1, i + 6) }, i + 1, CLASS.VALUE)
    words_from(f, { unpack(p, 1, last) }, i + 7, CLASS.REGISTER)
    i = last + 1
    records = records + 1
  end
  return { fields = f, text = counted(records, "record") }
end

local function bits_request(p, what)
  if #p ~= 5 then return nil end
  local count = word(p, 4)
  if count < 1 or count > 2000 then return nil end
  local f = {}
  field(f, CLASS.START, 2, 2, word(p, 2))
  field(f, CLASS.COUNT, 4, 2, count)
  return { fields = f, count = count, text = hex4(word(p, 2)) .. ", " .. counted(count, what) }
end

local function registers_request(p)
  local r = bits_request(p, "register")
  return r ~= nil and r.count <= 125 and r or nil
end

local function byte_counted(p, even)
  if #p < 3 or p[2] ~= #p - 2 or p[2] > (even and 250 or 251) or (even and p[2] % 2 ~= 0) then return nil end
  local f = {}
  field(f, CLASS.BYTE_COUNT, 2, 1, p[2])
  return f
end

local function single_write(p, coil)
  if #p ~= 5 then return nil end
  local value = word(p, 4)
  if coil and value ~= 0 and value ~= 0xFF00 then return nil end
  local f = {}
  field(f, CLASS.ADDRESS, 2, 2, word(p, 2))
  field(f, CLASS.VALUE, 4, 2, value)
  local text = coil and (hex4(word(p, 2)) .. ", " .. (value == 0 and "off" or "on")) or (hex4(word(p, 2)) .. " = " .. hex4(value))
  return { fields = f, text = text }
end

local function multiple_request(p, bits)
  if #p < 7 then return nil end
  local count, bytes = word(p, 4), p[6]
  if count < 1 or count > (bits and 1968 or 123) or bytes ~= #p - 6 then return nil end
  if bytes ~= (bits and floor((count + 7) / 8) or 2 * count) then return nil end
  local f = {}
  field(f, CLASS.START, 2, 2, word(p, 2))
  field(f, CLASS.COUNT, 4, 2, count)
  field(f, CLASS.BYTE_COUNT, 6, 1, bytes)
  if bits then bytes_from(f, p, 7, CLASS.COILS) else words_from(f, p, 7, CLASS.REGISTER) end
  return { fields = f, start = word(p, 2), count = count,
           text = hex4(word(p, 2)) .. ", " .. counted(count, bits and "coil" or "register") }
end

local function multiple_answer(p, bits)
  local r = bits_request(p, bits and "coil" or "register")
  if r == nil or r.count > (bits and 1968 or 123) then return nil end
  r.start = word(p, 2)
  return r
end

local function mask_write(p)
  if #p ~= 7 then return nil end
  local f = {}
  field(f, CLASS.ADDRESS, 2, 2, word(p, 2))
  field(f, CLASS.AND_MASK, 4, 2, word(p, 4))
  field(f, CLASS.OR_MASK, 6, 2, word(p, 6))
  return { fields = f, text = format("%s, AND %s, OR %s", hex4(word(p, 2)), hex4(word(p, 4)), hex4(word(p, 6))) }
end

local function identification_request(p)
  if #p ~= 4 or p[2] ~= MEI_DEVICE_IDENTIFICATION or IDENTIFICATION[p[3]] == nil then return nil end
  local f = {}
  bytes_from(f, p, 2, CLASS.DATA)
  return { fields = f, text = IDENTIFICATION[p[3]] .. ", object " .. hex2(p[4]) }
end

local function identification_answer(p)
  local n = #p
  if n < 7 or p[2] ~= MEI_DEVICE_IDENTIFICATION or IDENTIFICATION[p[3]] == nil then return nil end
  local objects, i = p[7], 8
  for _ = 1, objects do
    if i + 1 > n then return nil end
    i = i + 2 + p[i + 1]
  end
  if i ~= n + 1 then return nil end
  local f = {}
  bytes_from(f, p, 2, CLASS.DATA)
  return { fields = f, text = IDENTIFICATION[p[3]] .. ", " .. counted(objects, "object") }
end

local function only_function(p) return #p == 1 and { fields = {} } or nil end

local REQUEST = {
  [1] = function(p) return bits_request(p, "coil") end,
  [2] = function(p) return bits_request(p, "input") end,
  [3] = registers_request,
  [4] = registers_request,
  [5] = function(p) return single_write(p, true) end,
  [6] = function(p) return single_write(p, false) end,
  [7] = only_function,
  [8] = diagnostics,
  [11] = only_function,
  [12] = only_function,
  [15] = function(p) return multiple_request(p, true) end,
  [16] = function(p) return multiple_request(p, false) end,
  [17] = only_function,
  [20] = file_records_read,
  [21] = file_records_written,
  [22] = mask_write,
  [23] = function(p)
    if #p < 12 then return nil end
    local read, write, bytes = word(p, 4), word(p, 8), p[10]
    if read < 1 or read > 125 or write < 1 or write > 121 or bytes ~= 2 * write or bytes ~= #p - 10 then return nil end
    local f = {}
    field(f, CLASS.START, 2, 2, word(p, 2))
    field(f, CLASS.COUNT, 4, 2, read)
    field(f, CLASS.START, 6, 2, word(p, 6))
    field(f, CLASS.COUNT, 8, 2, write)
    field(f, CLASS.BYTE_COUNT, 10, 1, bytes)
    words_from(f, p, 11, CLASS.REGISTER)
    return { fields = f, count = read,
             text = format("read %s, %s; write %s, %s", hex4(word(p, 2)), counted(read, "register"), hex4(word(p, 6)),
                           counted(write, "register")) }
  end,
  [24] = function(p)
    if #p ~= 3 then return nil end
    local f = {}
    field(f, CLASS.ADDRESS, 2, 2, word(p, 2))
    return { fields = f, text = hex4(word(p, 2)) }
  end,
  [43] = identification_request,
}

local function bits_answer(p)
  local f = byte_counted(p, false)
  if f == nil then return nil end
  bytes_from(f, p, 3, CLASS.COILS)
  return { fields = f, bytes = p[2], text = counted(p[2], "byte") }
end

local function registers_answer(p)
  local f = byte_counted(p, true)
  if f == nil then return nil end
  words_from(f, p, 3, CLASS.REGISTER)
  return { fields = f, bytes = p[2], text = counted(p[2] / 2, "register") }
end

local ANSWER = {
  [1] = bits_answer,
  [2] = bits_answer,
  [3] = registers_answer,
  [4] = registers_answer,
  [5] = function(p) return single_write(p, true) end,
  [6] = function(p) return single_write(p, false) end,
  [7] = function(p)
    if #p ~= 2 then return nil end
    local f = {}
    field(f, CLASS.DATA, 2, 1, p[2])
    return { fields = f, text = hex2(p[2]) }
  end,
  [8] = diagnostics,
  [11] = function(p)
    if #p ~= 5 then return nil end
    local f = {}
    words_from(f, p, 2, CLASS.VALUE)
    return { fields = f, text = format("status %s, %s", hex4(word(p, 2)), counted(word(p, 4), "event")) }
  end,
  [12] = function(p)
    if #p < 8 or p[2] ~= #p - 2 or p[2] > 70 then return nil end
    local f = {}
    field(f, CLASS.BYTE_COUNT, 2, 1, p[2])
    words_from(f, { unpack(p, 1, 8) }, 3, CLASS.VALUE)
    bytes_from(f, p, 9, CLASS.DATA)
    return { fields = f, text = format("status %s, %s, %s, %s", hex4(word(p, 3)), counted(word(p, 5), "event"),
                                       counted(word(p, 7), "message"), counted(#p - 8, "event byte")) }
  end,
  [15] = function(p) return multiple_answer(p, true) end,
  [16] = function(p) return multiple_answer(p, false) end,
  [17] = function(p)
    local f = byte_counted(p, false)
    if f == nil then return nil end
    bytes_from(f, p, 3, CLASS.DATA)
    return { fields = f, text = counted(p[2], "byte") }
  end,
  [20] = file_records_data,
  [21] = file_records_written,
  [22] = mask_write,
  [23] = registers_answer,
  [24] = function(p)
    if #p < 5 then return nil end
    local bytes, count = word(p, 2), word(p, 4)
    if count > 31 or bytes ~= 2 + 2 * count or bytes ~= #p - 3 then return nil end
    local f = {}
    field(f, CLASS.BYTE_COUNT, 2, 2, bytes)
    field(f, CLASS.COUNT, 4, 2, count)
    words_from(f, p, 6, CLASS.REGISTER)
    return { fields = f, text = counted(count, "register") }
  end,
  [43] = identification_answer,
}

local function function_name(code) return NAMES[code] or ("Function " .. hex2(code)) end

local function is_open_format(pdu_code, mei)
  return (NAMES[pdu_code] == nil and pdu_code < 128) or (pdu_code == 43 and mei == MEI_CANOPEN)
end

local function open_text(device, code, mei, bytes)
  local name = (code == 43 and mei == MEI_CANOPEN) and "CANopen general reference" or function_name(code)
  return format("%s, %d: %s", name, device, counted(bytes, "byte"))
end

local function reading_as_request(p)
  local parse = REQUEST[p[1]]
  return parse ~= nil and parse(p) or nil
end

local function reading_as_answer(device, p)
  if device == 0 then return nil end
  if p[1] >= 128 then
    if #p ~= 2 then return nil end
    local f = {}
    field(f, CLASS.EXCEPTION_CODE, 2, 1, p[2])
    return { fields = f, exception = EXCEPTIONS[p[2]] or ("code " .. hex2(p[2])) }
  end
  local parse = ANSWER[p[1]]
  return parse ~= nil and parse(p) or nil
end

local function answers_to(asked, p, answer)
  local code = p[1] >= 128 and p[1] - 128 or p[1]
  if code ~= asked.code then return false end
  if answer.exception then return true end
  local request = asked.reading
  if code == 1 or code == 2 then return answer.bytes == floor((request.count + 7) / 8) end
  if code == 3 or code == 4 or code == 23 then return answer.bytes == 2 * request.count end
  if code == 15 or code == 16 then return answer.start == request.start and answer.count == request.count end
  if code == 5 or code == 6 or code == 22 then return answer.text == request.text end
  if code == 8 then return answer.sub == request.sub end
  return true
end

local function decode(sig, emit)
  local facts = sig.facts
  local rtu = facts.options.mode == "rtu"
  local rate = facts.sample_rate_millihertz / 1000
  local join_samples = rate * SECONDS_OF_PAUSE_INSIDE_JOINED_FRAME
  local DATA, BOUNDARY, SILENCE = sig.DATA, sig.BOUNDARY, sig.SILENCE

  local lines = {}
  for _, name in ipairs({ "in", "answers" }) do
    local input = sig.inputs[name]
    if input ~= nil then
      lines[#lines + 1] = { input = input, direction = nil, buf = {}, starts = {}, crcs = {}, last_end = 0,
                            frame = nil, may_be_cut = false, frame_silence = 0 }
    end
  end
  if #lines == 2 then
    lines[1].direction, lines[2].direction = "request", "answer"
  end

  local context = { state = "unknown" }
  local completed = false

  local function fault(b, e, cls, text) emit(b, e, ROW_ERRORS, cls, text and text_value(text) or 0) end

  local function context_lost() context.state = "unknown" end

  local function show_frame(line, bytes, begin, frame_end, spans, check_cls, check_value)
    local device = bytes[1]
    local pdu = { unpack(bytes, 2) }
    local code = pdu[1]
    local request, answer
    if line.direction ~= "answer" then request = reading_as_request(pdu) end
    if line.direction ~= "request" then answer = reading_as_answer(device, pdu) end
    if request == nil and answer == nil then return false end

    local kind = request ~= nil and "request" or "answer"
    if request ~= nil and answer ~= nil then
      if context.state == "asked" and context.device == device and answers_to(context, pdu, answer) then
        kind = "answer"
      elseif context.state == "unknown" then
        kind = "either"
      end
    end

    local reading = kind == "answer" and answer or request
    local base = code >= 128 and code - 128 or code
    local name = (code == 128 + 43) and "Encapsulated interface transport" or function_name(base)
    local text, cls
    if kind == "request" then
      cls = CLASS.REQUEST
      local toward = WRITES[base] and "to" or "from"
      text = format("%s %s %s", name, toward, device == 0 and "all" or tostring(device))
      if request.text then text = text .. ": " .. request.text end
      local unanswered = device == 0 or (base == 8 and request.sub == LISTEN_ONLY_MODE)
      context = unanswered and { state = "idle" } or { state = "asked", device = device, code = base, reading = request }
    elseif kind == "answer" then
      cls = CLASS.ANSWER
      text = format("%d answers %s", device, name)
      if answer.exception then
        text = text .. ": exception"
        fault(begin, frame_end, CLASS.EXCEPTION, answer.exception)
      elseif answer.text then
        text = text .. ": " .. answer.text
      end
      context = { state = "idle" }
    else
      cls = CLASS.EITHER
      text = format("%s, %d", name, device)
      if request.text == answer.text and request.text then text = text .. ": " .. request.text end
      context_lost()
    end
    emit(begin, frame_end, ROW_FRAMES, cls, text_value(text))

    local function at(i, length, field_cls, value)
      local b = spans(i)
      local _, e = spans(i + length - 1)
      emit(b, e, ROW_FIELDS, field_cls, value)
    end
    at(1, 1, CLASS.DEVICE, device)
    at(2, 1, CLASS.FUNCTION, code)
    local fields = reading.fields
    if kind == "either" and request.text ~= answer.text then
      fields = {}
      bytes_from(fields, pdu, 2, CLASS.DATA)
    end
    for _, f in ipairs(fields) do
      if f.cls == CLASS.COUNT and f.value >= 1000 then
        at(f.at + 1, f.length, CLASS.COUNT_GROUPED, text_value(grouped(f.value)))
      else
        at(f.at + 1, f.length, f.cls, f.value)
      end
    end
    local check_at = #bytes + 1
    at(check_at, rtu and 2 or 1, check_cls, check_value)
    return true
  end

  local function broken_part(line, first, last)
    local a, z = line.buf[first], line.buf[last]
    context_lost()
    if line.may_be_cut and first == 1 then return end
    local cls = last - first + 1 < SHORTEST_RTU_FRAME and CLASS.TOO_SHORT or CLASS.WRONG_CRC
    fault(a.b, z.e, cls)
  end

  local function clear(line)
    line.buf, line.starts, line.crcs = {}, {}, {}
    line.may_be_cut = false
    line.told = nil
  end

  local function drop_told(line)
    if #line.buf > line.told then
      fault(line.buf[line.told + 1].b, line.buf[#line.buf].e, CLASS.NO_PAUSE)
      context_lost()
    end
    clear(line)
  end

  local function flush_before(line, which)
    for k = 1, which - 1 do broken_part(line, line.starts[k], line.starts[k + 1] - 1) end
  end

  local function flush_all(line)
    if line.told then return drop_told(line) end
    flush_before(line, #line.starts)
    if #line.starts > 0 then broken_part(line, line.starts[#line.starts], #line.buf) end
    clear(line)
  end

  local function bytes_of(line, first)
    local values = {}
    for i = first, #line.buf do values[#values + 1] = line.buf[i].v end
    return values
  end

  local function spans_of(line, first)
    return function(i)
      local item = line.buf[first + i - 1]
      return item.b, item.e
    end
  end

  local function check_silences(line, first)
    for i = first + 1, #line.buf do
      local before, after = line.buf[i - 1], line.buf[i]
      local span = after.e - after.b
      local most = span * 19200 < 8 * rate and floor(rate * 3 / 4000 + span * 3 / 8) or floor(span * 39 / 16)
      if after.b - before.e > most then
        return fault(line.buf[first].b, line.buf[#line.buf].e, CLASS.PAUSE_INSIDE)
      end
    end
  end

  local function try_frame(line, which)
    local first = line.starts[which]
    local n = #line.buf - first + 1
    if n < SHORTEST_RTU_FRAME or line.crcs[which] ~= 0 then return false end
    local values = bytes_of(line, first)
    local crc = values[n - 1] + 256 * values[n]
    values[n], values[n - 1] = nil, nil
    local previous = context
    if not show_frame(line, values, line.buf[first].b, line.buf[#line.buf].e, spans_of(line, first), CLASS.CRC, crc) then
      context = previous
      return false
    end
    flush_before(line, which)
    check_silences(line, first)
    local kept = {}
    for i = first, #line.buf do kept[#kept + 1] = line.buf[i] end
    local crc_of_kept = line.crcs[which]
    clear(line)
    line.buf, line.starts, line.crcs, line.told = kept, { 1 }, { crc_of_kept }, #kept
    completed = true
    return true
  end

  local function close_part(line)
    if #line.starts == 0 then return end
    if line.told then return drop_told(line) end
    for which = #line.starts, 1, -1 do
      local first = line.starts[which]
      local n = #line.buf - first + 1
      if n >= SHORTEST_RTU_FRAME and line.crcs[which] == 0 then
        local b, e = line.buf[first].b, line.buf[#line.buf].e
        local device, code = line.buf[first].v, line.buf[first + 1].v
        flush_before(line, which)
        check_silences(line, first)
        local mei = line.buf[first + 2].v
        if is_open_format(code, mei) then
          emit(b, e, ROW_OTHER, CLASS.OTHER, text_value(open_text(device, code, mei, n - SHORTEST_RTU_FRAME)))
        else
          fault(b, e, CLASS.MISFIT)
        end
        context_lost()
        clear(line)
        return
      end
    end
    line.closed = true
  end

  local function silence_that_ends_frame(span)
    local fast = span * 19200 < 8 * rate
    return fast and floor(rate * 7 / 4000 + span / 4) - 1 or floor((37 * span) / 8) - 1
  end

  local function end_is_shown_at(line)
    if not rtu or #line.starts == 0 or line.closed then return nil end
    local last = line.buf[#line.buf]
    local span = last.e - last.b
    return last.e + silence_that_ends_frame(span) + CHARACTERS_THAT_SHOW_SILENCE * span
  end

  local function rtu_item(line, b, e, value, flags)
    local span = e - b
    local gap = b - line.last_end
    local silence = silence_that_ends_frame(span)
    line.frame_silence = silence
    local first_item = line.last_end == 0
    if line.told and gap > span - span / 16 then drop_told(line) end
    if #line.starts > 0 and gap >= silence and not line.closed then close_part(line) end
    if #line.starts > 0 and gap > join_samples then flush_all(line) end
    if first_item then line.may_be_cut = b < silence end
    local new_part = #line.starts == 0 or line.closed or gap >= silence
    line.closed = false
    if line.overlong then
      if gap < silence then return end
      line.overlong = false
    end
    line.buf[#line.buf + 1] = { b = b, e = e, v = value % 256 }
    if new_part then
      line.starts[#line.starts + 1] = #line.buf
      line.crcs[#line.starts] = 0xFFFF
    end
    for k = 1, #line.starts do line.crcs[k] = crc_with(line.crcs[k], value % 256) end
    if flags % 2 == 1 then fault(b, e, CLASS.DAMAGED) end

    while #line.starts > 1 and #line.buf - line.starts[1] + 1 > LONGEST_RTU_FRAME do
      broken_part(line, 1, line.starts[2] - 1)
      local dropped = line.starts[2] - 1
      local rest = {}
      for i = dropped + 1, #line.buf do rest[#rest + 1] = line.buf[i] end
      line.buf = rest
      table.remove(line.starts, 1)
      table.remove(line.crcs, 1)
      for k = 1, #line.starts do line.starts[k] = line.starts[k] - dropped end
    end
    if #line.buf > LONGEST_RTU_FRAME then
      if line.told then
        drop_told(line)
      else
        fault(line.buf[1].b, e, CLASS.TOO_LONG)
        context_lost()
        clear(line)
      end
      line.overlong = true
      return
    end
    for which = #line.starts, 1, -1 do
      if try_frame(line, which) then return end
    end
  end

  local function ascii_bytes(frame)
    local digits = {}
    for i = 2, #frame - 2 do
      local v = frame[i].v
      if not ((v >= 48 and v <= 57) or (v >= 65 and v <= 70) or (v >= 97 and v <= 102)) then return nil, CLASS.NOT_HEX end
      digits[#digits + 1] = char(v)
    end
    if #digits % 2 ~= 0 then return nil, CLASS.ODD_DIGITS end
    local values, sum = {}, 0
    for i = 1, #digits, 2 do
      values[#values + 1] = tonumber(digits[i] .. digits[i + 1], 16)
      sum = sum + values[#values]
    end
    if #values < 3 then return nil, CLASS.TOO_SHORT end
    if sum % 256 ~= 0 then return nil, CLASS.WRONG_LRC end
    return values
  end

  local function finish_ascii(line)
    local frame = line.frame
    line.frame = nil
    completed = true
    local b, e = frame[1].b, frame[#frame].e
    local values, why = ascii_bytes(frame)
    if values == nil then
      context_lost()
      return fault(b, e, why)
    end
    local lrc = values[#values]
    values[#values] = nil
    local function spans(i) return frame[2 * i].b, frame[2 * i + 1].e end
    local previous = context
    if show_frame(line, values, b, e, spans, CLASS.LRC, lrc) then return end
    context = previous
    context_lost()
    local code = values[2]
    if is_open_format(code, values[3]) then
      emit(b, e, ROW_FRAMES, CLASS.OTHER, text_value(open_text(values[1], code, values[3], #values - 2)))
    else
      fault(b, e, CLASS.MISFIT)
    end
  end

  local function drop_ascii(line, cls)
    local frame = line.frame
    line.frame = nil
    context_lost()
    fault(frame[1].b, frame[#frame].e, cls)
  end

  local function ascii_item(line, b, e, value, flags)
    if flags % 2 == 1 then fault(b, e, CLASS.DAMAGED) end
    if line.frame ~= nil and b - line.last_end > rate then drop_ascii(line, CLASS.PAUSE_ABOVE) end
    local frame = line.frame
    if value == 58 then
      if frame ~= nil then drop_ascii(line, CLASS.NO_END) end
      line.frame = { { b = b, e = e, v = value } }
      return
    end
    if frame == nil then return end
    local after_return = frame[#frame].v == 13
    frame[#frame + 1] = { b = b, e = e, v = value }
    if after_return then
      if value == 10 then finish_ascii(line) else drop_ascii(line, CLASS.NO_END) end
    elseif #frame > LONGEST_ASCII_FRAME then
      drop_ascii(line, CLASS.TOO_LONG)
    end
  end

  local function end_of_input(line)
    local cut_by_capture = sig.sample_count() - line.last_end < (rtu and line.frame_silence or rate)
    if rtu then
      if #line.starts == 0 then return end
      if line.told then return drop_told(line) end
      if not line.closed then close_part(line) end
      if #line.starts == 0 then return end
      flush_before(line, #line.starts)
      if not cut_by_capture then broken_part(line, line.starts[#line.starts], #line.buf) end
      clear(line)
    elseif line.frame ~= nil then
      if cut_by_capture then line.frame = nil else drop_ascii(line, CLASS.NO_END) end
    end
  end

  local function oldest_open()
    local mark = nil
    for _, line in ipairs(lines) do
      if not line.ended then
        local open = line.last_end
        if line.buf[1] then open = line.buf[1].b end
        if line.frame then open = line.frame[1].b end
        mark = mark and min(mark, open) or open
      end
    end
    return mark
  end

  local current = 1
  local live = #lines
  for _, line in ipairs(lines) do
    if rtu and line.input.width ~= 8 then
      local b, e = line.input.next()
      if b ~= nil then fault(b, e, CLASS.NOT_8_BITS) end
      return
    end
  end
  while live > 0 do
    local line = lines[current]
    local b, e, kind, value, flags = line.input.next(end_is_shown_at(line))
    completed = false
    if b == nil then
      end_of_input(line)
      line.ended = true
      live = live - 1
    elseif kind == SILENCE then
      close_part(line)
    elseif kind == DATA then
      if rtu then rtu_item(line, b, e, value, flags) else ascii_item(line, b, e, value, flags) end
      line.last_end = e
    elseif kind == BOUNDARY then
      local damaged = flags % 2 == 1
      if rtu then
        if #line.starts > 0 then
          if line.told then drop_told(line) end
          if not line.closed then close_part(line) end
          if not damaged then
            flush_all(line)
          elseif #line.starts > 0 then
            flush_before(line, #line.starts)
          end
        end
        clear(line)
        line.closed = false
      elseif line.frame ~= nil then
        if damaged then line.frame = nil else drop_ascii(line, CLASS.NO_END) end
      end
      line.last_end = e
    end

    if #lines == 2 then
      local other = 3 - current
      local broadcast = context.state == "idle" and current == 1
      if not lines[other].ended and (lines[current].ended or (completed and not broadcast)) then current = other end
    end
    local mark = oldest_open()
    if mark then sig.settle(mark) end
  end
end

local IN_FRAMES, IN_FIELDS, IN_ERRORS = { ROW_FRAMES }, { ROW_FIELDS }, { ROW_ERRORS }

local function field_class(id, name, format_name, digits, role)
  return { id = id, name = name, format = format_name, hex_digits = digits, role = role, rows = IN_FIELDS }
end

local function error_class(id, name) return { id = id, name = name, role = "error", rows = IN_ERRORS } end

decoder {
  name = "modbus",
  display = "Modbus",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of line with requests and answers, or of requests", type = "words", display = "Input" },
    { name = "answers", description = "bytes of second line, with answers alone", type = "words", optional = true,
      display = "Answers" },
  },
  options = {
    { name = "mode", description = "transmission mode", type = "string", default_value = "rtu",
      allowed_values = { { value = "rtu", display = "RTU" }, { value = "ascii", display = "ASCII" } }, display = "Mode" },
  },
  classes = {
    { id = CLASS.REQUEST, name = "", format = "text", role = "control", rows = IN_FRAMES },
    { id = CLASS.ANSWER, name = "", format = "text", role = "ok", rows = IN_FRAMES },
    { id = CLASS.EITHER, name = "", format = "text", role = "info", rows = IN_FRAMES },
    { id = CLASS.OTHER, name = "", format = "text", role = "info", rows = { ROW_FRAMES, ROW_OTHER } },
    field_class(CLASS.DEVICE, "Device", "decimal", nil, "address"),
    field_class(CLASS.FUNCTION, "Function", "hex", 2, "control"),
    field_class(CLASS.START, "Start address", "hex", 4, "address"),
    field_class(CLASS.COUNT, "Count", "decimal", nil, "info"),
    field_class(CLASS.COUNT_GROUPED, "Count", "text", nil, "info"),
    field_class(CLASS.BYTE_COUNT, "Byte count", "decimal", nil, "info"),
    field_class(CLASS.REGISTER, "Register", "hex", 4, "data"),
    field_class(CLASS.VALUE, "Value", "hex", 4, "data"),
    field_class(CLASS.COILS, "Coil states", "hex", 2, "data"),
    field_class(CLASS.DATA, "Data byte", "hex", 2, "data"),
    field_class(CLASS.EXCEPTION_CODE, "Exception code", "hex", 2, "error"),
    field_class(CLASS.CRC, "CRC", "hex", 4, "ok"),
    field_class(CLASS.LRC, "LRC", "hex", 2, "ok"),
    field_class(CLASS.SUB_FUNCTION, "Sub-function", "hex", 4, "control"),
    field_class(CLASS.AND_MASK, "AND mask", "hex", 4, "data"),
    field_class(CLASS.OR_MASK, "OR mask", "hex", 4, "data"),
    field_class(CLASS.ADDRESS, "Address", "hex", 4, "address"),
    error_class(CLASS.WRONG_CRC, "Wrong CRC"),
    error_class(CLASS.WRONG_LRC, "Wrong LRC"),
    error_class(CLASS.TOO_SHORT, "Frame too short"),
    error_class(CLASS.TOO_LONG, "Frame too long"),
    error_class(CLASS.PAUSE_INSIDE, "Pause inside frame"),
    { id = CLASS.EXCEPTION, name = "Exception", format = "text", role = "error", rows = IN_ERRORS },
    error_class(CLASS.DAMAGED, "Damaged byte"),
    error_class(CLASS.MISFIT, "Length or value does not fit function"),
    error_class(CLASS.NOT_HEX, "Character that is no hexadecimal digit"),
    error_class(CLASS.ODD_DIGITS, "Odd number of digits"),
    error_class(CLASS.NO_END, "Frame without end"),
    error_class(CLASS.PAUSE_ABOVE, "Pause above 1 s"),
    error_class(CLASS.NO_PAUSE, "Bytes without pause after frame"),
    error_class(CLASS.NOT_8_BITS, "RTU needs words of 8 bits"),
  },
  rows = {
    { id = ROW_FRAMES, name = "Frames" }, { id = ROW_FIELDS, name = "Fields" }, { id = ROW_ERRORS, name = "Errors" },
    { id = ROW_OTHER, name = "Other frames" },
  },
  told_late_rows = { ROW_ERRORS },
  late_samples = function(facts)
    local seconds = facts.options.mode == "rtu" and SECONDS_OF_LONGEST_RTU_FRAME or SECONDS_OF_LONGEST_ASCII_FRAME
    return floor(facts.sample_rate_millihertz / 1000 * seconds)
  end,
  decode = decode,
}
