-- SPDX-License-Identifier: MIT

local ROW_OPERATIONS, ROW_FIELDS, ROW_SIB, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  LDS = 0, STS = 1, LOAD = 2, LOAD_INC = 3, STORE = 5, STORE_INC = 6, REPEAT = 8,
  KEY_PROG = 9, KEY_ERASE = 10, KEY_USERROW = 11, KEY_OTHER = 12, SIB = 13, BREAK = 14,
  LD_PTR = 16, ST_PTR = 20,
  LDCS = 32, LDCS_OTHER = 48, STCS = 64, STCS_OTHER = 80,
  SYNCH = 96, OPCODE = 97, COUNT = 98, ACK = 99, KEY = 100,
  ADDRESS = 104, POINTER = 108, READ_DATA = 112, WRITTEN_DATA = 116,
  FAMILY = 120, NVM = 121, OCD = 122, OSCILLATOR = 123,
  NO_ACK = 128, NO_ANSWER = 129, CUT = 130, DAMAGED = 131, UNKNOWN = 132,
}

local SYNCH_BYTE, ACK_BYTE = 0x55, 0x40
local REGISTER_CTRLA, REGISTER_CTRLB = 2, 3
local RSD_BIT, UPDIDIS_BIT = 0x08, 0x04
local REGISTERS = {
  [0] = "STATUSA", [1] = "STATUSB", [2] = "CTRLA", [3] = "CTRLB", [7] = "ASI_KEY_STATUS", [8] = "ASI_RESET_REQ",
  [9] = "ASI_CTRLA", [10] = "ASI_SYS_CTRLA", [11] = "ASI_SYS_STATUS", [12] = "ASI_CRC_STATUS",
}
local HAS_CLASS_FOR_EACH_SIZE = {
  [CLASS.ADDRESS] = true, [CLASS.POINTER] = true, [CLASS.READ_DATA] = true, [CLASS.WRITTEN_DATA] = true,
}
local KEYS = { ["NVMProg"] = CLASS.KEY_PROG, ["NVMErase"] = CLASS.KEY_ERASE, ["NVMUs&te"] = CLASS.KEY_USERROW }
local SIB_SIZES = { [0xE4] = 8, [0xE5] = 16, [0xE6] = 32 }
local SIB_FIELDS = {
  { cls = CLASS.FAMILY, first = 1, last = 7 }, { cls = CLASS.NVM, first = 9, last = 11 },
  { cls = CLASS.OCD, first = 12, last = 14 }, { cls = CLASS.OSCILLATOR, first = 16, last = 16 },
}

local LEAST_CHIP_BITS, LEAST_CHIP_MILLISECONDS = 300, 20
local PROGRAMMER_MILLISECONDS = 100
local BITS_OF_FRAME_BEHIND_ITEM = 12
local LATE_MILLISECONDS = 102

local floor, ceil, max, format = math.floor, math.ceil, math.max, string.format
local band, rshift = bit.band, bit.rshift

local function text_value(text) return { string.byte(text, 1, -1) } end

