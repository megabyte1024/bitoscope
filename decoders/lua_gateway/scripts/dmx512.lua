-- SPDX-License-Identifier: MIT

local ROW_PACKETS, ROW_SLOTS, ROW_ERRORS = 0, 1, 2

local CLASS = {
  PACKET = 0, START_CODE = 1,
  BREAK_SHORT = 2, MARK_SHORT = 3, FRAMING_SLOT = 4, FRAMING_START = 5, TOO_MANY = 6,
  SLOT_0 = 100,
}

local SLOTS = 512
local SHORTEST_BREAK_US, SHORTEST_MARK_US = 88, 8
local SECONDS_OF_SILENCE_THAT_ENDS_PACKET = 1
local SECONDS_OF_LONGEST_SLOT = 0.01
local START_CODE_NAMES = { [0x17] = "Text packet", [0xCC] = "RDM", [0xCF] = "System information packet" }

local floor, format, byte = math.floor, string.format, string.byte

local function text_value(s) return { byte(s, 1, -1) } end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function samples_that_end_packet(facts)
  return floor(facts.sample_rate_millihertz / 1000 * (SECONDS_OF_SILENCE_THAT_ENDS_PACKET + SECONDS_OF_LONGEST_SLOT))
end

local function decode(sig, emit)
  local rate = sig.facts.sample_rate_millihertz / 1000
  local shortest_break = sig.facts.sample_rate_millihertz * SHORTEST_BREAK_US / 1e9
  local shortest_mark = sig.facts.sample_rate_millihertz * SHORTEST_MARK_US / 1e9
  local silence = rate * SECONDS_OF_SILENCE_THAT_ENDS_PACKET
  local end_is_shown_after = samples_that_end_packet(sig.facts)
  local BOUNDARY, SILENCE = sig.BOUNDARY, sig.SILENCE
  local input = sig.inputs["in"]
  local packet = nil

  local function close(whole)
    local p = packet
    packet = nil
    if p.slots == nil then return end
    local text = format("%s slot%s%s, start code 0x%02X", grouped(p.slots), p.slots == 1 and "" or "s",
                        (whole or p.slots == SLOTS) and "" or " or more", p.code)
    local name = START_CODE_NAMES[p.code]
    if name then text = text .. " (" .. name .. ")" end
    emit(p.begin, p.last_end, ROW_PACKETS, CLASS.PACKET, text_value(text))
  end

  local function slot(b, e, value, damaged)
    local p = packet
    if p.slots == nil then
      local mark = b - floor((e - b) / 8) - p.break_end
      if mark < shortest_mark then emit(math.min(p.break_end, b), e, ROW_ERRORS, CLASS.MARK_SHORT) end
      p.slots, p.code = 0, value
      emit(b, e, ROW_SLOTS, CLASS.START_CODE, value)
      if damaged then emit(b, e, ROW_ERRORS, CLASS.FRAMING_START) end
    else
      p.slots = p.slots + 1
      if p.slots <= SLOTS then
        emit(b, e, ROW_SLOTS, CLASS.SLOT_0 + p.slots, value)
        if damaged then emit(b, e, ROW_ERRORS, CLASS.FRAMING_SLOT, p.slots) end
      elseif p.slots == SLOTS + 1 then
        emit(b, e, ROW_ERRORS, CLASS.TOO_MANY)
      end
    end
  end

  while true do
    local b, e, kind, value, flags = input.next(packet and packet.last_end + end_is_shown_after)
    if b == nil then break end
    if kind == SILENCE then
      local last_end = packet.last_end
      close(true)
      sig.settle(last_end)
    else
      local damaged = flags % 2 == 1
      if packet and b - packet.last_end > silence then close(true) end
      if kind == BOUNDARY then
        if not damaged then
          if packet then close(true) end
          if e - b < shortest_break then emit(b, e, ROW_ERRORS, CLASS.BREAK_SHORT) end
          packet = { begin = b, break_end = e, last_end = e }
        end
      elseif packet then
        slot(b, e, value % 256, damaged)
        packet.last_end = e
      end
      sig.settle(packet and packet.begin or b)
    end
  end
  if packet then close(sig.sample_count() - packet.last_end > silence) end
end

local IN_SLOTS, IN_ERRORS = { ROW_SLOTS }, { ROW_ERRORS }

local function classes()
  local all = {
    { id = CLASS.PACKET, name = "", format = "text", role = "control", rows = { ROW_PACKETS } },
    { id = CLASS.START_CODE, name = "Start code", format = "hex", hex_digits = 2, role = "control", rows = IN_SLOTS },
    { id = CLASS.BREAK_SHORT, name = "Break too short", role = "error", rows = IN_ERRORS },
    { id = CLASS.MARK_SHORT, name = "Mark after break too short", role = "error", rows = IN_ERRORS },
    { id = CLASS.FRAMING_SLOT, name = "Framing error in slot", format = "decimal", role = "error", rows = IN_ERRORS },
    { id = CLASS.FRAMING_START, name = "Framing error in start code", role = "error", rows = IN_ERRORS },
    { id = CLASS.TOO_MANY, name = "More than 512 slots", role = "error", rows = IN_ERRORS },
  }
  for n = 1, SLOTS do
    all[#all + 1] = { id = CLASS.SLOT_0 + n, name = "Slot " .. n, format = "decimal", role = "data", rows = IN_SLOTS }
  end
  return all
end

decoder {
  name = "dmx512",
  display = "DMX512",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = { { name = "in", description = "bytes of DMX512 line", type = "words", width = 8, display = "Input" } },
  classes = classes(),
  rows = { { id = ROW_PACKETS, name = "Packets" }, { id = ROW_SLOTS, name = "Slots" },
           { id = ROW_ERRORS, name = "Errors" } },
  late_samples = samples_that_end_packet,
  decode = decode,
}
