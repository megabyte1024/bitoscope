-- SPDX-License-Identifier: MIT

local ROW_OPERATIONS, ROW_FIELDS, ROW_CHIP, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  PROGRAMMING_ENABLE = 0, CHIP_ERASE = 1, READY = 2, BUSY = 3, EXTENDED_ADDRESS = 4,
  PROGRAM_DATA_RUN = 5, READ_PROGRAM_RUN = 6, EEPROM_PAGE_RUN = 7, READ_EEPROM_RUN = 8,
  READ_LOCK = 9, READ_FUSE = 10, READ_HIGH_FUSE = 11, READ_EXTENDED_FUSE = 12, READ_CALIBRATION = 13,
  READ_SIGNATURE = 14, WRITE_PAGE = 18, WRITE_EEPROM = 20, WRITE_EEPROM_PAGE = 21,
  WRITE_LOCK = 22, WRITE_FUSE = 23, WRITE_HIGH_FUSE = 24, WRITE_EXTENDED_FUSE = 25,
  OPCODE = 32, WORD_ADDRESS = 33, EEPROM_ADDRESS = 35, SIGNATURE_ADDRESS = 36, EXTENDED_BYTE = 37,
  PROGRAM_SENT = 38, PROGRAM_READ = 39, EEPROM_SENT = 40, EEPROM_READ = 41, DATA = 42, ANSWER = 43, ECHO = 44,
  SIGNATURE = 64,
  NOT_CONFIRMED = 96, WRONG_ECHO = 97, UNKNOWN = 98, CUT = 99,
}

local CHIPS = {
  { 0x1E950F, "ATmega328P" }, { 0x1E9108, "ATtiny25" }, { 0x1E9206, "ATtiny45" }, { 0x1E930B, "ATtiny85" },
  { 0x1E9608, "ATmega640" }, { 0x1E9703, "ATmega1280" }, { 0x1E9704, "ATmega1281" },
  { 0x1E9801, "ATmega2560" }, { 0x1E9802, "ATmega2561" },
}

local SECONDS_OF_PAUSE = 0.1
local ECHO_BYTE = 0x53
local INSTRUCTIONS_THAT_PROVE_STEP = 3
local LARGEST_SHORT_WORD_ADDRESS = 0xFFFF

local band = bit.band
local floor, format, min = math.floor, string.format, math.min

local function text_value(text) return { string.byte(text, 1, -1) } end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function address_text(address)
  return format(address > LARGEST_SHORT_WORD_ADDRESS and "0x%06X" or "0x%04X", address)
end

local PROGRAMMING_ENABLE = { op = CLASS.PROGRAMMING_ENABLE, enable = true }
local AC_EXACT = {
  [0xA0] = { op = CLASS.WRITE_FUSE, sent = CLASS.DATA, byte_value = true },
  [0xA8] = { op = CLASS.WRITE_HIGH_FUSE, sent = CLASS.DATA, byte_value = true },
  [0xA4] = { op = CLASS.WRITE_EXTENDED_FUSE, sent = CLASS.DATA, byte_value = true },
}
local CHIP_ERASE = { op = CLASS.CHIP_ERASE }
local WRITE_LOCK = { op = CLASS.WRITE_LOCK, sent = CLASS.DATA, byte_value = true }
local WRITE_LOCK_IN_SECOND_BYTE = { op = CLASS.WRITE_LOCK, second_byte_value = true }

local function read_byte(op) return { op = op, read = CLASS.ANSWER, byte_value = true } end
local READ_LOCK, READ_HIGH_FUSE = read_byte(CLASS.READ_LOCK), read_byte(CLASS.READ_HIGH_FUSE)
local READ_FUSE, READ_EXTENDED_FUSE = read_byte(CLASS.READ_FUSE), read_byte(CLASS.READ_EXTENDED_FUSE)

local function load_program(high)
  return { op = CLASS.PROGRAM_DATA_RUN, address = "word", sent = CLASS.PROGRAM_SENT, run = true, high = high }
end

