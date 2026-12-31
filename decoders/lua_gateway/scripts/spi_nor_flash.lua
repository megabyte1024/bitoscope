-- SPDX-License-Identifier: MIT

local ROW_COMMANDS, ROW_FIELDS, ROW_STATUS, ROW_ERRORS, ROW_SFDP = 0, 1, 2, 3, 4

local CLASS_OPCODE, CLASS_ADDRESS3, CLASS_ADDRESS4, CLASS_DUMMY, CLASS_DATA_BYTE = 0, 1, 2, 3, 4
local CLASS_MANUFACTURER, CLASS_MEMORY_TYPE, CLASS_CAPACITY, CLASS_DEVICE_ID, CLASS_UNIQUE_ID = 5, 6, 7, 8, 9
local CLASS_STATUS1, CLASS_STATUS2, CLASS_STATUS3 = 10, 11, 12
local CLASS_BUSY, CLASS_WEL, CLASS_QE, CLASS_SUS = 13, 14, 15, 16
local CLASS_UNKNOWN_OPCODE, CLASS_INCOMPLETE, CLASS_NO_IO2_IO3 = 17, 18, 19
local CLASS_BEGAN_BEFORE, CLASS_DAMAGED, CLASS_NOT_CAPTURED = 20, 21, 22
local CLASS_MODE, CLASS_DUMMY_CLOCKS, CLASS_WRAP = 23, 24, 25
local CLASS_FIRST_COMMAND = 32

local U32 = 4294967296
local SECONDS_OF_LONGEST_WORD = 0.02

local A_NONE, A_MODE, A_THREE, A_FOUR = 0, 1, 2, 3

local D_NONE = 0
local D_MOSI_BYTES = 1
local D_MISO_BYTES = 2
local D_READ_STATUS = 3
local D_WRITE_STATUS = 4
local D_JEDEC = 5
local D_MFR_DEVICE = 6
local D_DEVICE_ID = 7
local D_UNIQUE_ID = 8
local D_WRAP = 9
local D_SFDP = 10

local DUMMY_CLOCKS, ADDRESS, MODE, DATA_BYTES = 0, 1, 2, 3

local function cmd(opcode, name, addr, dummy, data, min_data, reg, opcode_alone_ok, longer_unique_id)
  return { opcode = opcode, name = name, addr = addr, dummy = dummy, data = data, min_data = min_data,
           reg = reg or 0, opcode_alone_ok = opcode_alone_ok or false, longer_unique_id = longer_unique_id or false }
end

local function wide_data(opcode, name, addr, dummy, lines, data, min_data)
  local c = cmd(opcode, name, addr, dummy, data, min_data)
  c.lines = lines
  return c
end

local function wide_all(opcode, name, addr, lines, dummy_clocks, data, min_data, may_continue)
  local c = cmd(opcode, name, addr, 0, data, min_data)
  c.lines = lines
  c.wide_address = true
  c.dummy_clocks = dummy_clocks
  c.may_continue = may_continue or false
  return c
end

