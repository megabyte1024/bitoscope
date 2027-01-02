-- SPDX-License-Identifier: MIT

local ROW_FRAMES, ROW_FIELDS, ROW_CHECKSUM, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  FRAME = 0, MASTER_REQUEST = 1, SLAVE_RESPONSE = 2, GO_TO_SLEEP = 3, WAKE_UP = 4, INCOMPLETE = 5,
  BREAK = 8, SYNC = 9, ID = 10, PARITY = 11, DATA = 12, DATA_OR_CHECKSUM = 13,
  CLASSIC = 16, ENHANCED = 17, CHECKSUM = 18,
  WRONG_SYNC = 24, WRONG_PARITY = 25, WRONG_CHECKSUM = 26, NO_ANSWER = 27, ONE_BYTE = 28, DAMAGED = 29, INCOMPLETE_HEADER = 30,
  OUTSIDE = 31,
}

local STAGE = { BREAK = 0, SYNC = 1, ANSWER = 2, LONE_BYTE = 3 }

local MASTER_REQUEST, SLAVE_RESPONSE = 0x3C, 0x3D
local SYNC_BYTE = 0x55
local MOST_DATA_BYTES = 8
local BITS_OF_LONGEST_ANSWER = 1.4 * 10 * (MOST_DATA_BYTES + 1)
local LOWEST_BIT_RATE = 1000
local LEAST_BITS_OF_BREAK = 10
local SECONDS_OF_LONGEST_WAIT = 1
local SECONDS_OF_SHORTEST_WAKE_UP, SECONDS_OF_LONGEST_WAKE_UP = 0.00025, 0.005

local floor, format, byte, max, min = math.floor, string.format, string.byte, math.max, math.min
local band, bxor, rshift = bit.band, bit.bxor, bit.rshift

local function samples_of(facts, seconds) return floor(facts.sample_rate_millihertz / 1000 * seconds) end

local function bytes_text(n) return n .. (n == 1 and " byte" or " bytes") end

local function protected(id)
  local function parity_over(...)
    local sum = 0
    for _, k in ipairs({ ... }) do sum = bxor(sum, band(rshift(id, k), 1)) end
    return sum
  end
  return id + 64 * parity_over(0, 1, 2, 4) + 128 * (1 - parity_over(1, 3, 4, 5))
end

local function with_carry(sum, value)
  sum = sum + value
  return sum > 255 and sum - 255 or sum
end

local function zeros_before_ones(value)
  for zeros = 0, 8 do
    if value == 256 - 2 ^ zeros then return zeros end
  end
  return nil
end