local function read_program(high)
  return { op = CLASS.READ_PROGRAM_RUN, address = "extended word", read = CLASS.PROGRAM_READ, run = true, high = high }
end

local BY_OPCODE = {
  [0xF0] = { poll = true, read = CLASS.ANSWER, second_bytes = { [0] = true } },
  [0x4D] = { op = CLASS.EXTENDED_ADDRESS, extended = true, second_bytes = { [0] = true } },
  [0x40] = load_program(0),
  [0x48] = load_program(1),
  [0x20] = read_program(0),
  [0x28] = read_program(1),
  [0xC1] = { op = CLASS.EEPROM_PAGE_RUN, address = "page", sent = CLASS.EEPROM_SENT, run = true,
             second_bytes = { [0] = true } },
  [0xA0] = { op = CLASS.READ_EEPROM_RUN, address = "eeprom", read = CLASS.EEPROM_READ, run = true },
  [0xC0] = { op = CLASS.WRITE_EEPROM, address = "eeprom", sent = CLASS.EEPROM_SENT },
  [0xC2] = { op = CLASS.WRITE_EEPROM_PAGE, address = "eeprom" },
  [0x4C] = { op = CLASS.WRITE_PAGE, address = "extended word" },
  [0x30] = { signature = true, read = CLASS.ANSWER, second_bytes = { [0] = true } },
  [0x38] = { op = CLASS.READ_CALIBRATION, read = CLASS.ANSWER, byte_value = true, second_bytes = { [0] = true } },
  [0x50] = { pick = function(second) return band(second, 8) ~= 0 and READ_EXTENDED_FUSE or READ_FUSE end,
             second_bytes = { [0] = true, [8] = true } },
  [0x58] = { pick = function(second) return band(second, 8) ~= 0 and READ_HIGH_FUSE or READ_LOCK end,
             second_bytes = { [0] = true, [8] = true } },
}

local function identify(opcode, second)
  if opcode == 0xAC then
    if second == ECHO_BYTE then return PROGRAMMING_ENABLE, true end
    if band(second, 0xE0) == 0x80 then return CHIP_ERASE, second == 0x80 end
    if band(second, 0xE0) == 0xE0 then
      if second == 0xE0 then return WRITE_LOCK, true end
      return WRITE_LOCK_IN_SECOND_BYTE, false
    end
    local found = AC_EXACT[second]
    return found, found ~= nil
  end
  local found = BY_OPCODE[opcode]
  if found == nil then return nil, false end
  local exact = found.second_bytes == nil or found.second_bytes[second] == true
  if found.address == "eeprom" then exact = second < 0x10 end
  if found.pick then found = found.pick(second) end
  return found, exact
end