local COMMANDS = {
  cmd(0x06, "Write enable", A_NONE, 0, D_NONE, 0),
  cmd(0x50, "Volatile SR write enable", A_NONE, 0, D_NONE, 0),
  cmd(0x04, "Write disable", A_NONE, 0, D_NONE, 0),
  cmd(0xAB, "Release power-down / device ID", A_NONE, 3, D_DEVICE_ID, 1, 0, true),
  cmd(0x90, "Manufacturer/device ID", A_THREE, 0, D_MFR_DEVICE, 2),
  cmd(0x9F, "JEDEC ID", A_NONE, 0, D_JEDEC, 3),
  cmd(0x4B, "Read unique ID", A_NONE, 4, D_UNIQUE_ID, 8, 0, false, true),
  cmd(0x03, "Read data", A_MODE, 0, D_MISO_BYTES, 0),
  cmd(0x13, "Read data (4-byte address)", A_FOUR, 0, D_MISO_BYTES, 0),
  cmd(0x0B, "Fast read", A_MODE, 1, D_MISO_BYTES, 0),
  cmd(0x0C, "Fast read (4-byte address)", A_FOUR, 1, D_MISO_BYTES, 0),
  cmd(0x02, "Page program", A_MODE, 0, D_MOSI_BYTES, 1),
  cmd(0x12, "Page program (4-byte address)", A_FOUR, 0, D_MOSI_BYTES, 1),
  cmd(0x20, "Sector erase (4KB)", A_MODE, 0, D_NONE, 0),
  cmd(0x21, "Sector erase (4KB, 4-byte address)", A_FOUR, 0, D_NONE, 0),
  cmd(0x52, "Block erase (32KB)", A_MODE, 0, D_NONE, 0),
  cmd(0xD8, "Block erase (64KB)", A_MODE, 0, D_NONE, 0),
  cmd(0xDC, "Block erase (64KB, 4-byte address)", A_FOUR, 0, D_NONE, 0),
  cmd(0xC7, "Chip erase", A_NONE, 0, D_NONE, 0),
  cmd(0x60, "Chip erase", A_NONE, 0, D_NONE, 0),
  cmd(0x05, "Read status register 1", A_NONE, 0, D_READ_STATUS, 1, 1),
  cmd(0x01, "Write status register 1", A_NONE, 0, D_WRITE_STATUS, 1, 1),
  cmd(0x35, "Read status register 2", A_NONE, 0, D_READ_STATUS, 1, 2),
  cmd(0x31, "Write status register 2", A_NONE, 0, D_WRITE_STATUS, 1, 2),
  cmd(0x15, "Read status register 3", A_NONE, 0, D_READ_STATUS, 1, 3),
  cmd(0x11, "Write status register 3", A_NONE, 0, D_WRITE_STATUS, 1, 3),
  cmd(0xC8, "Read extended address register", A_NONE, 0, D_MISO_BYTES, 1),
  cmd(0xC5, "Write extended address register", A_NONE, 0, D_MOSI_BYTES, 1),
  cmd(0x5A, "Read SFDP register", A_THREE, 1, D_SFDP, 0),
  cmd(0x44, "Erase security register", A_MODE, 0, D_NONE, 0),
  cmd(0x42, "Program security register", A_MODE, 0, D_MOSI_BYTES, 1),
  cmd(0x48, "Read security register", A_MODE, 1, D_MISO_BYTES, 0),
  cmd(0x7E, "Global block lock", A_NONE, 0, D_NONE, 0),
  cmd(0x98, "Global block unlock", A_NONE, 0, D_NONE, 0),
  cmd(0x3D, "Read block lock", A_MODE, 0, D_MISO_BYTES, 1),
  cmd(0x36, "Individual block lock", A_MODE, 0, D_NONE, 0),
  cmd(0x39, "Individual block unlock", A_MODE, 0, D_NONE, 0),
  cmd(0x75, "Erase/program suspend", A_NONE, 0, D_NONE, 0),
  cmd(0x7A, "Erase/program resume", A_NONE, 0, D_NONE, 0),
  cmd(0xB9, "Power-down", A_NONE, 0, D_NONE, 0),
  cmd(0xB7, "Enter 4-byte address mode", A_NONE, 0, D_NONE, 0),
  cmd(0xE9, "Exit 4-byte address mode", A_NONE, 0, D_NONE, 0),
  cmd(0x66, "Enable reset", A_NONE, 0, D_NONE, 0),
  cmd(0x99, "Reset device", A_NONE, 0, D_NONE, 0),
  wide_data(0x3B, "Fast read dual output", A_MODE, 1, 2, D_MISO_BYTES, 0),
  wide_data(0x3C, "Fast read dual output (4-byte address)", A_FOUR, 1, 2, D_MISO_BYTES, 0),
  wide_data(0x6B, "Fast read quad output", A_MODE, 1, 4, D_MISO_BYTES, 0),
  wide_data(0x6C, "Fast read quad output (4-byte address)", A_FOUR, 1, 4, D_MISO_BYTES, 0),
  wide_data(0x32, "Quad input page program", A_MODE, 0, 4, D_MOSI_BYTES, 1),
  wide_data(0x34, "Quad input page program (4-byte address)", A_FOUR, 0, 4, D_MOSI_BYTES, 1),
  wide_all(0xBB, "Fast read dual I/O", A_MODE, 2, 0, D_MISO_BYTES, 0, true),
  wide_all(0xBC, "Fast read dual I/O (4-byte address)", A_FOUR, 2, 0, D_MISO_BYTES, 0, true),
  wide_all(0xEB, "Fast read quad I/O", A_MODE, 4, 4, D_MISO_BYTES, 0, true),
  wide_all(0xEC, "Fast read quad I/O (4-byte address)", A_FOUR, 4, 4, D_MISO_BYTES, 0, true),
  wide_all(0x92, "Manufacturer/device ID dual I/O", A_MODE, 2, 0, D_MFR_DEVICE, 2),
  wide_all(0x94, "Manufacturer/device ID quad I/O", A_MODE, 4, 4, D_MFR_DEVICE, 2),
  wide_all(0x77, "Set burst with wrap", A_MODE, 4, 0, D_WRAP, 1),
  wide_all(0xE7, "Word read quad I/O", A_MODE, 4, 2, D_MISO_BYTES, 0, true),
  wide_all(0xE3, "Octal word read quad I/O", A_MODE, 4, 0, D_MISO_BYTES, 0, true),
}

local BY_OPCODE = {}
for i, c in ipairs(COMMANDS) do
  if BY_OPCODE[c.opcode] == nil then BY_OPCODE[c.opcode] = i - 1 end
end

local READS = { [D_SFDP] = true, [D_MISO_BYTES] = true, [D_READ_STATUS] = true, [D_JEDEC] = true, [D_MFR_DEVICE] = true,
                [D_DEVICE_ID] = true, [D_UNIQUE_ID] = true }

local QUAD_BITS = { [0] = 0, 1, 16, 17 }
local DUAL_BITS = { [0] = 0, 1, 4, 5 }

local SFDP = { SIGNATURE = 160, REVISION = 161, TABLES = 162, TABLE = 163, ERASE_4KB = 164, ADDRESS_BYTES = 165,
               SIZE = 166, FAST_READ = 167, ERASE = 168, ERASE_TIMES = 169, PAGE = 170, BYTE_PROGRAM = 171,
               CHIP_ERASE = 172, SUSPEND = 173, POWER_DOWN = 174, QUAD_ENABLE = 175, RESET = 176,
               ENTER_4_BYTE_MODE = 177, COMMANDS_4_BYTE = 178, ERASE_4_BYTE = 179 }

local SFDP_ID = { BASIC = 0xFF00, FOUR_BYTE = 0xFF84 }

local SFDP_TABLE_NAMES = {
  [SFDP_ID.BASIC] = "basic flash parameters", [0xFF81] = "sector map", [SFDP_ID.FOUR_BYTE] = "4-byte address commands",
  [0xFF05] = "xSPI profile 1.0", [0xFF06] = "xSPI profile 2.0", [0xFF87] = "status and configuration registers",
  [0xFF88] = "status and configuration registers of several chips", [0xFF0A] = "octal DDR sequences",
}

local QUAD_ENABLE_TEXTS = {
  [0] = "no bit needed",
  "bit 1 of status register 2, written by 01h with 2 bytes (01h with 1 byte clears it)",
  "bit 6 of status register 1",
  "bit 7 of status register 2, read by 3Fh, written by 3Eh",
  "bit 1 of status register 2, written by 01h with 2 bytes",
  "bit 1 of status register 2, read by 35h, written by 01h with 2 bytes",
  "bit 1 of status register 2, read by 35h, written by 31h",
}