local function trimmed_text(bytes, first, last)
  local chars = {}
  for i = first, last do chars[#chars + 1] = string.char(bytes[i]) end
  local text = table.concat(chars)
  local trimmed = text:match("^(.-) *$")
  return trimmed ~= "" and trimmed or text
end

local function little_endian(bytes)
  local value = 0
  for i = #bytes, 1, -1 do value = value * 256 + bytes[i] end
  return value
end

local function hex(value, size) return format("0x%0" .. 2 * size .. "X", value) end

local function class_of_size(first, size) return first + size - 1 end

local function from_programmer(cls, size) return { cls = cls, size = size } end
local function from_chip(cls, size) return { cls = cls, size = size, chip = true } end
local ACK_STEP = { cls = CLASS.ACK, size = 1, chip = true, ack = true }

local function add_ack(steps, rsd)
  if not rsd then steps[#steps + 1] = ACK_STEP end
end

local function direct(code, rsd)
  local address_size, data_size = band(rshift(code, 2), 3) + 1, band(code, 3) + 1
  if address_size > 3 or data_size > 2 then return nil end
  if code < 0x40 then
    return { kind = "lds", steps = { from_programmer(CLASS.ADDRESS, address_size), from_chip(CLASS.READ_DATA, data_size) } }
  end
  local steps = { from_programmer(CLASS.ADDRESS, address_size) }
  add_ack(steps, rsd)
  steps[#steps + 1] = from_programmer(CLASS.WRITTEN_DATA, data_size)
  add_ack(steps, rsd)
  return { kind = "sts", steps = steps }
end

local function indirect(code, rsd)
  local pointer, size = band(rshift(code, 2), 3), band(code, 3) + 1
  local store = code >= 0x60
  if pointer == 3 or size > (pointer == 2 and 3 or 2) then return nil end
  if pointer == 2 then
    if not store then return { kind = "ld_pointer", steps = { from_chip(CLASS.POINTER, size) } } end
    local steps = { from_programmer(CLASS.POINTER, size) }
    add_ack(steps, rsd)
    return { kind = "st_pointer", steps = steps }
  end
  if not store then
    return { kind = "load", increment = pointer == 1, steps = { from_chip(CLASS.READ_DATA, size) }, whole = true }
  end
  local steps = { from_programmer(CLASS.WRITTEN_DATA, size) }
  add_ack(steps, rsd)
  return { kind = "store", increment = pointer == 1, steps = steps, whole = true }
end

local function instruction_of(code, rsd)
  local group = rshift(code, 5)
  if group == 0 or group == 2 then
    if band(code, 0x10) == 0 then return direct(code, rsd) end
  elseif group == 1 or group == 3 then
    if band(code, 0x10) == 0 then return indirect(code, rsd) end
  elseif group == 4 then
    if code < 0x90 then return { kind = "ldcs", register = code % 16, steps = { from_chip(CLASS.READ_DATA, 1) } } end
  elseif group == 6 then
    if code < 0xD0 then return { kind = "stcs", register = code % 16, steps = { from_programmer(CLASS.WRITTEN_DATA, 1) } } end
  elseif code == 0xA0 or code == 0xA1 then
    return { kind = "repeat", steps = { from_programmer(CLASS.COUNT, code - 0xA0 + 1) } }
  elseif code == 0xE0 then
    return { kind = "key", steps = { from_programmer(CLASS.KEY, 8) } }
  elseif SIB_SIZES[code] then
    return { kind = "sib", steps = { from_chip(CLASS.SIB, SIB_SIZES[code]) } }
  end
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, SILENCE, DAMAGED = sig.DATA, sig.BOUNDARY, sig.SILENCE, sig.DAMAGED
  local rate = sig.facts.sample_rate_millihertz

  local in_step, pending = false, {}
  local sync, op = nil, nil
  local rsd, repeats = false, nil
  local last_end, bit_length = 0, 0

  local function show(b, e, row, cls, value)
    if in_step then return emit(b, e, row, cls, value or 0) end
    pending[#pending + 1] = { b, e, row, cls, value or 0 }
  end

  local function commit()
    in_step = true
    for _, item in ipairs(pending) do emit(item[1], item[2], item[3], item[4], item[5]) end
    pending = {}
  end

  local function forget()
    sync, op, repeats, pending = nil, nil, nil, {}
  end

  local function fail(cls, value, b, e)
    forget()
    if in_step then emit(b, e, ROW_ERRORS, cls, value) end
  end

  local function fail_unfinished()
    local step = op.steps[op.at]
    local cls = CLASS.CUT
    if step.ack then
      cls = CLASS.NO_ACK
    elseif step.chip and not op.heard then
      cls = CLASS.NO_ANSWER
    end
    fail(cls, op.code, op.item_begin or op.last_begin, op.e)
  end

  local function register_item(class_of_named, other, value)
    local name = REGISTERS[op.register]
    if name then return class_of_named + op.register, value end
    return other, text_value(format("0x%02X, 0x%02X", op.register, value))
  end

  local ITEMS = {
    lds = function()
      return CLASS.LDS, text_value(format("%s from %s", hex(op.data, op.data_size), hex(op.address, op.address_size)))
    end,
    sts = function()
      return CLASS.STS, text_value(format("%s to %s", hex(op.data, op.data_size), hex(op.address, op.address_size)))
    end,
    ld_pointer = function() return class_of_size(CLASS.LD_PTR, op.pointer_size), op.pointer end,
    st_pointer = function() return class_of_size(CLASS.ST_PTR, op.pointer_size), op.pointer end,
    ldcs = function() return register_item(CLASS.LDCS, CLASS.LDCS_OTHER, op.data) end,
    stcs = function() return register_item(CLASS.STCS, CLASS.STCS_OTHER, op.data) end,
    ["repeat"] = function() return CLASS.REPEAT, op.count end,
    key = function()
      local cls = KEYS[op.key]
      if cls then return cls end
      return CLASS.KEY_OTHER, text_value(op.key)
    end,
    sib = function() return CLASS.SIB, text_value(trimmed_text(op.bytes, 1, #op.bytes)) end,
  }

  local function transfer_item()
    local text = op.total == op.data_size and hex(op.data, op.data_size) or format("%d bytes", op.total)
    local cls
    if op.kind == "load" then
      cls = op.increment and CLASS.LOAD_INC or CLASS.LOAD
    else
      cls = op.increment and CLASS.STORE_INC or CLASS.STORE
    end
    return cls, text_value(text)
  end
  ITEMS.load, ITEMS.store = transfer_item, transfer_item

  local function apply()
    if op.kind == "repeat" then
      repeats = op.count
    elseif op.kind == "stcs" and op.register == REGISTER_CTRLA then
      rsd = band(op.data, RSD_BIT) ~= 0
    elseif op.kind == "stcs" and op.register == REGISTER_CTRLB and band(op.data, UPDIDIS_BIT) ~= 0 then
      rsd = false
    end
  end

  local function end_iteration(e)
    op.left, op.at = op.left - 1, 1
    local done = op.left == 0
    if done or not op.whole then
      local cls, value = ITEMS[op.kind]()
      show(op.item_begin, e, ROW_OPERATIONS, cls, value)
      op.item_begin = nil
    end
    if not done then return end
    apply()
    op = nil
    commit()
  end

  local function end_step(step)
    local bytes, b, e = op.bytes, op.field_begin, op.e
    local cls = step.cls
    if cls == CLASS.KEY then
      local reversed = {}
      for i = 1, #bytes do reversed[i] = bytes[#bytes + 1 - i] end
      op.key = trimmed_text(reversed, 1, #reversed)
      show(b, e, ROW_FIELDS, cls, text_value(op.key))
    elseif cls ~= CLASS.SIB then
      local value = cls ~= CLASS.ACK and little_endian(bytes) or 0
      if cls == CLASS.ADDRESS then
        op.address, op.address_size = value, step.size
      elseif cls == CLASS.POINTER then
        op.pointer, op.pointer_size = value, step.size
      elseif cls == CLASS.COUNT then
        op.count = value
      elseif cls ~= CLASS.ACK then
        op.data, op.data_size, op.total = value, step.size, op.total + step.size
      end
      show(b, e, ROW_FIELDS, HAS_CLASS_FOR_EACH_SIZE[cls] and class_of_size(cls, step.size) or cls, value)
    end
    op.at = op.at + 1
    if op.at > #op.steps then
      end_iteration(e)
    end
  end

  local function sib_fields()
    local count = #op.bytes
    for _, field in ipairs(SIB_FIELDS) do
      if count == field.last then
        show(op.starts[field.first], op.e, ROW_SIB, field.cls, text_value(trimmed_text(op.bytes, field.first, field.last)))
      end
    end
  end

  local function body_byte(b, e, value)
    local step = op.steps[op.at]
    if step.ack and value ~= ACK_BYTE then
      fail_unfinished()
      return false
    end
    if op.item_begin == nil then op.item_begin = b end
    if #op.bytes == 0 or op.filled == step then
      op.bytes, op.starts, op.field_begin, op.filled = {}, {}, b, nil
    end
    op.bytes[#op.bytes + 1], op.starts[#op.starts + 1] = value, b
    op.last_begin, op.e = b, e
    op.heard = op.heard or step.chip == true
    if step.cls == CLASS.SIB then sib_fields() end
    if #op.bytes == step.size then
      local bytes = op.bytes
      end_step(step)
      if op and op.bytes == bytes then op.bytes = {} end
    end
    return true
  end

  local function begin_instruction(b, e, code)
    local found = instruction_of(code, rsd)
    if not found then
      return fail(CLASS.UNKNOWN, code, b, e)
    end
    op = found
    op.code, op.b, op.item_begin, op.last_begin, op.e = code, sync.b, sync.b, b, e
    op.bytes, op.starts, op.total, op.heard, op.at = {}, {}, 0, false, 1
    op.left = op.kind ~= "repeat" and repeats and repeats + 1 or 1
    repeats = nil
    show(sync.b, sync.e, ROW_FIELDS, CLASS.SYNCH)
    show(b, e, ROW_FIELDS, CLASS.OPCODE, code)
    sync = nil
  end

  local function data_byte(b, e, value)
    if op and body_byte(b, e, value) then return end
    if value == SYNCH_BYTE then
      sync = { b = b, e = e }
    elseif sync then
      begin_instruction(b, e, value)
    end
  end

  local function silent_until()
    local milliseconds = PROGRAMMER_MILLISECONDS
    local limit = rate * milliseconds / 1e6
    if op and op.steps[op.at].chip then
      limit = max(LEAST_CHIP_BITS * bit_length, rate * LEAST_CHIP_MILLISECONDS / 1e6)
    end
    return floor(last_end + limit + BITS_OF_FRAME_BEHIND_ITEM * bit_length)
  end

  local function stop_waiting()
    if op then fail_unfinished() else forget() end
  end

  while true do
    local b, e, kind, value, flags = input.next((op or sync) and silent_until() or nil)
    if b == nil then break end
    if kind == SILENCE then
      stop_waiting()
    elseif kind == DATA then
      bit_length, last_end = (e - b) / 8, e
      if band(flags, DAMAGED) ~= 0 then
        fail(CLASS.DAMAGED, value, b, e)
      else
        data_byte(b, e, value)
      end
    elseif kind == BOUNDARY and band(flags, DAMAGED) == 0 then
      stop_waiting()
      commit()
      emit(b, e, ROW_OPERATIONS, CLASS.BREAK, 0)
      rsd, last_end = false, e
    end
    local mark = last_end
    if not in_step and (op or sync) then
      mark = op and op.b or sync.b
    elseif op then
      mark = op.item_begin or op.last_begin
    elseif sync then
      mark = sync.b
    end
    sig.settle(mark)
  end
end

local classes = {}
local function class(row, id, name, format_name, role, digits)
  classes[#classes + 1] = { id = id, name = name, format = format_name, role = role, hex_digits = digits, rows = { row } }
end
local function operation(id, name, format_name, role, digits) class(ROW_OPERATIONS, id, name, format_name, role, digits) end
local function for_each_size(define, id, name, role, largest)
  for size = 1, largest do define(class_of_size(id, size), name, "hex", role, 2 * size) end
end
local function field(id, name, format_name, role, digits) class(ROW_FIELDS, id, name, format_name, role, digits) end

operation(CLASS.LDS, "LDS", "text", "data")
operation(CLASS.STS, "STS", "text", "data")
operation(CLASS.LOAD, "LD *ptr", "text", "data")
operation(CLASS.LOAD_INC, "LD *(ptr++)", "text", "data")
for_each_size(operation, CLASS.LD_PTR, "LD ptr", "address", 3)
operation(CLASS.STORE, "ST *ptr", "text", "data")
operation(CLASS.STORE_INC, "ST *(ptr++)", "text", "data")
for_each_size(operation, CLASS.ST_PTR, "ST ptr", "address", 3)
operation(CLASS.REPEAT, "REPEAT", "decimal", "control")
operation(CLASS.KEY_PROG, "KEY NVMProg", nil, "control")
operation(CLASS.KEY_ERASE, "KEY NVMErase", nil, "control")
operation(CLASS.KEY_USERROW, "KEY NVMUs&te", nil, "control")
operation(CLASS.KEY_OTHER, "KEY", "text", "control")
operation(CLASS.SIB, "SIB", "text", "info")
operation(CLASS.BREAK, "BREAK", nil, "start")
for address = 0, 15 do
  if REGISTERS[address] then
    operation(CLASS.LDCS + address, "LDCS " .. REGISTERS[address], "hex", "control", 2)
    operation(CLASS.STCS + address, "STCS " .. REGISTERS[address], "hex", "control", 2)
  end
end
operation(CLASS.LDCS_OTHER, "LDCS", "text", "control")
operation(CLASS.STCS_OTHER, "STCS", "text", "control")

field(CLASS.SYNCH, "SYNCH", nil, "start")
field(CLASS.OPCODE, "Opcode", "hex", "control", 2)
for_each_size(field, CLASS.ADDRESS, "Address", "address", 3)
for_each_size(field, CLASS.POINTER, "Pointer", "address", 3)
for_each_size(field, CLASS.READ_DATA, "Read data", "data", 2)
for_each_size(field, CLASS.WRITTEN_DATA, "Written data", "data", 2)
field(CLASS.COUNT, "Repeat count", "decimal", "control")
field(CLASS.ACK, "ACK", nil, "ok")
field(CLASS.KEY, "Key", "text", "data")

class(ROW_SIB, CLASS.FAMILY, "Family", "text", "info")
class(ROW_SIB, CLASS.NVM, "NVM version", "text", "info")
class(ROW_SIB, CLASS.OCD, "OCD version", "text", "info")
class(ROW_SIB, CLASS.OSCILLATOR, "Debug oscillator", "text", "info")

class(ROW_ERRORS, CLASS.NO_ACK, "No ACK", "hex", "error", 2)
class(ROW_ERRORS, CLASS.NO_ANSWER, "No answer", "hex", "error", 2)
class(ROW_ERRORS, CLASS.CUT, "Operation cut", "hex", "error", 2)
class(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "hex", "error", 2)
class(ROW_ERRORS, CLASS.UNKNOWN, "Unknown opcode", "hex", "error", 2)
table.sort(classes, function(a, z) return a.id < z.id end)

decoder {
  name = "updi",
  display = "UPDI",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = {
    { name = "in", description = "bytes of UPDI line", type = "words", width = 8, display = "Input" },
  },
  classes = classes,
  rows = {
    { id = ROW_OPERATIONS, name = "Operations" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_SIB, name = "SIB" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts) return ceil(facts.sample_rate_millihertz * LATE_MILLISECONDS / 1e6) end,
  decode = decode,
}
