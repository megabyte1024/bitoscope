-- SPDX-License-Identifier: MIT

local ROW_OPERATIONS, ROW_FIELDS, ROW_WRITE_TIME, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  READ = 0, READ_ON = 1, WRITE = 2, SET_ADDRESS = 3, BUSY = 4, READY = 5,
  CHIP = 8, ADDRESS_2 = 9, ADDRESS_3 = 10, ADDRESS_4 = 11, ADDRESS_5 = 12, DATA = 13,
  STORING = 16,
  PAGE_END = 20, INCOMPLETE_ADDRESS = 21, NO_STOP = 22, REFUSED = 23, NO_ANSWER = 24, ABOVE_SIZE = 25, DAMAGED = 26,
}

local function chip(address_bytes, bits_in_device_address, bytes, page)
  return { address_bytes = address_bytes, devices = 2 ^ bits_in_device_address, bytes = bytes, page = page }
end

local CHIPS = {
  ["24C01"] = chip(1, 0, 128, 8), ["24C02"] = chip(1, 0, 256, 8),
  ["24C04"] = chip(1, 1, 512, 16), ["24C08"] = chip(1, 2, 1024, 16), ["24C16"] = chip(1, 3, 2048, 16),
  ["24C32"] = chip(2, 0, 4096, 32), ["24C64"] = chip(2, 0, 8192, 32),
  ["24C128"] = chip(2, 0, 16384, 64), ["24C256"] = chip(2, 0, 32768, 64), ["24C512"] = chip(2, 0, 65536, 128),
  ["24CM01"] = chip(2, 1, 131072, 256), ["24CM02"] = chip(2, 2, 262144, 256),
}

local U32 = 2 ^ 32
local READ_BIT = 128
local FIRST_DEVICE, LAST_DEVICE = 0x50, 0x57
local SECONDS_OF_LONGEST_WRITE = 0.025
local SECONDS_OF_LONGEST_BYTE = 0.02
local MS_BETWEEN_QUESTIONS_OF_ONE_WHO_WAITS = 0.2

local floor, format, byte, max, min, huge = math.floor, string.format, string.byte, math.max, math.min, math.huge