local ENTER_4_BYTE_MODE_TEXTS = {
  "B7h", "06h then B7h", "upper address bits in extended address register (C5h)", "bank register (17h)",
  "nonvolatile configuration register (B1h)", "commands with 4-byte address", "always on",
}

local COMMANDS_WITH_4_BYTE_ADDRESS = {
  [0] = 0x13, 0x0C, 0x3C, 0xBC, 0x6C, 0xEC, 0x12, 0x34, 0x3E, [13] = 0x0E, [14] = 0xBE, [15] = 0xEE, [20] = 0x7C,
  [21] = 0xCC, [22] = 0xFD, [23] = 0x84, [24] = 0x8E,
}

local function bits(word, low, count) return math.floor(word / 2 ^ low) % 2 ^ count end

local function hex_opcode(opcode) return string.format("%02Xh", opcode) end

local function grouped(number)
  local text = string.format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function of_unit(value, units)
  for _, unit in ipairs(units) do
    if value >= unit[1] and value % unit[1] == 0 then return grouped(value / unit[1]) .. " " .. unit[2] end
  end
  return grouped(value) .. " " .. units[#units][2]
end

local BYTE_UNITS = { { 2 ^ 30, "GB" }, { 2 ^ 20, "MB" }, { 2 ^ 10, "KB" }, { 1, "bytes" } }
local BIT_UNITS = { { 2 ^ 30, "Gbit" }, { 2 ^ 20, "Mbit" }, { 2 ^ 10, "Kbit" }, { 1, "bits" } }
local TIME_UNITS = { { 1000000, "s" }, { 1000, "ms" }, { 1, "us" } }

local function byte_size(bytes) return of_unit(bytes, BYTE_UNITS) end
local function bit_size(count) return of_unit(count, BIT_UNITS) end
local function duration(us) return of_unit(us, TIME_UNITS) end

local function counted_time(word, low, count_bits, units)
  return (bits(word, low, count_bits) + 1) * units[bits(word, low + count_bits, #units > 2 and 2 or 1) + 1]
end

local function sfdp_flash()
  return { bytes = {}, tables = {}, reads = {}, erases = {}, words = {} }
end

local function sfdp_word(flash, address)
  local bytes = flash.bytes
  local b0, b1, b2, b3 = bytes[address], bytes[address + 1], bytes[address + 2], bytes[address + 3]
  return b0 + b1 * 256 + b2 * 65536 + b3 * 16777216, b0, b1, b2, b3
end

local function fast_read(flash, show, half, first_byte, lines, supported)
  if not supported then return end
  local opcode, mode, wait = bits(half, 8, 8), bits(half, 5, 3), bits(half, 0, 5)
  if opcode == 0 or opcode == 0xFF then return end
  show(SFDP.FAST_READ, first_byte, first_byte + 1,
       string.format("%s with %s, %d mode and %d dummy clocks", lines, hex_opcode(opcode), mode, wait))
  flash.reads[opcode] = { mode = mode, wait = wait }
end

local LARGEST_ERASE_POWER = 40

local function erase_type(flash, show, half, first_byte, number)
  local power, opcode = bits(half, 0, 8), bits(half, 8, 8)
  if power == 0 or power > LARGEST_ERASE_POWER then return end
  flash.erases[number] = 2 ^ power
  show(SFDP.ERASE, first_byte, first_byte + 1, byte_size(2 ^ power) .. " with " .. hex_opcode(opcode))
end

local ADDRESS_BYTES_TEXTS = { [0] = "3", "3 or 4", "4", "unknown" }
local BASIC_PARAMETERS = {
  function(flash, show, word)
    if bits(word, 0, 2) == 1 then show(SFDP.ERASE_4KB, 1, 1, hex_opcode(bits(word, 8, 8))) end
    local address = bits(word, 17, 2)
    flash.only_4_byte_addresses = address == 2
    show(SFDP.ADDRESS_BYTES, 2, 2, ADDRESS_BYTES_TEXTS[address])
  end,
  function(_, show, word)
    local count = word < 2 ^ 31 and word + 1 or 2 ^ (word - 2 ^ 31)
    if count >= 8 and count < 2 ^ 53 then
      show(SFDP.SIZE, 0, 3, string.format("%s (%s)", byte_size(count / 8), bit_size(count)))
    end
  end,
  function(flash, show, word, words)
    fast_read(flash, show, bits(word, 0, 16), 0, "1-4-4", words[1] and bits(words[1], 21, 1) == 1)
    fast_read(flash, show, bits(word, 16, 16), 2, "1-1-4", words[1] and bits(words[1], 22, 1) == 1)
  end,
  function(flash, show, word, words)
    fast_read(flash, show, bits(word, 0, 16), 0, "1-1-2", words[1] and bits(words[1], 16, 1) == 1)
    fast_read(flash, show, bits(word, 16, 16), 2, "1-2-2", words[1] and bits(words[1], 20, 1) == 1)
  end,
  function() end,
  function(flash, show, word, words)
    fast_read(sfdp_flash(), show, bits(word, 16, 16), 2, "2-2-2", words[5] and bits(words[5], 0, 1) == 1)
  end,
  function(flash, show, word, words)
    fast_read(sfdp_flash(), show, bits(word, 16, 16), 2, "4-4-4", words[5] and bits(words[5], 4, 1) == 1)
  end,
  function(flash, show, word)
    erase_type(flash, show, bits(word, 0, 16), 0, 1)
    erase_type(flash, show, bits(word, 16, 16), 2, 2)
  end,
  function(flash, show, word)
    erase_type(flash, show, bits(word, 0, 16), 0, 3)
    erase_type(flash, show, bits(word, 16, 16), 2, 4)
  end,
  function(flash, show, word)
    local parts = {}
    for number = 1, 4 do
      if flash.erases[number] then
        local typical = counted_time(word, 4 + 7 * (number - 1), 5, { 1000, 16000, 128000, 1000000 })
        parts[#parts + 1] = byte_size(flash.erases[number]) .. " in " .. duration(typical)
      end
    end
    if #parts == 0 then return end
    show(SFDP.ERASE_TIMES, 0, 3, string.format("%s, at most %d times that", table.concat(parts, ", "),
                                               2 * (bits(word, 0, 4) + 1)))
  end,
  function(_, show, word)
    local longest = 2 * (bits(word, 0, 4) + 1)
    local page = counted_time(word, 8, 5, { 8, 64 })
    show(SFDP.PAGE, 0, 1, string.format("%s, programmed in %s, at most %s", byte_size(2 ^ bits(word, 4, 4)),
                                        duration(page), duration(page * longest)))
    show(SFDP.BYTE_PROGRAM, 1, 2, string.format("first in %s, each further in %s",
                                                duration(counted_time(word, 14, 4, { 1, 8 })),
                                                duration(counted_time(word, 19, 4, { 1, 8 }))))
    show(SFDP.CHIP_ERASE, 3, 3, duration(counted_time(word, 24, 5, { 16000, 256000, 4000000, 64000000 })))
  end,
  function(flash, _, word) flash.can_suspend = bits(word, 31, 1) == 0 end,
  function(flash, show, word)
    if not flash.can_suspend then return end
    local program = string.format("%s, resume %s", hex_opcode(bits(word, 8, 8)), hex_opcode(bits(word, 0, 8)))
    local erase = string.format("%s, resume %s", hex_opcode(bits(word, 24, 8)), hex_opcode(bits(word, 16, 8)))
    show(SFDP.SUSPEND, 0, 3, program == erase and erase or string.format("erase %s; program %s", erase, program))
  end,
  function(_, show, word)
    if bits(word, 31, 1) == 1 then return end
    local units = { 128, 1000, 8000, 64000 }
    local ns = (bits(word, 8, 5) + 1) * units[bits(word, 13, 2) + 1]
    local ready = ns % 1000 == 0 and duration(ns / 1000) or grouped(ns) .. " ns"
    show(SFDP.POWER_DOWN, 0, 3, string.format("%s, release %s, ready after %s", hex_opcode(bits(word, 23, 8)),
                                              hex_opcode(bits(word, 15, 8)), ready))
  end,
  function(_, show, word)
    show(SFDP.QUAD_ENABLE, 2, 2, QUAD_ENABLE_TEXTS[bits(word, 20, 3)] or "unknown")
  end,
  function(_, show, word)
    local resets = {}
    if bits(word, 12, 1) == 1 then resets[#resets + 1] = "66h then 99h" end
    if bits(word, 11, 1) == 1 then resets[#resets + 1] = "F0h" end
    if #resets > 0 then show(SFDP.RESET, 1, 1, table.concat(resets, " or ")) end
    local ways = {}
    for bit = 0, 6 do
      if bits(word, 24 + bit, 1) == 1 then ways[#ways + 1] = ENTER_4_BYTE_MODE_TEXTS[bit + 1] end
    end
    if #ways > 0 then show(SFDP.ENTER_4_BYTE_MODE, 3, 3, table.concat(ways, "; ")) end
  end,
  function(flash, show, word)
    fast_read(sfdp_flash(), show, bits(word, 0, 16), 0, "1-8-8", true)
    fast_read(sfdp_flash(), show, bits(word, 16, 16), 2, "1-1-8", true)
  end,
}

local FOUR_BYTE_ADDRESS_COMMANDS = {
  function(flash, show, word)
    local commands = {}
    for bit = 0, 24 do
      local opcode = COMMANDS_WITH_4_BYTE_ADDRESS[bit]
      if opcode and bits(word, bit, 1) == 1 then commands[#commands + 1] = hex_opcode(opcode) end
    end
    if #commands > 0 then show(SFDP.COMMANDS_4_BYTE, 0, 3, table.concat(commands, ", ")) end
    flash.erases_with_4_byte_address = bits(word, 9, 4)
  end,
  function(flash, show, word)
    local parts = {}
    for number = 1, 4 do
      local supported = flash.erases_with_4_byte_address and bits(flash.erases_with_4_byte_address, number - 1, 1) == 1
      if supported and flash.erases[number] then
        parts[#parts + 1] = byte_size(flash.erases[number]) .. " with " .. hex_opcode(bits(word, 8 * (number - 1), 8))
      end
    end
    if #parts > 0 then show(SFDP.ERASE_4_BYTE, 0, 3, table.concat(parts, ", ")) end
  end,
}

local function sfdp_header_word(flash, show, address)
  local _, b0, b1, b2, b3 = sfdp_word(flash, address)
  if address == 0 then
    flash.known = b0 == 0x53 and b1 == 0x46 and b2 == 0x44 and b3 == 0x50
    show(SFDP.SIGNATURE, 0, 3, flash.known and "SFDP" or "none")
  elseif flash.known then
    flash.headers_end = 16 + 8 * b2
    show(SFDP.REVISION, 0, 1, string.format("%d.%d", b1, b0))
    show(SFDP.TABLES, 2, 2, string.format("%d", b2 + 1))
  end
end

local function sfdp_table_header(flash, show, address)
  local _, id_low, minor, major, words = sfdp_word(flash, address - 4)
  local second, p0, p1, p2, id_high = sfdp_word(flash, address)
  if second == nil then return end
  local id, start = id_high * 256 + id_low, p0 + 256 * p1 + 65536 * p2
  local name = SFDP_TABLE_NAMES[id] or string.format("ID %04Xh", id)
  flash.tables[address] = { id = id, start = start, words = words }
  show(SFDP.TABLE, -4, 3, string.format("%s %d.%d, %d words at 0x%06X", name, major, minor, words, start))
end

local function sfdp_table_word(flash, show, address)
  for _, parameters in pairs(flash.tables) do
    local index = (address - parameters.start) / 4 + 1
    if index >= 1 and index <= parameters.words and index % 1 == 0 then
      local readers = parameters.id == SFDP_ID.BASIC and BASIC_PARAMETERS or
                      parameters.id == SFDP_ID.FOUR_BYTE and FOUR_BYTE_ADDRESS_COMMANDS or {}
      local word = sfdp_word(flash, address)
      if parameters.id == SFDP_ID.BASIC then flash.words[index] = word end
      if readers[index] then readers[index](flash, show, word, flash.words) end
      return
    end
  end
end

local function sfdp_word_read(flash, show, address, in_one_read)
  if address < 8 then
    sfdp_header_word(flash, show, address)
  elseif flash.headers_end and address < flash.headers_end then
    if address % 8 == 4 and in_one_read >= 8 then sfdp_table_header(flash, show, address) end
  else
    sfdp_table_word(flash, show, address)
  end
end

local SFDP_BYTES_KEPT = 65536
local SAME_CLOCKS_AS = { [0x3C] = 0x3B, [0x6C] = 0x6B, [0xBC] = 0xBB, [0xEC] = 0xEB }

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, BEGIN, PART = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.PART
  local DAMAGED, NO_MOSI, NO_MISO, AFTER_PART = sig.DAMAGED, sig.NO_MOSI, sig.NO_MISO, sig.AFTER_PART
  local IO2, IO3 = sig.IO2, sig.IO3
  local floor = math.floor
  local settle = sig.settle
  local address_bytes = sig.facts.options.address_bytes
  local began_in_4_byte_mode = address_bytes == 4
  local reset_enabled = false
  local continued
  local flash = sfdp_flash()

  local function has(flags, flag) return floor(flags / flag) % 2 == 1 end

  local s = { open = false }

  local function phases_of(c)
    local phases = {}
    local function add(kind, units)
      if units > 0 then phases[#phases + 1] = { kind = kind, units = units } end
    end
    if c.wide_address then
      local mode, dummy_clocks = 1, c.dummy_clocks
      local learned = flash.reads[SAME_CLOCKS_AS[c.opcode] or c.opcode]
      if learned then
        local mode_told = learned.mode > 0 and 1 or 0
        local dummy_told = learned.mode + learned.wait - mode_told * 8 / c.lines
        if dummy_told >= 0 and dummy_told % 2 == 0 then mode, dummy_clocks = mode_told, dummy_told end
      end
      if c.data == D_WRAP then
        add(DUMMY_CLOCKS, 8 * s.addr_bytes / c.lines)
      else
        add(ADDRESS, s.addr_bytes)
        add(MODE, mode)
        add(DUMMY_CLOCKS, dummy_clocks)
      end
    end
    add(DATA_BYTES, U32)
    return phases
  end

  local function layout()
    local c = COMMANDS[s.command + 1]
    if c.addr == A_NONE then s.addr_bytes = 0
    elseif c.addr == A_MODE then s.addr_bytes = address_bytes
    elseif c.addr == A_THREE then s.addr_bytes = 3
    else s.addr_bytes = 4 end
    s.dummy = c.dummy + ((c.longer_unique_id and address_bytes == 4) and 1 or 0)
    if c.lines == nil then return end
    local learned = not c.wide_address and flash.reads[SAME_CLOCKS_AS[c.opcode] or c.opcode]
    if learned and (learned.mode + learned.wait) % 8 == 0 then s.dummy = (learned.mode + learned.wait) / 8 end
    s.lines = c.lines
    s.wide_from = (continued and 0 or 1) + (c.wide_address and 0 or s.addr_bytes + s.dummy)
    s.phases = phases_of(c)
    s.phase = 1
    s.left = s.phases[1].units
  end

  local function begin_transfer(b, e, began_before)
    s = { open = true, began_before = began_before, no_mosi = false, begin = b, last_end = e, count = 0,
          opcode = 0, command = nil, addr_bytes = 0, dummy = 0, field_begin = 0, address = 0,
          unique = {}, no_io = false, no_io_begin = 0, no_io_end = 0, no_miso = false,
          no_miso_begin = 0, no_miso_end = 0, lines = 1, wide_from = U32, wide_bytes = 0, wide_data = 0,
          places = {}, half = nil, half_begin = 0, cut = false, mode = nil, has_part = false, part = nil }
    if began_before then continued = nil end
    if continued ~= nil then
      s.command = continued
      layout()
    end
  end

  local function no_io2_io3(b, e)
    if not s.no_io then s.no_io_begin = b end
    s.no_io = true
    s.no_io_end = e
  end

  local function not_captured(b, e)
    if not s.no_miso then s.no_miso_begin = b end
    s.no_miso = true
    s.no_miso_end = e
  end

  local function status_register(reg, value, b, e)
    local raw = reg == 1 and CLASS_STATUS1 or (reg == 2 and CLASS_STATUS2 or CLASS_STATUS3)
    emit(b, e, ROW_STATUS, raw, value)
    if reg == 1 then
      if value % 2 == 1 then emit(b, e, ROW_STATUS, CLASS_BUSY, 0) end
      if floor(value / 2) % 2 == 1 then emit(b, e, ROW_STATUS, CLASS_WEL, 0) end
    elseif reg == 2 then
      if floor(value / 2) % 2 == 1 then emit(b, e, ROW_STATUS, CLASS_QE, 0) end
      if floor(value / 128) % 2 == 1 then emit(b, e, ROW_STATUS, CLASS_SUS, 0) end
    end
  end

  local function sfdp_byte(d, b, e, byte)
    local address = s.address + d
    if address >= SFDP_BYTES_KEPT then return end
    flash.bytes[address] = byte
    s.places[address] = { b, e }
    if address % 4 ~= 3 or d < 3 then return end
    local word = address - 3
    sfdp_word_read(flash, function(cls, first, last, text)
      emit(s.places[word + first][1], s.places[word + last][2], ROW_SFDP, cls, { text:byte(1, -1) })
    end, word, d + 1)
    if flash.only_4_byte_addresses then address_bytes = 4 end
  end

  local function data_byte(c, d, b, e, mosi, miso, has_miso)
    if READS[c.data] and not has_miso then
      not_captured(b, e)
      return
    end
    local kind = c.data
    if kind == D_NONE then return
    elseif kind == D_WRAP then
      if d == 0 then emit(b, e, ROW_FIELDS, CLASS_WRAP, mosi) end
    elseif kind == D_MOSI_BYTES then emit(b, e, ROW_FIELDS, CLASS_DATA_BYTE, mosi)
    elseif kind == D_MISO_BYTES then emit(b, e, ROW_FIELDS, CLASS_DATA_BYTE, miso)
    elseif kind == D_SFDP then
      emit(b, e, ROW_FIELDS, CLASS_DATA_BYTE, miso)
      sfdp_byte(d, b, e, miso)
    elseif kind == D_READ_STATUS then status_register(c.reg, miso, b, e)
    elseif kind == D_WRITE_STATUS then
      local last = c.reg == 1 and 2 or c.reg
      if c.reg + d <= last then
        status_register(c.reg + d, mosi, b, e)
      else
        emit(b, e, ROW_FIELDS, CLASS_DATA_BYTE, mosi)
      end
    elseif kind == D_JEDEC then
      if d < 3 then
        local cls = d == 0 and CLASS_MANUFACTURER or (d == 1 and CLASS_MEMORY_TYPE or CLASS_CAPACITY)
        emit(b, e, ROW_FIELDS, cls, miso)
      end
    elseif kind == D_MFR_DEVICE then
      emit(b, e, ROW_FIELDS, (s.address + d) % 2 == 0 and CLASS_MANUFACTURER or CLASS_DEVICE_ID, miso)
    elseif kind == D_DEVICE_ID then emit(b, e, ROW_FIELDS, CLASS_DEVICE_ID, miso)
    elseif kind == D_UNIQUE_ID then
      if d >= 8 then return end
      if d == 0 then s.field_begin = b end
      s.unique[d + 1] = miso
      if d == 7 then emit(s.field_begin, e, ROW_FIELDS, CLASS_UNIQUE_ID, s.unique) end
    end
  end

  local function next_phase()
    s.phase = s.phase + 1
    s.left = s.phases[s.phase].units
  end

  local function wide_byte(b, e, byte)
    local kind = s.phases[s.phase].kind
    s.wide_bytes = s.wide_bytes + 1
    if kind == DATA_BYTES then
      data_byte(COMMANDS[s.command + 1], s.wide_data, b, e, byte, byte, true)
      s.wide_data = s.wide_data + 1
      return
    end
    if kind == ADDRESS then
      if s.left == s.addr_bytes then s.field_begin = b end
      s.address = s.address * 256 + byte
      if s.left == 1 then
        emit(s.field_begin, e, ROW_FIELDS, s.addr_bytes == 4 and CLASS_ADDRESS4 or CLASS_ADDRESS3, s.address)
      end
    else
      s.mode = byte
      emit(b, e, ROW_FIELDS, CLASS_MODE, byte)
    end
    s.left = s.left - 1
    if s.left == 0 then next_phase() end
  end

  local function two_clocks(b, e, io0, io1, io2, io3)
    local phase = s.phases[s.phase]
    if phase.kind == DUMMY_CLOCKS then
      if s.left == phase.units then s.field_begin = b end
      s.left = s.left - 2
      if s.left == 0 then
        emit(s.field_begin, e, ROW_FIELDS, CLASS_DUMMY_CLOCKS, phase.units)
        next_phase()
      end
    elseif s.lines == 4 then
      wide_byte(b, e, QUAD_BITS[io0] + 2 * QUAD_BITS[io1] + 4 * QUAD_BITS[io2] + 8 * QUAD_BITS[io3])
    elseif s.half == nil then
      s.half = DUAL_BITS[io0] + 2 * DUAL_BITS[io1]
      s.half_begin = b
    else
      local byte = 16 * s.half + DUAL_BITS[io0] + 2 * DUAL_BITS[io1]
      s.half = nil
      wide_byte(s.half_begin, e, byte)
    end
  end

  local function wide_part(b, e, value, flags, clocks)
    if has(flags, NO_MISO) or has(flags, NO_MOSI) then
      not_captured(b, e)
      return
    end
    if s.lines == 4 and not (has(flags, IO2) and has(flags, IO3)) then
      no_io2_io3(b, e)
      return
    end
    local io0, io2 = value % 256, floor(value / 256) % 256
    local io1, io3 = floor(value / U32) % 256, floor(value / U32 / 256) % 256
    local offsets = floor(flags / 256)
    local length = e - b
    local unit = 1
    while length >= 256 * unit do unit = 2 * unit end
    local from, place = b, 64
    for clock = 0, clocks - 2, 2 do
      local to = e
      if clock + 2 < clocks then
        local offset = offsets % 256
        offsets = floor(offsets / 256)
        to = b + (offset == 0 and floor((length - 1) * (clock + 2) / (clocks - 1)) or offset * unit)
      end
      two_clocks(from, to, floor(io0 / place) % 4, floor(io1 / place) % 4, floor(io2 / place) % 4,
                 floor(io3 / place) % 4)
      from, place = to, place / 4
    end
    if clocks % 2 == 1 then s.cut = true end
  end

  local function data(b, e, value, flags)
    if not s.open then begin_transfer(b, e, true) end
    s.last_end = e
    if has(flags, DAMAGED) then emit(b, e, ROW_ERRORS, CLASS_DAMAGED, 0) end
    local k = s.count
    s.count = s.count + 1
    if s.began_before or s.no_mosi then return end
    if k == 0 and has(flags, NO_MOSI) then
      s.no_mosi = true
      return
    end
    if k >= s.wide_from then
      wide_part(b, e, value, flags, 8)
      return
    end
    local mosi = value % 256
    local miso = floor(value / U32) % 256
    local has_miso = not has(flags, NO_MISO)

    if k == 0 then
      emit(b, e, ROW_FIELDS, CLASS_OPCODE, mosi)
      s.opcode = mosi
      s.command = BY_OPCODE[mosi]
      if s.command ~= nil then layout() end
      return
    end
    if s.command == nil then return end
    local c = COMMANDS[s.command + 1]
    if k < 1 + s.addr_bytes then
      if k == 1 then s.field_begin = b end
      s.address = s.address * 256 + mosi
      if k == s.addr_bytes then
        emit(s.field_begin, e, ROW_FIELDS, s.addr_bytes == 4 and CLASS_ADDRESS4 or CLASS_ADDRESS3, s.address)
      end
      return
    end
    if k < 1 + s.addr_bytes + s.dummy then
      if k == 1 + s.addr_bytes then s.field_begin = b end
      if k == s.addr_bytes + s.dummy then emit(s.field_begin, e, ROW_FIELDS, CLASS_DUMMY, s.dummy) end
      return
    end
    data_byte(c, k - (1 + s.addr_bytes + s.dummy), b, e, mosi, miso, has_miso)
  end

  local function last_part(since_last_clock)
    local b, e, value, flags = s.part.b, s.part.e - since_last_clock, s.part.value, s.part.flags
    if s.began_before or s.no_mosi or s.count < s.wide_from then return end
    s.has_part = true
    s.last_end = e
    wide_part(b, e, value, flags, floor(value / 65536) % 256)
  end

  local function needed_and_got(c)
    if s.lines == 1 then
      if c.opcode_alone_ok and s.count == 1 then return 1, 1 end
      return 1 + s.addr_bytes + s.dummy + c.min_data, s.count
    end
    if s.no_io or s.no_miso then return s.wide_from, s.wide_from end
    local wide = 0
    for _, phase in ipairs(s.phases) do
      if phase.kind == ADDRESS or phase.kind == MODE then wide = wide + phase.units end
    end
    return s.wide_from + wide + c.min_data, math.min(s.count, s.wide_from) + s.wide_bytes
  end

  local function next_has_no_opcode(c)
    if s.no_io or s.no_miso or not c.may_continue then return false end
    if s.mode == nil then return continued ~= nil end
    return floor(s.mode / 16) % 4 == 2
  end

  local function finish(e)
    local resets = reset_enabled and s.opcode == 0x99
    reset_enabled = s.opcode == 0x66
    if s.began_before then
      emit(s.begin, e, ROW_ERRORS, CLASS_BEGAN_BEFORE, 0)
      return
    end
    if s.no_mosi then
      emit(s.begin, e, ROW_ERRORS, CLASS_NOT_CAPTURED, 0)
      return
    end
    if s.command == nil then
      emit(s.begin, e, ROW_ERRORS, CLASS_UNKNOWN_OPCODE, s.opcode)
      return
    end
    local c = COMMANDS[s.command + 1]
    emit(s.begin, e, ROW_COMMANDS, CLASS_FIRST_COMMAND + s.command, 0)
    local needed, got = needed_and_got(c)
    if got < needed then emit(s.begin, e, ROW_ERRORS, CLASS_INCOMPLETE, got + needed * U32) end
    if s.no_io then emit(s.no_io_begin, s.no_io_end, ROW_ERRORS, CLASS_NO_IO2_IO3, 0) end
    if s.no_miso then emit(s.no_miso_begin, s.no_miso_end, ROW_ERRORS, CLASS_NOT_CAPTURED, 0) end
    continued = next_has_no_opcode(c) and s.command or nil
    if c.opcode == 0xB7 then address_bytes = 4 end
    if c.opcode == 0xE9 then address_bytes = 3 end
    local may_power_up_in_4_byte_mode = began_in_4_byte_mode
    if resets and not may_power_up_in_4_byte_mode then address_bytes = 3 end
  end

  local function ends_with_whole_byte(flags)
    if not has(flags, AFTER_PART) or s.count < s.wide_from then return false end
    if s.no_io or s.no_miso then return true end
    local phase = s.phases[s.phase]
    local inside_dummy = phase.kind == DUMMY_CLOCKS and s.left < phase.units
    return not s.cut and s.half == nil and not inside_dummy
  end

  local function end_transfer(b, e, flags, since_last_clock)
    if s.part ~= nil then last_part(since_last_clock or 0) end
    local stop = b ~= nil and e or s.last_end
    if s.count > 0 or s.has_part or s.began_before then finish(stop) end
    if b ~= nil and has(flags, DAMAGED) and not ends_with_whole_byte(flags) then
      emit(b, e, ROW_ERRORS, CLASS_DAMAGED, 0)
    end
    s.open = false
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    local watermark = s.open and s.begin or b
    settle(watermark)
    if kind == BEGIN then
      if s.open then end_transfer(nil) end
      begin_transfer(b, e, has(flags, DAMAGED))
    elseif kind == DATA then
      data(b, e, value, flags)
    elseif kind == PART then
      if s.open then s.part = { b = b, e = e, value = value, flags = flags } end
    elseif kind == BOUNDARY then
      if s.open then end_transfer(b, e, flags, value) end
    end
  end
  if s.open then end_transfer(nil) end
end

local IN_COMMANDS, IN_FIELDS, IN_STATUS, IN_ERRORS = { ROW_COMMANDS }, { ROW_FIELDS }, { ROW_STATUS }, { ROW_ERRORS }

local classes = {
  { id = CLASS_OPCODE, name = "Opcode", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
  { id = CLASS_ADDRESS3, name = "Address", format = "hex", hex_digits = 6, role = "control", rows = IN_FIELDS },
  { id = CLASS_ADDRESS4, name = "Address", format = "hex", hex_digits = 8, role = "control", rows = IN_FIELDS },
  { id = CLASS_DUMMY, name = "Dummy", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS_DATA_BYTE, name = "Data byte", format = "hex", hex_digits = 2, role = "data", rows = IN_FIELDS },
  { id = CLASS_MANUFACTURER, name = "Manufacturer", format = "hex", hex_digits = 2, role = "control",
      rows = IN_FIELDS },
  { id = CLASS_MEMORY_TYPE, name = "Memory type", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
  { id = CLASS_CAPACITY, name = "Capacity", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
  { id = CLASS_DEVICE_ID, name = "Device ID", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
  { id = CLASS_UNIQUE_ID, name = "Unique ID", format = "bytes", role = "control", rows = IN_FIELDS },
  { id = CLASS_STATUS1, name = "Status register 1", format = "hex", hex_digits = 2, role = "control",
      rows = IN_STATUS },
  { id = CLASS_STATUS2, name = "Status register 2", format = "hex", hex_digits = 2, role = "control",
      rows = IN_STATUS },
  { id = CLASS_STATUS3, name = "Status register 3", format = "hex", hex_digits = 2, role = "control",
      rows = IN_STATUS },
  { id = CLASS_BUSY, name = "BUSY", role = "info", rows = IN_STATUS },
  { id = CLASS_WEL, name = "WEL", role = "info", rows = IN_STATUS },
  { id = CLASS_QE, name = "QE", role = "info", rows = IN_STATUS },
  { id = CLASS_SUS, name = "SUS", role = "info", rows = IN_STATUS },
  { id = CLASS_UNKNOWN_OPCODE, name = "Unknown opcode", format = "hex", hex_digits = 2, role = "info",
      rows = IN_ERRORS },
  { id = CLASS_INCOMPLETE, name = "Incomplete command", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
  { id = CLASS_NO_IO2_IO3, name = "IO2 and IO3 not captured", role = "info", rows = IN_ERRORS },
  { id = CLASS_BEGAN_BEFORE, name = "Began before capture", role = "error", rows = IN_ERRORS },
  { id = CLASS_DAMAGED, name = "Damaged", role = "error", rows = IN_ERRORS },
  { id = CLASS_NOT_CAPTURED, name = "Data not captured", role = "error", rows = IN_ERRORS },
  { id = CLASS_MODE, name = "Mode", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
  { id = CLASS_DUMMY_CLOCKS, name = "Dummy clocks", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS_WRAP, name = "Wrap", format = "hex", hex_digits = 2, role = "control", rows = IN_FIELDS },
}
local SFDP_NAMES = {
  [SFDP.SIGNATURE] = "Signature", [SFDP.REVISION] = "SFDP revision", [SFDP.TABLES] = "Parameter tables",
  [SFDP.TABLE] = "Table", [SFDP.ERASE_4KB] = "4 KB erase", [SFDP.ADDRESS_BYTES] = "Address bytes",
  [SFDP.SIZE] = "Size", [SFDP.FAST_READ] = "Fast read", [SFDP.ERASE] = "Erase", [SFDP.ERASE_TIMES] = "Erase times",
  [SFDP.PAGE] = "Page", [SFDP.BYTE_PROGRAM] = "Byte program", [SFDP.CHIP_ERASE] = "Chip erase time",
  [SFDP.SUSPEND] = "Suspend", [SFDP.POWER_DOWN] = "Deep power-down", [SFDP.QUAD_ENABLE] = "Quad enable",
  [SFDP.RESET] = "Reset sequence", [SFDP.ENTER_4_BYTE_MODE] = "4-byte mode",
  [SFDP.COMMANDS_4_BYTE] = "4-byte address commands", [SFDP.ERASE_4_BYTE] = "4-byte address erase",
}
for id = SFDP.SIGNATURE, SFDP.ERASE_4_BYTE do
  classes[#classes + 1] = { id = id, name = SFDP_NAMES[id], format = "text", role = "info", rows = { ROW_SFDP } }
end
for i, c in ipairs(COMMANDS) do
  classes[#classes + 1] = { id = CLASS_FIRST_COMMAND + i - 1, name = c.name, role = "control", rows = IN_COMMANDS }
end

decoder {
  name = "spi_nor_flash",
  display = "SPI NOR flash",
  version = "0.6.0",
  protocols = { "spi" },
  inputs = {
    { name = "in", description = "SPI transfers", type = "spi-transfers", width = 8,
      display = "Input" },
  },
  options = {
    { name = "address_bytes", description = "address bytes at start of capture (B7h/E9h switch it)",
      type = "integer", default_value = 3, allowed_values = { 3, 4 }, display = "Address bytes" },
  },
  classes = classes,
  rows = {
    { id = ROW_COMMANDS, name = "Commands" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_STATUS, name = "Status bits" }, { id = ROW_SFDP, name = "SFDP" }, { id = ROW_ERRORS, name = "Errors" },
  },
  told_late_rows = { ROW_ERRORS },
  late_samples = function(facts) return math.floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_WORD) end,
  decode = decode,
}