local function decode(sig, emit, out)
  local input = sig.inputs["in"]
  local facts = sig.facts
  local option = facts.options.checksum
  local put = out.frames
  local DATA, BOUNDARY, BEGIN, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.DAMAGED

  local longest_wait = samples_of(facts, SECONDS_OF_LONGEST_WAIT)
  local longest_pause = samples_of(facts, BITS_OF_LONGEST_ANSWER / LOWEST_BIT_RATE)
  local shortest_wake_up = samples_of(facts, SECONDS_OF_SHORTEST_WAKE_UP)
  local longest_wake_up = samples_of(facts, SECONDS_OF_LONGEST_WAKE_UP)

  local pause_limit = longest_pause
  local checksum_of_id = {}
  local frame = nil
  local seen_break = false
  local last_end = nil
  local now = 0

  local function text_value(s) return { byte(s, 1, -1) } end

  local function told_end(e)
    -- WHY: A result that ends before what the host was already told ends a capture that waits for it.
    return max(e, now - longest_wait)
  end

  local function fault(b, e, cls, value) emit(b, told_end(e), ROW_ERRORS, cls, value or 0) end
  local function fault_text(b, e, cls, text) fault(b, e, cls, text_value(text)) end

  local function show_frame(cls, text) emit(frame.b, frame.e, ROW_FRAMES, cls, text and text_value(text) or 0) end

  local function class_of_id()
    if frame.id == MASTER_REQUEST then return CLASS.MASTER_REQUEST end
    return frame.id == SLAVE_RESPONSE and CLASS.SLAVE_RESPONSE or CLASS.FRAME
  end

  local function show_summary(what)
    local cls = class_of_id()
    show_frame(cls, format(cls == CLASS.FRAME and "ID 0x%02X: %s" or "ID 0x%02X, %s", frame.id, what))
  end

  local function pass_end_on(broken)
    if put then
      local last = frame.bytes[#frame.bytes] or frame.id_byte
      put(last.b, told_end(last.e), BOUNDARY, 0, (broken or frame.wrong_parity) and DAMAGED or 0)
    end
  end

  local function wrong_checksum_text(given, classic, enhanced, kind)
    if kind == nil and classic ~= enhanced then
      return format("0x%02X, 0x%02X (classic) or 0x%02X (enhanced) expected", given, classic, enhanced)
    end
    return format("0x%02X, 0x%02X expected", given, kind == CLASS.ENHANCED and enhanced or classic)
  end

  local function check_checksum(last)
    local sum = 0
    for k = 1, #frame.bytes - 1 do sum = with_carry(sum, frame.bytes[k].value) end
    local classic, enhanced = 255 - sum, 255 - with_carry(sum, frame.id_byte.value)
    local diagnostic = class_of_id() ~= CLASS.FRAME
    local only = (diagnostic or option == "classic") and CLASS.CLASSIC or option == "enhanced" and CLASS.ENHANCED or nil
    local fits_classic = last.value == classic and only ~= CLASS.ENHANCED
    local fits_enhanced = last.value == enhanced and only ~= CLASS.CLASSIC
    local right = fits_classic or fits_enhanced
    local kind = CLASS.CHECKSUM
    if right and fits_classic ~= fits_enhanced then
      kind = fits_classic and CLASS.CLASSIC or CLASS.ENHANCED
      checksum_of_id[frame.id] = kind
    end
    emit(last.b, last.e, ROW_CHECKSUM, kind, last.value)
    if not right then
      fault_text(last.b, last.e, CLASS.WRONG_CHECKSUM,
                 wrong_checksum_text(last.value, classic, enhanced, only or checksum_of_id[frame.id]))
    end
    return right
  end

  local function is_go_to_sleep()
    if frame.id ~= MASTER_REQUEST or #frame.bytes ~= MOST_DATA_BYTES + 1 or frame.bytes[1].value ~= 0 then return false end
    for k = 2, MOST_DATA_BYTES do
      if frame.bytes[k].value ~= 0xFF then return false end
    end
    return true
  end

  local function finish_answer(next_begin)
    local count = #frame.bytes
    if count == 0 then
      show_summary("no answer")
      fault(frame.e, next_begin, CLASS.NO_ANSWER, frame.id)
      pass_end_on(false)
    elseif count == 1 then
      local only = frame.bytes[1]
      show_summary("answer of one byte")
      fault(only.b, only.e, CLASS.ONE_BYTE, only.value)
      pass_end_on(true)
    else
      local right = check_checksum(frame.bytes[count])
      if right and is_go_to_sleep() then
        show_frame(CLASS.GO_TO_SLEEP)
      else
        show_summary(bytes_text(count - 1))
      end
      pass_end_on(not right)
    end
  end

  local function silence_before(b) return b - (last_end or 0) end
  local function silent_before(b) return silence_before(b) > pause_limit end

  local function can_be_wake_up()
    if frame.stage == STAGE.BREAK then
      local length = frame.e - frame.b
      return length >= shortest_wake_up and length <= longest_wake_up
    end
    local only = frame.byte
    local zeros = zeros_before_ones(only.value)
    if zeros == nil or (only.damaged and only.value ~= 0) then return false end
    local half_bit = (only.e - only.b) / 16
    return (2 * zeros + 3) * half_bit >= shortest_wake_up and (2 * zeros + 1) * half_bit <= longest_wake_up
  end

  local function show_byte_outside(b, e, value, damaged)
    if not seen_break then return end
    if damaged then fault(b, e, CLASS.DAMAGED, value) end
    fault(b, e, CLASS.OUTSIDE, value)
  end

  local function finish(next_begin)
    if frame == nil then return end
    if frame.stage == STAGE.ANSWER then
      finish_answer(next_begin)
    elseif frame.stage ~= STAGE.SYNC and (frame.first or frame.silence > pause_limit) and silent_before(next_begin) and
      can_be_wake_up() then
      if frame.silence > pause_limit then show_frame(CLASS.WAKE_UP) end
    elseif frame.stage == STAGE.LONE_BYTE then
      local only = frame.byte
      show_byte_outside(only.b, only.e, only.value, only.damaged)
    else
      fault(frame.b, frame.e, CLASS.INCOMPLETE_HEADER)
    end
    frame = nil
  end

  local function finish_cut()
    if frame ~= nil and frame.stage == STAGE.ANSWER then
      local count = #frame.bytes
      local last = frame.bytes[count]
      if last then emit(last.b, last.e, ROW_FIELDS, CLASS.DATA_OR_CHECKSUM, last.value) end
      show_frame(CLASS.INCOMPLETE, format("ID 0x%02X", frame.id) .. (last and format(", %s seen", bytes_text(count)) or ""))
      pass_end_on(true)
    end
    frame = nil
  end

  local function sync_byte(b, e, value)
    frame.stage = STAGE.SYNC
    if value == SYNC_BYTE then
      emit(b, told_end(e), ROW_FIELDS, CLASS.SYNC)
    else
      fault(b, e, CLASS.WRONG_SYNC, value)
    end
  end

  local function id_byte(b, e, value)
    frame.stage = STAGE.ANSWER
    frame.id, frame.id_byte, frame.bytes = value % 64, { b = b, e = e, value = value }, {}
    local parity_begin = b + floor((e - b) * 6 / 8)
    emit(b, told_end(parity_begin), ROW_FIELDS, CLASS.ID, frame.id)
    emit(parity_begin, told_end(e), ROW_FIELDS, CLASS.PARITY, floor(value / 64))
    local right = protected(frame.id)
    frame.wrong_parity = value ~= right
    if frame.wrong_parity then fault_text(b, e, CLASS.WRONG_PARITY, format("0x%02X, 0x%02X expected", value, right)) end
    if put then put(b, told_end(e), BEGIN, frame.id, 0) end
  end

  local function answer_byte(b, e, value, damaged)
    local data = frame.bytes[#frame.bytes]
    if data then
      emit(data.b, told_end(data.e), ROW_FIELDS, CLASS.DATA, data.value)
      if put then put(data.b, told_end(data.e), DATA, data.value, data.damaged and DAMAGED or 0) end
    end
    frame.bytes[#frame.bytes + 1] = { b = b, e = e, value = value, damaged = damaged }
    if #frame.bytes == MOST_DATA_BYTES + 1 then finish(e) end
  end

  local function word(b, e, value, damaged)
    pause_limit = min((e - b) / 8 * BITS_OF_LONGEST_ANSWER, longest_pause)
    local after_silence = silent_before(b)
    if frame and (after_silence or frame.stage == STAGE.LONE_BYTE) then finish(b) end
    if frame == nil then
      if after_silence then
        local one_bit = (e - b) / 8
        frame = { stage = STAGE.LONE_BYTE, silence = silence_before(b), byte = { b = b, e = e, value = value, damaged = damaged },
                  b = max(0, b - floor(one_bit)), e = b + max(1, floor(one_bit * (zeros_before_ones(value) or 0))) }
      else
        show_byte_outside(b, e, value, damaged)
      end
      return
    end
    frame.e = e
    if damaged then fault(b, e, CLASS.DAMAGED, value) end
    if frame.stage == STAGE.BREAK then
      sync_byte(b, e, value)
    elseif frame.stage == STAGE.SYNC then
      id_byte(b, e, value)
    else
      answer_byte(b, e, value, damaged)
    end
  end

  local function boundary(b, e, cut)
    if cut then
      if silent_before(b) then finish(b) end
      finish_cut()
      return
    end
    pause_limit = min(pause_limit, (e - b) / LEAST_BITS_OF_BREAK * BITS_OF_LONGEST_ANSWER)
    finish(b)
    frame = { stage = STAGE.BREAK, silence = silence_before(b), first = last_end == nil, b = b, e = e }
    seen_break = true
    emit(b, told_end(e), ROW_FIELDS, CLASS.BREAK)
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    now = e
    local damaged = band(flags, DAMAGED) ~= 0
    if kind == DATA then
      word(b, e, value, damaged)
    elseif kind == BOUNDARY then
      boundary(b, e, damaged)
    end
    last_end = e
    sig.settle(frame and min(frame.b, b) or b)
  end

  now = 0
  if not facts.total_is_bound and silent_before(facts.total_samples) then
    finish(facts.total_samples)
  else
    finish_cut()
  end
end

local IN_FRAMES, IN_FIELDS, IN_CHECKSUM, IN_ERRORS = { ROW_FRAMES }, { ROW_FIELDS }, { ROW_CHECKSUM }, { ROW_ERRORS }

decoder {
  name = "lin",
  display = "LIN",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes and breaks of LIN bus", type = "words", width = 8, display = "Input" },
  },
  options = {
    { name = "checksum", description = "checksum of frames other than diagnostic ones; auto: one that fits", type = "string",
      default_value = "auto", allowed_values = { { value = "auto", display = "Automatic" }, "classic", "enhanced" },
      display = "Checksum" },
  },
  outputs = {
    { name = "frames", description = "ID and data bytes of each frame", type = "packets", width = 8, carries = "lin",
      display = "Frames" },
  },
  classes = {
    { id = CLASS.FRAME, name = "", format = "text", role = "data", rows = IN_FRAMES },
    { id = CLASS.MASTER_REQUEST, name = "Master request", format = "text", role = "data", rows = IN_FRAMES },
    { id = CLASS.SLAVE_RESPONSE, name = "Slave response", format = "text", role = "data", rows = IN_FRAMES },
    { id = CLASS.GO_TO_SLEEP, name = "Go to sleep", role = "control", rows = IN_FRAMES },
    { id = CLASS.WAKE_UP, name = "Wake-up", role = "control", rows = IN_FRAMES },
    { id = CLASS.INCOMPLETE, name = "Incomplete", format = "text", role = "info", rows = IN_FRAMES },
    { id = CLASS.BREAK, name = "Break", role = "start", rows = IN_FIELDS },
    { id = CLASS.SYNC, name = "Sync", role = "control", rows = IN_FIELDS },
    { id = CLASS.ID, name = "ID", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.PARITY, name = "Parity", format = "hex", hex_digits = 1, role = "info", rows = IN_FIELDS },
    { id = CLASS.DATA, name = "Data byte", format = "hex", hex_digits = 2, role = "data", rows = IN_FIELDS },
    { id = CLASS.DATA_OR_CHECKSUM, name = "Data byte or checksum", format = "hex", hex_digits = 2, role = "info", rows = IN_FIELDS },
    { id = CLASS.CLASSIC, name = "Classic checksum", format = "hex", hex_digits = 2, role = "ok", rows = IN_CHECKSUM },
    { id = CLASS.ENHANCED, name = "Enhanced checksum", format = "hex", hex_digits = 2, role = "ok", rows = IN_CHECKSUM },
    { id = CLASS.CHECKSUM, name = "Checksum", format = "hex", hex_digits = 2, role = "info", rows = IN_CHECKSUM },
    { id = CLASS.WRONG_SYNC, name = "Wrong sync byte", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_PARITY, name = "Wrong parity of ID", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_CHECKSUM, name = "Wrong checksum", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_ANSWER, name = "No answer to ID", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.ONE_BYTE, name = "Answer of one byte", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.DAMAGED, name = "Damaged byte", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.INCOMPLETE_HEADER, name = "Incomplete header", role = "error", rows = IN_ERRORS },
    { id = CLASS.OUTSIDE, name = "Byte outside frame", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
  },
  rows = {
    { id = ROW_FRAMES, name = "Frames" }, { id = ROW_FIELDS, name = "Fields" }, { id = ROW_CHECKSUM, name = "Checksum" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  told_late_rows = { ROW_FRAMES, ROW_CHECKSUM },
  late_samples = function(facts) return samples_of(facts, SECONDS_OF_LONGEST_WAIT) end,
  decode = decode,
}
