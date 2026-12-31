-- SPDX-License-Identifier: MIT

local ROW_FRAMES, ROW_MESSAGES, ROW_ERRORS = 0, 1, 2

local CLASS = {
  SINGLE = 0, FIRST = 1, CONSECUTIVE = 2, FLOW_CONTROL = 3,
  MESSAGE = 8,
  UNFINISHED = 16, WRONG_NUMBER = 17, NO_FIRST = 18, WRONG_LENGTH = 19, OVERFLOW = 20, DAMAGED = 21, NOT_ISOTP = 22,
}

local U29, U30, U31, U32, U40 = 2 ^ 29, 2 ^ 30, 2 ^ 31, 2 ^ 32, 2 ^ 40
local MOST_BYTES_SHOWN = 32
local CLASSIC_BYTES = 8
local MOST_ID = 0x1FFFFFFF
local SECONDS_OF_LONGEST_FRAME = 0.02
local SECONDS_BETWEEN_FRAMES = 1
local MOST_WAITS = 10

local floor, format, byte, concat, max = math.floor, string.format, string.byte, table.concat, math.max

local function text_value(s) return { byte(s, 1, -1) } end

local function id_text(header)
  local id = header % U29
  return format(floor(header / U31) % 2 == 1 and "0x%08X" or "0x%03X", id)
end

local function gap_text(code)
  if code <= 0x7F then return code .. " ms" end
  if code >= 0xF1 and code <= 0xF9 then return (code - 0xF0) * 100 .. " us" end
  return "127 ms"
end

local function flow_text(state, block, gap)
  if state == 0 then
    local stop = block == 0 and "no more stops" or format("stop after %d frame%s", block, block == 1 and "" or "s")
    return format("Continue, %s, gap %s", stop, gap_text(gap))
  end
  return state == 1 and "Wait" or "Overflow"
end