local function decode(sig, emit)
  local mosi, miso = sig.inputs.mosi, sig.inputs.miso
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED
  local pause = floor(sig.facts.sample_rate_millihertz / 1000 * SECONDS_OF_PAUSE)

  local in_step, extended, last_end = false, 0, 0
  local pending, window, signature, run = {}, {}, {}, nil

  local function close_run()
    if not run then return end
    local text = format("%s %s at %s%s", grouped(run.count), run.count == 1 and "byte" or "bytes",
                        run.program and "word " or "", address_text(run.address))
    emit(run.b, run.e, ROW_OPERATIONS, run.op, text_value(text))
    run = nil
  end

  local function forget()
    close_run()
    pending, window, signature = {}, {}, {}
  end

  local function field(byte, class, value, last)
    emit(byte.b, (last or byte).e, ROW_FIELDS, class, value)
  end

  local function word_address_class(class, address)
    return address > LARGEST_SHORT_WORD_ADDRESS and class + 1 or class
  end

  local function address_of(q, spec)
    if spec.address == "page" then return q[3].m end
    local address = q[2].m * 256 + q[3].m
    if spec.address == "extended word" then address = extended * 65536 + address end
    return address
  end

  local function show_address(q, spec)
    local address = address_of(q, spec)
    if spec.address == "page" then
      field(q[3], CLASS.EEPROM_ADDRESS, address)
    elseif spec.address == "eeprom" then
      field(q[2], CLASS.EEPROM_ADDRESS, address, q[3])
    else
      field(q[2], word_address_class(CLASS.WORD_ADDRESS, address), address, q[3])
    end
  end

  local function show_byte(q, count)
    if count == 1 then return field(q[1], CLASS.OPCODE, q[1].m) end
    if count == 2 then return end
    local spec = identify(q[1].m, q[2].m)
    if not spec then return end
    if count == 3 then
      if spec.enable then field(q[3], CLASS.ECHO, q[3].r) end
      if spec.address then show_address(q, spec) end
      if spec.extended then field(q[3], CLASS.EXTENDED_BYTE, q[3].m) end
      if spec.signature then field(q[3], CLASS.SIGNATURE_ADDRESS, q[3].m % 4) end
    else
      if spec.sent then field(q[4], spec.sent, q[4].m) end
      if spec.read then field(q[4], spec.read, q[4].r) end
    end
  end

  local function add_to_run(q, spec, address)
    local program = spec.high ~= nil
    local index = program and address * 2 + spec.high or address
    if run and (run.op ~= spec.op or run.next ~= index) then close_run() end
    run = run or { op = spec.op, program = program, address = address, count = 0, b = q[1].b }
    run.count, run.next, run.e = run.count + 1, index + 1, q[4].e
  end

  local function show_operation(q, spec, address)
    local value = 0
    if spec.byte_value then
      value = spec.sent and q[4].m or q[4].r
    elseif spec.second_byte_value then
      value = q[2].m
    elseif spec.extended then
      value = extended
    end
    local op = spec.op
    if spec.poll then
      op = band(q[4].r, 1) ~= 0 and CLASS.BUSY or CLASS.READY
    elseif spec.signature then
      op, value = CLASS.READ_SIGNATURE + q[3].m % 4, q[4].r
    elseif op == CLASS.WRITE_PAGE then
      op, value = word_address_class(op, address), address
    elseif op == CLASS.WRITE_EEPROM_PAGE then
      value = address
    elseif op == CLASS.WRITE_EEPROM then
      value = text_value(format("0x%02X at %s", q[4].m, address_text(address)))
    end
    emit(q[1].b, q[4].e, ROW_OPERATIONS, op, value)
  end

  local function collect_signature(q, spec)
    local index = spec.signature and q[3].m % 4
    if not index or index > 2 then
      signature = {}
      return
    end
    signature[index] = { value = q[4].r, b = q[1].b }
    local first, second, third = signature[0], signature[1], signature[2]
    if not (first and second and third) then return end
    local value = first.value * 65536 + second.value * 256 + third.value
    local class = CLASS.SIGNATURE
    for i, chip in ipairs(CHIPS) do
      if chip[1] == value then class = CLASS.SIGNATURE + i end
    end
    emit(min(first.b, second.b, third.b), q[4].e, ROW_CHIP, class, value)
    signature = {}
  end

  local function errors(q, cls, value) emit(q[1].b, q[4].e, ROW_ERRORS, cls, value or 0) end

  local function instruction(q)
    local spec = identify(q[1].m, q[2].m)
    local echoed = q[2].r == q[1].m and q[3].r == q[2].m
    if spec and spec.enable then
      close_run()
      signature = {}
      emit(q[1].b, q[4].e, ROW_OPERATIONS, spec.op, 0)
      in_step = q[3].r == ECHO_BYTE
      if not in_step then errors(q, CLASS.NOT_CONFIRMED, q[3].r) end
      return
    end
    if spec == nil then
      close_run()
      signature = {}
      if not echoed then errors(q, CLASS.WRONG_ECHO) end
      errors(q, CLASS.UNKNOWN, ((q[1].m * 256 + q[2].m) * 256 + q[3].m) * 256 + q[4].m)
      in_step = echoed
      return
    end

    local address = spec.address and address_of(q, spec)
    if spec.extended then extended = q[3].m end

    if spec.run then
      add_to_run(q, spec, address)
    else
      close_run()
      show_operation(q, spec, address)
    end
    collect_signature(q, spec)
    if not echoed then errors(q, CLASS.WRONG_ECHO) end
  end

  local function last_four(list)
    return { list[#list - 3], list[#list - 2], list[#list - 1], list[#list] }
  end

  local function proves_step(q)
    local _, exact = identify(q[1].m, q[2].m)
    return exact and q[2].r == q[1].m and q[3].r == q[2].m
  end

  local function whole_instruction(q)
    for count = 1, 4 do show_byte(q, count) end
    instruction(q)
  end

  local function hunt(byte)
    window[#window + 1] = byte
    while #window > 4 * INSTRUCTIONS_THAT_PROVE_STEP or window[1].e + pause < byte.e do table.remove(window, 1) end
    if #window < 4 then return end
    local q = last_four(window)
    if q[1].m == 0xAC and q[2].m == ECHO_BYTE then
      window = {}
      return whole_instruction(q)
    end
    if #window < 4 * INSTRUCTIONS_THAT_PROVE_STEP then return end
    local chain = {}
    for i = 1, #window, 4 do
      local four = { window[i], window[i + 1], window[i + 2], window[i + 3] }
      if not proves_step(four) then return end
      chain[#chain + 1] = four
    end
    window, in_step = {}, true
    for _, four in ipairs(chain) do whole_instruction(four) end
  end

  local function data(byte)
    if not in_step then return hunt(byte) end
    pending[#pending + 1] = byte
    show_byte(pending, #pending)
    if #pending < 4 then return end
    local q = pending
    pending = {}
    instruction(q)
  end

  local function answer_of(b, e)
    while true do
      -- WHY: an ask of miso past e counts open run as told before it is shown, when a release ends it.
      local hb, _, kind, value = miso.next(e)
      if hb == nil or kind == SILENCE then return nil end
      if hb == b and kind == DATA then return value end
    end
  end

  local function boundary(e, flags)
    local total, final = sig.sample_count()
    local capture_ended = band(flags, DAMAGED) ~= 0 and final and e >= total
    close_run()
    if in_step and #pending > 0 and not capture_ended then
      emit(pending[1].b, e, ROW_ERRORS, CLASS.CUT, pending[1].m)
    end
    forget()
    in_step, extended = false, 0
  end

  local function silent_until()
    local until_sample
    if run then until_sample = run.e + pause end
    if next(signature) or #window > 0 then until_sample = min(until_sample or last_end + pause, last_end + pause) end
    return until_sample
  end

  local function oldest_open()
    local mark = last_end
    if run then mark = min(mark, run.b) end
    if pending[1] then mark = min(mark, pending[1].b) end
    if window[1] then mark = min(mark, window[1].b) end
    for _, part in pairs(signature) do mark = min(mark, part.b) end
    return mark
  end

  while true do
    local b, e, kind, value, flags = mosi.next(silent_until())
    if b == nil then break end
    if kind == SILENCE then
      close_run()
      window, signature = {}, {}
    else
      local answer = answer_of(b, e)
      last_end = e
      if kind == DATA and answer then
        data({ b = b, e = e, m = value, r = answer })
      elseif kind == BOUNDARY then
        boundary(e, flags)
      end
    end
    sig.settle(oldest_open())
  end
  close_run()
end

local classes = {}
local function class(row, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end
local function operation(id, name, format_name, role, digits) class(ROW_OPERATIONS, id, name, format_name, role, digits) end
local function field_class(id, name, role, digits) class(ROW_FIELDS, id, name, "hex", role, digits or 2) end

operation(CLASS.PROGRAMMING_ENABLE, "Programming enable", nil, "start")
operation(CLASS.CHIP_ERASE, "Chip erase", nil, "control")
operation(CLASS.READY, "RDY/BSY: ready", nil, "ok")
operation(CLASS.BUSY, "RDY/BSY: busy", nil, "info")
operation(CLASS.EXTENDED_ADDRESS, "Load extended address byte", "hex", "address", 2)
operation(CLASS.PROGRAM_DATA_RUN, "Program data", "text", "data")
operation(CLASS.READ_PROGRAM_RUN, "Read program memory", "text", "data")
operation(CLASS.EEPROM_PAGE_RUN, "Load EEPROM page", "text", "data")
operation(CLASS.READ_EEPROM_RUN, "Read EEPROM", "text", "data")
operation(CLASS.READ_LOCK, "Read lock bits", "hex", "data", 2)
operation(CLASS.READ_FUSE, "Read fuse bits", "hex", "data", 2)
operation(CLASS.READ_HIGH_FUSE, "Read fuse high bits", "hex", "data", 2)
operation(CLASS.READ_EXTENDED_FUSE, "Read extended fuse bits", "hex", "data", 2)
operation(CLASS.READ_CALIBRATION, "Read calibration byte", "hex", "data", 2)
for index = 0, 3 do
  operation(CLASS.READ_SIGNATURE + index, "Read signature byte " .. index, "hex", "data", 2)
end
operation(CLASS.WRITE_PAGE, "Write program memory page at word", "hex", "address", 4)
operation(CLASS.WRITE_PAGE + 1, "Write program memory page at word", "hex", "address", 6)
operation(CLASS.WRITE_EEPROM, "Write EEPROM", "text", "data")
operation(CLASS.WRITE_EEPROM_PAGE, "Write EEPROM page at", "hex", "address", 4)
operation(CLASS.WRITE_LOCK, "Write lock bits", "hex", "control", 2)
operation(CLASS.WRITE_FUSE, "Write fuse bits", "hex", "control", 2)
operation(CLASS.WRITE_HIGH_FUSE, "Write fuse high bits", "hex", "control", 2)
operation(CLASS.WRITE_EXTENDED_FUSE, "Write extended fuse bits", "hex", "control", 2)

field_class(CLASS.OPCODE, "Opcode", "control")
field_class(CLASS.WORD_ADDRESS, "Word address", "address", 4)
field_class(CLASS.WORD_ADDRESS + 1, "Word address", "address", 6)
field_class(CLASS.EEPROM_ADDRESS, "EEPROM address", "address", 4)
field_class(CLASS.SIGNATURE_ADDRESS, "Signature address", "address")
field_class(CLASS.EXTENDED_BYTE, "Extended address", "address")
field_class(CLASS.PROGRAM_SENT, "Program data", "data")
field_class(CLASS.PROGRAM_READ, "Program memory byte", "data")
field_class(CLASS.EEPROM_SENT, "EEPROM data", "data")
field_class(CLASS.EEPROM_READ, "EEPROM byte", "data")
field_class(CLASS.DATA, "Data byte", "data")
field_class(CLASS.ANSWER, "Answer", "data")
field_class(CLASS.ECHO, "Echo", "control")

class(ROW_CHIP, CLASS.SIGNATURE, "Signature", "hex", "info", 6)
for i, chip in ipairs(CHIPS) do
  class(ROW_CHIP, CLASS.SIGNATURE + i, chip[2] .. " signature", "hex", "info", 6)
end

class(ROW_ERRORS, CLASS.NOT_CONFIRMED, "Programming enable not confirmed", "hex", "error", 2)
class(ROW_ERRORS, CLASS.WRONG_ECHO, "Wrong echo", nil, "error")
class(ROW_ERRORS, CLASS.UNKNOWN, "Unknown instruction", "hex", "error", 8)
class(ROW_ERRORS, CLASS.CUT, "Instruction cut", "hex", "error", 2)

decoder {
  name = "avr_isp",
  display = "AVR ISP",
  version = "0.6.0",
  inputs = {
    { name = "mosi", description = "bytes to chip", type = "words", width = 8, display = "MOSI" },
    { name = "miso", description = "bytes of chip", type = "words", width = 8, display = "MISO" },
  },
  classes = classes,
  rows = {
    { id = ROW_OPERATIONS, name = "Operations" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_CHIP, name = "Chip" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_PAUSE) end,
  decode = decode,
}