local function text_value(s) return { byte(s, 1, -1) } end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function bytes_text(n) return grouped(n) .. (n == 1 and " byte" or " bytes") end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local options = sig.facts.options
  local kind_of_chip = CHIPS[options.chip]
  local address_bytes, devices, size = kind_of_chip.address_bytes, kind_of_chip.devices, kind_of_chip.bytes
  local page = options.page_bytes > 0 and options.page_bytes or kind_of_chip.page
  local digits = max(2 * address_bytes, #format("%X", size - 1))
  local address_class = CLASS["ADDRESS_" .. digits]
  local samples_per_ms = sig.facts.sample_rate_millihertz / 1e6
  local longest_write = samples_per_ms * 1000 * SECONDS_OF_LONGEST_WRITE
  local DATA, BOUNDARY, BEGIN = sig.DATA, sig.BOUNDARY, sig.BEGIN
  local DAMAGED, NOT_ACKNOWLEDGED = sig.DAMAGED, sig.NOT_ACKNOWLEDGED

  local chips = {}
  local transfer = nil
  local address_set = nil

  local function has(flags, flag) return flags % (2 * flag) >= flag end
  local function at_text(position) return format("0x%0" .. digits .. "X", position) end
  local function operation(begin, e, cls, text) emit(begin, e, ROW_OPERATIONS, cls, text and text_value(text) or 0) end
  local function fault(b, e, cls, value) emit(b, e, ROW_ERRORS, cls, value or 0) end

  local function storing_text(still_busy, answered)
    if answered - still_busy <= samples_per_ms * MS_BETWEEN_QUESTIONS_OF_ONE_WHO_WAITS then
      return format("%.2f ms", answered / samples_per_ms)
    end
    return format("%.2f to %.2f ms", still_busy / samples_per_ms, answered / samples_per_ms)
  end

  local function show_address_set()
    if address_set == nil then return end
    operation(address_set.begin, address_set.e, CLASS.SET_ADDRESS, at_text(address_set.position))
    address_set = nil
  end

  local function still_storing(memory, now)
    if memory.stop ~= nil and now - memory.stop > longest_write then
      memory.stop, memory.seen_busy = nil, nil
    end
    return memory.stop ~= nil
  end

  local function begin_transfer(b, e, value, flags)
    local device, reading = value % READ_BIT, value >= READ_BIT
    local address_was_cut = has(flags, DAMAGED)
    if address_was_cut or device < FIRST_DEVICE or device > LAST_DEVICE then
      show_address_set()
      transfer = nil
      return
    end
    local upper = device % devices
    local first = device - upper
    chips[first] = chips[first] or {}
    local memory = chips[first]
    local answered = not has(flags, NOT_ACKNOWLEDGED)
    if not (reading and answered and address_set ~= nil and address_set.memory == memory) then show_address_set() end
    local storing = still_storing(memory, b)
    transfer = { begin = b, device = device, memory = memory, reading = reading, answered = answered, storing = storing, asked = e,
                 address = upper, address_count = 0, address_begin = 0, start = nil, count = 0, refused = false,
                 page_end_begin = nil }
    if not answered then return end
    if storing and memory.seen_busy ~= nil then
      emit(memory.stop, e, ROW_WRITE_TIME, CLASS.STORING, text_value(storing_text(memory.seen_busy - memory.stop, e - memory.stop)))
    end
    memory.stop, memory.seen_busy = nil, nil
    emit(b, e, ROW_FIELDS, CLASS.CHIP, device)
  end

  local function address_byte(t, b, e, value)
    if t.address_count == 0 then t.address_begin = b end
    t.address = t.address * 256 + value
    t.address_count = t.address_count + 1
    if t.address_count < address_bytes then return end
    emit(t.address_begin, e, ROW_FIELDS, address_class, t.address)
    if t.address >= size then fault(t.address_begin, e, CLASS.ABOVE_SIZE, text_value(at_text(t.address))) end
    t.start = t.address % size
    t.memory.position = t.start
  end

  local function data(b, e, value, flags)
    local t = transfer
    if t == nil or not t.answered then return end
    if t.reading then
      emit(b, e, ROW_FIELDS, CLASS.DATA, value)
      t.count = t.count + 1
      return
    end
    if has(flags, NOT_ACKNOWLEDGED) then
      t.refused = true
      fault(b, e, CLASS.REFUSED, value)
    elseif t.address_count < address_bytes then
      address_byte(t, b, e, value)
    else
      emit(b, e, ROW_FIELDS, CLASS.DATA, value)
      if t.start % page + t.count == page then t.page_end_begin = b end
      t.count = t.count + 1
    end
  end

  local function end_read(t, e)
    local memory, begin, cls = t.memory, t.begin, CLASS.READ_ON
    if address_set ~= nil then
      begin, cls = address_set.begin, CLASS.READ
      address_set = nil
    elseif t.count == 0 then
      operation(begin, e, CLASS.READY)
      return
    end
    local position = memory.position
    operation(begin, e, cls, (position and at_text(position) .. ", " or "") .. bytes_text(t.count))
    if position then memory.position = (position + t.count) % size end
  end

  local function end_write(t, b, e, start_again, damaged)
    local memory = t.memory
    if t.address_count < address_bytes then
      if t.address_count == 0 and not t.refused and not damaged then
        operation(t.begin, e, CLASS.READY)
      else
        fault(t.begin, e, CLASS.INCOMPLETE_ADDRESS, t.address_count + address_bytes * U32)
      end
      return
    end
    if t.count == 0 and not t.refused then
      address_set = { begin = t.begin, e = e, memory = memory, position = t.start }
      if not start_again then show_address_set() end
      return
    end
    local offset = t.start % page
    local first_of_page = t.start - offset
    operation(t.begin, e, CLASS.WRITE, at_text(t.start) .. ", " .. bytes_text(t.count))
    memory.position = first_of_page + (offset + t.count) % page
    local behind_page = offset + t.count - page
    if behind_page > 0 then
      fault(t.page_end_begin, e, CLASS.PAGE_END, text_value(bytes_text(behind_page) .. " at " .. at_text(first_of_page)))
    end
    if start_again then
      fault(b, e, CLASS.NO_STOP)
    elseif t.count > 0 and not damaged then
      memory.stop = b
    end
  end

  local function end_transfer(b, e, value, flags)
    local t = transfer
    transfer = nil
    if t == nil then return end
    local damaged = has(flags, DAMAGED)
    if not t.answered then
      if t.storing then
        t.memory.seen_busy = t.asked
        operation(t.begin, e, CLASS.BUSY)
      else
        fault(t.begin, e, CLASS.NO_ANSWER, t.device)
      end
    elseif t.reading then
      end_read(t, e)
    else
      end_write(t, b, e, value == 1, damaged)
    end
    if damaged then fault(b, e, CLASS.DAMAGED) end
  end

  local function oldest_open(now)
    local oldest = min(now, transfer and transfer.begin or huge, address_set and address_set.begin or huge)
    for _, memory in pairs(chips) do
      if memory.stop ~= nil and still_storing(memory, now) then oldest = min(oldest, memory.stop) end
    end
    return oldest
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      begin_transfer(b, e, value, flags)
    elseif kind == DATA then
      data(b, e, value, flags)
    elseif kind == BOUNDARY then
      end_transfer(b, e, value, flags)
    end
    sig.settle(oldest_open(b))
  end
  show_address_set()
end

local IN_OPERATIONS, IN_FIELDS, IN_WRITE_TIME, IN_ERRORS = { ROW_OPERATIONS }, { ROW_FIELDS }, { ROW_WRITE_TIME }, { ROW_ERRORS }

decoder {
  name = "i2c_eeprom",
  display = "I\u{B2}C EEPROM",
  version = "0.6.0",
  protocols = { "i2c" },
  inputs = {
    { name = "in", description = "I\u{B2}C transfers", type = "packets", width = 8, display = "Input" },
  },
  options = {
    { name = "chip", description = "kind of chip, sets address length, size and page", type = "string", default_value = "24C02",
      allowed_values = { "24C01", "24C02", "24C04", "24C08", "24C16", "24C32", "24C64", "24C128", "24C256", "24C512",
                         "24CM01", "24CM02" },
      display = "Chip" },
    { name = "page_bytes", description = "bytes in page; 0: usual for chip", type = "integer", default_value = 0, min = 0,
      max = 256, display = "Page bytes" },
  },
  classes = {
    { id = CLASS.READ, name = "Read", format = "text", role = "control", rows = IN_OPERATIONS },
    { id = CLASS.READ_ON, name = "Read on", format = "text", role = "control", rows = IN_OPERATIONS },
    { id = CLASS.WRITE, name = "Write", format = "text", role = "control", rows = IN_OPERATIONS },
    { id = CLASS.SET_ADDRESS, name = "Set address", format = "text", role = "control", rows = IN_OPERATIONS },
    { id = CLASS.BUSY, name = "Busy", role = "info", rows = IN_OPERATIONS },
    { id = CLASS.READY, name = "Ready", role = "ok", rows = IN_OPERATIONS },
    { id = CLASS.CHIP, name = "Chip", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.ADDRESS_2, name = "Address", format = "hex", hex_digits = 2, role = "address", rows = IN_FIELDS },
    { id = CLASS.ADDRESS_3, name = "Address", format = "hex", hex_digits = 3, role = "address", rows = IN_FIELDS },
    { id = CLASS.ADDRESS_4, name = "Address", format = "hex", hex_digits = 4, role = "address", rows = IN_FIELDS },
    { id = CLASS.ADDRESS_5, name = "Address", format = "hex", hex_digits = 5, role = "address", rows = IN_FIELDS },
    { id = CLASS.DATA, name = "Data byte", format = "hex", hex_digits = 2, role = "data", rows = IN_FIELDS },
    { id = CLASS.STORING, name = "Storing", format = "text", role = "info", rows = IN_WRITE_TIME },
    { id = CLASS.PAGE_END, name = "Page end passed", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.INCOMPLETE_ADDRESS, name = "Incomplete address", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_STOP, name = "Write without STOP", role = "error", rows = IN_ERRORS },
    { id = CLASS.REFUSED, name = "Byte refused", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_ANSWER, name = "No answer from", format = "hex", hex_digits = 2, role = "error", rows = IN_ERRORS },
    { id = CLASS.ABOVE_SIZE, name = "Address above size of chip", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.DAMAGED, name = "Damaged", role = "error", rows = IN_ERRORS },
  },
  rows = {
    { id = ROW_OPERATIONS, name = "Operations" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_WRITE_TIME, name = "Write time" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_BYTE) end,
  decode = decode,
}