local function decode(sig, emit, out)
  local input = sig.inputs["in"]
  local put = out.messages
  local options = sig.facts.options
  local address_bytes = options.addressing == "extended" and 1 or 0
  local samples_between_frames = SECONDS_BETWEEN_FRAMES * sig.facts.sample_rate_millihertz / 1000
  local DATA, BOUNDARY, BEGIN, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.DAMAGED

  local frame_begin, frame_end, header = nil, 0, 0
  local bytes, begins, ends = {}, {}, {}
  local open = {}
  local waiting = {}
  local told = {}
  local last_put = 0
  local last_begin = nil

  local function show(cls, value) emit(frame_begin, frame_end, ROW_FRAMES, cls, value) end
  local function fault(cls, value) emit(frame_begin, frame_end, ROW_ERRORS, cls, value or 0) end

  local function put_item(b, e, kind, value, flags)
    if e <= frame_begin then b, e = frame_begin, frame_end end
    b = max(b, last_put)
    last_put = b
    put(b, max(e, b + 1), kind, value, flags)
  end
  local function pass_on()
    while waiting[1] ~= nil do
      local m = waiting[1]
      if m.passed == 0 then
        put_item(m.begin, m.header_end, BEGIN, m.header, 0)
        m.passed = 1
      end
      while m.passed <= #m.bytes do
        put_item(m.begins[m.passed], m.ends[m.passed], DATA, m.bytes[m.passed], 0)
        m.passed = m.passed + 1
      end
      if not m.closed then return end
      put_item(frame_begin, frame_end, BOUNDARY, 0, m.whole and 0 or DAMAGED)
      table.remove(waiting, 1)
    end
  end

  local function wait_for_receiver(m)
    m.waits, m.asked_at, m.patience, m.left_in_block = true, frame_end, MOST_WAITS, nil
  end
  local function begin_message(key, length)
    local id = header % U29 + floor(header / U31) % 2 * U31
    if address_bytes > 0 then id = id + bytes[1] * U32 + U40 end
    local m = { header = id, begin = frame_begin, header_end = begins[1], length = length, bytes = {}, begins = {},
                ends = {}, number = 1, passed = 0, latest = frame_end }
    wait_for_receiver(m)
    open[key] = m
    told[key] = nil
    if put ~= nil then waiting[#waiting + 1] = m end
    return m
  end
  local function take(m, first)
    for i = first, #bytes do
      if #m.bytes == m.length then break end
      local n = #m.bytes + 1
      m.bytes[n], m.begins[n], m.ends[n] = bytes[i], begins[i], ends[i]
    end
    m.latest = frame_end
  end
  local function close(key, m, whole)
    m.closed, m.whole = true, whole
    open[key] = nil
    if not whole then
      fault(CLASS.UNFINISHED, text_value(format("%d of %.0f bytes", #m.bytes, m.length)))
      return
    end
    local shown = {}
    for i = 1, math.min(#m.bytes, MOST_BYTES_SHOWN) do shown[i] = format("%02X", m.bytes[i]) end
    local size = #m.bytes == 1 and "1 byte" or #m.bytes .. " bytes"
    local text = format("%s, %s: %s%s", id_text(m.header), size, concat(shown, " "),
                        #m.bytes > MOST_BYTES_SHOWN and " ..." or "")
    emit(frame_begin, frame_end, ROW_MESSAGES, CLASS.MESSAGE, text_value(text))
  end
  local function give_up(key)
    if open[key] ~= nil then close(key, open[key], false) end
  end
  local function drop_silent(longest)
    local silent = {}
    for key, m in pairs(open) do
      if frame_begin - m.latest > longest then silent[#silent + 1] = key end
    end
    table.sort(silent)
    for _, key in ipairs(silent) do give_up(key) end
  end

  local function single(key, pci)
    local length, first = pci % 16, 2 + address_bytes
    if length == 0 and #bytes > CLASSIC_BYTES then
      length, first = bytes[first], first + 1
    end
    if length == 0 or first + length - 1 > #bytes then
      fault(CLASS.WRONG_LENGTH, #bytes - first + 1 + length * U32)
      return
    end
    give_up(key)
    show(CLASS.SINGLE, length)
    local m = begin_message(key, length)
    take(m, first)
    close(key, m, true)
  end

  local function first_of_many(key, pci)
    local at = 2 + address_bytes
    if #bytes < CLASSIC_BYTES then
      fault(CLASS.WRONG_LENGTH, #bytes + CLASSIC_BYTES * U32)
      return
    end
    local length, first = pci % 16 * 256 + bytes[at], at + 1
    if length == 0 then
      length, first = 0, at + 5
      for i = at + 1, at + 4 do length = length * 256 + bytes[i] end
    end
    if length <= #bytes - first + 1 then
      fault(CLASS.WRONG_LENGTH, #bytes - first + 1 + length * U32)
      return
    end
    give_up(key)
    show(CLASS.FIRST, length)
    take(begin_message(key, length), first)
  end

  local function consecutive(key, pci)
    local number, m = pci % 16, open[key]
    show(CLASS.CONSECUTIVE, number)
    if m == nil then
      if not told[key] then fault(CLASS.NO_FIRST) end
      told[key] = true
      return
    end
    if number ~= m.number then
      fault(CLASS.WRONG_NUMBER, m.number)
      close(key, m, false)
      told[key] = true
      return
    end
    m.number = (number + 1) % 16
    if m.left_in_block ~= nil then
      m.left_in_block = m.left_in_block - 1
      if m.left_in_block == 0 then wait_for_receiver(m) end
    end
    take(m, 2 + address_bytes)
    if #m.bytes == m.length then close(key, m, true) end
  end

  local function flow_control(pci)
    local at = 2 + address_bytes
    if pci % 16 > 2 or #bytes < at + 1 then
      fault(CLASS.NOT_ISOTP, header % U29)
      return
    end
    show(CLASS.FLOW_CONTROL, text_value(flow_text(pci % 16, bytes[at], bytes[at + 1])))
    if pci % 16 == 2 then fault(CLASS.OVERFLOW) end
    local meant = nil
    for _, m in pairs(open) do
      if m.waits and (meant == nil or m.asked_at > meant.asked_at) then meant = m end
    end
    if meant == nil then return end
    if pci % 16 == 0 then
      meant.waits = false
      meant.left_in_block = bytes[at] > 0 and bytes[at] or nil
      meant.latest = frame_end
    elseif pci % 16 == 1 and meant.patience > 0 then
      meant.patience = meant.patience - 1
      meant.latest = frame_end
    end
  end

  local function frame()
    local pci = bytes[1 + address_bytes]
    if pci == nil or floor(header / U30) % 2 == 1 then
      fault(CLASS.NOT_ISOTP, header % U29)
      return
    end
    local key = header % U29 + floor(header / U31) % 2 * U31
    if address_bytes > 0 then key = key + bytes[1] * U32 end
    local kind = floor(pci / 16)
    if kind == 0 then
      single(key, pci)
    elseif kind == 1 then
      first_of_many(key, pci)
    elseif kind == 2 then
      consecutive(key, pci)
    elseif kind == 3 then
      flow_control(pci)
    else
      fault(CLASS.NOT_ISOTP, header % U29)
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      frame_begin, header = b, value
      bytes, begins, ends = {}, {}, {}
      begins[1] = e
    elseif kind == DATA then
      local n = #bytes + 1
      bytes[n], begins[n], ends[n] = value, b, e
    elseif kind == BOUNDARY and frame_begin ~= nil then
      frame_end = e
      local id = header % U29
      drop_silent(samples_between_frames)
      if id >= options.first_id and id <= options.last_id then
        if flags % (2 * DAMAGED) >= DAMAGED then
          fault(CLASS.DAMAGED)
        else
          frame()
        end
      end
      if put ~= nil then pass_on() end
      last_begin, frame_begin = b, nil
    end
    sig.settle(frame_begin or b)
  end
  if last_begin ~= nil then
    frame_begin = last_begin
    drop_silent(-math.huge)
    if put ~= nil then pass_on() end
  end
end

local IN_FRAMES, IN_MESSAGES, IN_ERRORS = { ROW_FRAMES }, { ROW_MESSAGES }, { ROW_ERRORS }

decoder {
  name = "isotp",
  display = "ISO-TP",
  version = "0.6.0",
  protocols = { "can" },
  inputs = {
    { name = "in", description = "CAN frames", type = "packets", width = 8, display = "Input" },
  },
  options = {
    { name = "first_id", description = "lowest CAN ID that is read", type = "integer", default_value = 0, min = 0,
      max = MOST_ID, display = "First ID" },
    { name = "last_id", description = "highest CAN ID that is read", type = "integer", default_value = MOST_ID, min = 0,
      max = MOST_ID, display = "Last ID" },
    { name = "addressing", description = "extended: first byte of each frame is address", type = "string",
      default_value = "normal", allowed_values = { "normal", "extended" }, display = "Addressing" },
  },
  outputs = {
    { name = "messages", description = "ID and bytes of each message", type = "packets", width = 8, carries = "isotp",
      display = "Messages" },
  },
  classes = {
    { id = CLASS.SINGLE, name = "Single frame", format = "decimal", role = "data", rows = IN_FRAMES },
    { id = CLASS.FIRST, name = "First frame", format = "decimal", role = "start", rows = IN_FRAMES },
    { id = CLASS.CONSECUTIVE, name = "Consecutive frame", format = "decimal", role = "data", rows = IN_FRAMES },
    { id = CLASS.FLOW_CONTROL, name = "Flow control", format = "text", role = "control", rows = IN_FRAMES },
    { id = CLASS.MESSAGE, name = "Message", format = "text", role = "data", rows = IN_MESSAGES },
    { id = CLASS.UNFINISHED, name = "Message not finished", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_NUMBER, name = "Expected consecutive frame", format = "decimal", role = "error",
      rows = IN_ERRORS },
    { id = CLASS.NO_FIRST, name = "No first frame seen", role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_LENGTH, name = "Wrong length", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
    { id = CLASS.OVERFLOW, name = "Receiver has no room", role = "error", rows = IN_ERRORS },
    { id = CLASS.DAMAGED, name = "Damaged frame", role = "error", rows = IN_ERRORS },
    { id = CLASS.NOT_ISOTP, name = "Not ISO-TP frame of ID", format = "hex", hex_digits = 3, role = "info",
      rows = IN_ERRORS },
  },
  rows = {
    { id = ROW_FRAMES, name = "Frames" }, { id = ROW_MESSAGES, name = "Messages" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  check = function(facts)
    if facts.options.first_id > facts.options.last_id then return "First ID is above Last ID" end
  end,
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_FRAME) end,
  decode = decode,
}
