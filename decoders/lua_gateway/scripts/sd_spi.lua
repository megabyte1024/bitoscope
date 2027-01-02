-- SPDX-License-Identifier: MIT

local ROW_COMMANDS, ROW_RESPONSES, ROW_FIELDS, ROW_DATA, ROW_BUSY, ROW_ERRORS = 0, 1, 2, 3, 4, 5

local CLASS = {
  INDEX = 0, ARGUMENT = 1, CRC7 = 2, START_TOKEN = 3, STOP_TOKEN = 4, ERROR_TOKEN = 5, BLOCK = 6,
  ACCEPTED = 7, REJECTED_CRC = 8, REJECTED_WRITE = 9, BUSY = 10, R1 = 11, R1B = 12, R2 = 13, R3 = 14, R7 = 15,
  WRONG_CRC7 = 16, WRONG_CRC16 = 17, NO_RESPONSE = 18, DATA_ERROR = 19, BLOCK_CUT = 20,
  NO_MOSI = 21, NO_MISO = 22,
  FIRST_COMMAND = 64, FIRST_APP_COMMAND = 128,
}

local TOKEN_START, TOKEN_START_MULTIPLE, TOKEN_STOP = 0xFE, 0xFC, 0xFD
local R1_IDLE, R1_REFUSED, R1_ERRORS = 0x01, 0x0C, 0x7E
local GO_IDLE_STATE, SEND_IF_COND, STOP_TRANSMISSION, SET_BLOCKLEN, APP_CMD = 0, 8, 12, 16, 55
local READ_OCR, CRC_ON_OFF = 58, 59
local NCR_BYTES = 8
local MEMORY_BLOCK, LARGEST_BLOCK = 512, 2048
local SECONDS_OF_BUSY_PIECE = 0.1

local RESPONSE_BYTES_BEHIND_R1 = { [CLASS.R2] = 1, [CLASS.R3] = 4, [CLASS.R7] = 4 }

local function read(bytes, multiple) return { write = false, multiple = multiple or false, bytes = bytes } end
local function write(bytes, multiple) return { write = true, multiple = multiple or false, bytes = bytes } end

local COMMANDS = {
  [0] = { "GO_IDLE_STATE" },
  [1] = { "SEND_OP_COND" },
  [6] = { "SWITCH_FUNC", data = read(64) },
  [8] = { "SEND_IF_COND", response = CLASS.R7 },
  [9] = { "SEND_CSD", data = read(16) },
  [10] = { "SEND_CID", data = read(16) },
  [12] = { "STOP_TRANSMISSION", response = CLASS.R1B },
  [13] = { "SEND_STATUS", response = CLASS.R2 },
  [16] = { "SET_BLOCKLEN" },
  [17] = { "READ_SINGLE_BLOCK", data = read("memory") },
  [18] = { "READ_MULTIPLE_BLOCK", data = read("memory", true) },
  [24] = { "WRITE_BLOCK", data = write("memory") },
  [25] = { "WRITE_MULTIPLE_BLOCK", data = write("memory", true) },
  [27] = { "PROGRAM_CSD", data = write(16) },
  [28] = { "SET_WRITE_PROT", response = CLASS.R1B },
  [29] = { "CLR_WRITE_PROT", response = CLASS.R1B },
  [30] = { "SEND_WRITE_PROT", data = read(4) },
  [32] = { "ERASE_WR_BLK_START" },
  [33] = { "ERASE_WR_BLK_END" },
  [38] = { "ERASE", response = CLASS.R1B },
  [42] = { "LOCK_UNLOCK", data = write("set") },
  [48] = { "READ_EXTR_SINGLE", data = read(512) },
  [49] = { "WRITE_EXTR_SINGLE", data = write(512) },
  [55] = { "APP_CMD" },
  [56] = { "GEN_CMD", data = "by argument" },
  [58] = { "READ_OCR", response = CLASS.R3 },
  [59] = { "CRC_ON_OFF" },
}

local APP_COMMANDS = {
  [6] = { "SET_BUS_WIDTH" },
  [13] = { "SD_STATUS", response = CLASS.R2, data = read(64) },
  [22] = { "SEND_NUM_WR_BLOCKS", data = read(4) },
  [23] = { "SET_WR_BLK_ERASE_COUNT" },
  [41] = { "SD_SEND_OP_COND" },
  [42] = { "SET_CLR_CARD_DETECT" },
  [51] = { "SEND_SCR", data = read(8) },
}

local R1_BITS = { "in idle state", "erase reset", "illegal command", "CRC error", "erase sequence error",
                  "address error", "parameter error" }
local R2_BITS = { "card locked", "WP erase skip or lock failed", "error", "CC error", "card ECC failed", "WP violation",
                  "erase param", "out of range or CSD overwrite" }
local ERROR_TOKEN_BITS = { "error", "CC error", "card ECC failed", "out of range" }

local DATA_RESPONSES = { [2] = CLASS.ACCEPTED, [5] = CLASS.REJECTED_CRC, [6] = CLASS.REJECTED_WRITE }

local band, bor, bxor, lshift, rshift = bit.band, bit.bor, bit.bxor, bit.lshift, bit.rshift
local floor, format, byte, concat = math.floor, string.format, string.byte, table.concat

local function has(flags, flag) return band(flags, flag) ~= 0 end

local function text_value(text)
  local value = {}
  for i = 1, #text do value[i] = byte(text, i) end
  return value
end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function bit_names(value, names, into)
  for i, name in ipairs(names) do
    if band(value, lshift(1, i - 1)) ~= 0 then into[#into + 1] = name end
  end
  return into
end

local function or_ready(names) return #names > 0 and concat(names, ", ") or "ready" end

local function crc7(bytes, count)
  local crc = 0
  for i = 1, count do
    for place = 7, 0, -1 do
      local feedback = band(bxor(rshift(crc, 6), rshift(bytes[i], place)), 1)
      crc = bxor(band(lshift(crc, 1), 0x7F), feedback * 0x09)
    end
  end
  return crc
end

local function crc16(crc, value)
  local x = bxor(rshift(crc, 8), value)
  x = bxor(x, rshift(x, 4))
  return band(bxor(lshift(crc, 8), lshift(x, 12), lshift(x, 5), x), 0xFFFF)
end

local function block_text(bytes)
  local parts = { grouped(#bytes) .. (#bytes == 1 and " byte:" or " bytes:") }
  for i = 1, #bytes do parts[i + 1] = format(" %02X", bytes[i]) end
  return concat(parts)
end

local RESPONSE_TEXTS = {
  [CLASS.R1] = function(r1) return or_ready(bit_names(r1, R1_BITS, {})) end,
  [CLASS.R2] = function(r1, rest) return or_ready(bit_names(rest[1], R2_BITS, bit_names(r1, R1_BITS, {}))) end,
  [CLASS.R3] = function(r1, rest)
    local ocr = rest[1] * 0x1000000 + rest[2] * 0x10000 + rest[3] * 0x100 + rest[4]
    local state = "powering up"
    if rest[1] >= 0x80 then state = band(rest[1], 0x40) ~= 0 and "powered up, high capacity" or "powered up" end
    return format("%s, OCR 0x%08X, %s", or_ready(bit_names(r1, R1_BITS, {})), ocr, state)
  end,
  [CLASS.R7] = function(r1, rest)
    local voltage = band(rest[3], 0x0F)
    return format("%s, voltage %s, check pattern 0x%02X", or_ready(bit_names(r1, R1_BITS, {})),
                  voltage == 1 and "2.7-3.6 V" or format("0x%X", voltage), rest[4])
  end,
}
RESPONSE_TEXTS[CLASS.R1B] = RESPONSE_TEXTS[CLASS.R1]

local function decode(sig, emit, out)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, BEGIN = sig.DATA, sig.BOUNDARY, sig.BEGIN
  local DAMAGED, AFTER_PART, NO_MOSI, NO_MISO = sig.DAMAGED, sig.AFTER_PART, sig.NO_MOSI, sig.NO_MISO
  local put = out.blocks
  local busy_piece = floor(sig.facts.sample_rate_millihertz / 1000 * SECONDS_OF_BUSY_PIECE)

  local card = {}
  local synced, skipping, previous_mosi = true, false, 0xFF
  local command, response, pending, block, data_response_waited
  local may_become_busy, busy, stop_byte_due = false, false, false
  local busy_begin, busy_end
  local missing_line_told = false

  local function reset_card() card = { crc_on = false, high_capacity = nil, set_length = nil, app_next = false } end
  reset_card()

  local function show_busy(e)
    if busy_begin then emit(busy_begin, e, ROW_BUSY, CLASS.BUSY) end
    busy_begin = nil
  end

  local function end_busy(e)
    show_busy(e)
    busy, may_become_busy = false, false
  end

  local function busy_byte(b, e, miso)
    if not (busy or may_become_busy) then return false end
    if miso == 0 then
      busy_begin, busy_end, busy = busy_begin or b, e, true
      if e - busy_begin >= busy_piece then show_busy(e) end
      return true
    end
    if not busy then return false end
    end_busy(e)
    return true
  end

  local function close_block(b, e, damaged)
    if put then put(b, e, BOUNDARY, 0, damaged and DAMAGED or 0) end
    block = nil
  end

  local function block_complete(b, e)
    local wrong = block.crc ~= block.crc_high * 256 + block.crc_low and (not block.write or card.crc_on)
    emit(block.begin, e, ROW_DATA, CLASS.BLOCK, text_value(block_text(block.bytes)))
    if wrong then emit(block.crc_begin, e, ROW_ERRORS, CLASS.WRONG_CRC16) end
    if block.write then
      data_response_waited = 0
    elseif not pending.multiple then
      pending = nil
    end
    close_block(b, e, wrong)
  end

  local function block_byte(b, e, value)
    local count = #block.bytes
    if count < block.length then
      block.bytes[count + 1] = value
      block.crc = crc16(block.crc, value)
      if put then put(b, e, DATA, value, 0) end
    elseif block.crc_high == nil then
      block.crc_high, block.crc_begin = value, b
    else
      block.crc_low = value
      block_complete(b, e)
    end
  end

  local function start_block(b, e, token)
    emit(b, e, ROW_FIELDS, CLASS.START_TOKEN, token)
    may_become_busy = false
    block = { write = pending.write, begin = b, length = pending.length, bytes = {}, crc = 0 }
    if put then put(b, e, BEGIN, pending.write and 1 or 0, 0) end
  end

  local function block_length(bytes)
    if bytes == "memory" then
      return card.high_capacity and MEMORY_BLOCK or card.set_length or MEMORY_BLOCK
    elseif bytes == "set" then
      return card.set_length or MEMORY_BLOCK
    end
    return bytes
  end

  local function data_of(c)
    local data = c.known.data
    if data == "by argument" then
      local bytes = card.high_capacity and MEMORY_BLOCK or "set"
      data = c.argument % 2 == 1 and read(bytes) or write(bytes)
    end
    if data then return { write = data.write, multiple = data.multiple, length = block_length(data.bytes) } end
  end

  local function apply(c, r1, rest)
    local refused = band(r1, R1_REFUSED) ~= 0
    local failed = band(r1, R1_ERRORS) ~= 0
    if c.response == CLASS.R1B and not refused then may_become_busy = true end
    if c.app then
      if not failed then pending = data_of(c) end
      return
    end
    if c.index == APP_CMD then card.app_next = not refused end
    if failed then return end
    if c.index == GO_IDLE_STATE then
      reset_card()
    elseif c.index == CRC_ON_OFF then
      card.crc_on = c.argument % 2 == 1
    elseif c.index == SET_BLOCKLEN then
      if c.argument >= 1 and c.argument <= LARGEST_BLOCK then card.set_length = c.argument end
    elseif c.index == READ_OCR and rest[1] >= 0x80 then
      card.high_capacity = band(rest[1], 0x40) ~= 0
    end
    pending = data_of(c)
  end

  local function response_byte(b, e, miso)
    local r = response
    if r.class then
      r.rest[#r.rest + 1] = miso
    elseif r.stuff_due then
      r.stuff_due = false
      return
    elseif miso >= 0x80 then
      r.begin = r.begin or b
      r.waited = r.waited + 1
      if r.waited > NCR_BYTES then
        emit(r.begin, e, ROW_ERRORS, CLASS.NO_RESPONSE, text_value(r.command.short_name))
        response = nil
      end
      return
    else
      r.r1, r.begin = miso, b
      r.class = band(miso, R1_REFUSED) ~= 0 and CLASS.R1 or r.command.response
    end
    if #r.rest < (RESPONSE_BYTES_BEHIND_R1[r.class] or 0) then return end
    response = nil
    emit(r.begin, e, ROW_RESPONSES, r.class, text_value(RESPONSE_TEXTS[r.class](r.r1, r.rest)))
    apply(r.command, r.r1, r.rest)
  end

  local function data_response_byte(b, e, miso)
    if miso == 0xFF then
      data_response_waited = data_response_waited + 1
      if data_response_waited <= NCR_BYTES then return end
    end
    data_response_waited = nil
    local cls = band(miso, 0x11) == 0x01 and DATA_RESPONSES[band(rshift(miso, 1), 7)]
    if cls then
      emit(b, e, ROW_DATA, cls)
      if cls ~= CLASS.ACCEPTED then emit(b, e, ROW_ERRORS, cls) end
      may_become_busy = true
    end
    if not (pending and pending.multiple) then pending = nil end
  end

  local function read_token_byte(b, e, miso)
    if miso == TOKEN_START then
      start_block(b, e, miso)
    elseif miso >= 1 and miso <= 0x0F then
      emit(b, e, ROW_FIELDS, CLASS.ERROR_TOKEN, miso)
      emit(b, e, ROW_ERRORS, CLASS.DATA_ERROR, text_value(concat(bit_names(miso, ERROR_TOKEN_BITS, {}), ", ")))
      pending = nil
    end
  end

  local function card_byte(b, e, miso)
    if busy_byte(b, e, miso) then return end
    if block then
      if not block.write then block_byte(b, e, miso) end
    elseif command then
      return
    elseif data_response_waited then
      data_response_byte(b, e, miso)
    elseif response then
      response_byte(b, e, miso)
    elseif pending and not pending.write then
      read_token_byte(b, e, miso)
    end
  end

  local function argument_of(bytes)
    return bytes[2] * 0x1000000 + bytes[3] * 0x10000 + bytes[4] * 0x100 + bytes[5]
  end

  local function finish_command()
    local c = command
    command = nil
    local bytes, begins, ends = c.bytes, c.begins, c.ends
    local right_crc = crc7(bytes, 5) == rshift(bytes[6], 1)
    c.index = bytes[1] - 0x40
    local proves_byte_alignment = right_crc and (COMMANDS[c.index] or APP_COMMANDS[c.index]) ~= nil
    if bytes[6] % 2 == 0 or not (synced or proves_byte_alignment) then return end
    synced = true
    c.argument = argument_of(bytes)
    local known = card.app_next and APP_COMMANDS[c.index]
    c.app = known ~= nil and known ~= false
    known = known or COMMANDS[c.index] or {}
    card.app_next = false
    c.known, c.response = known, known.response or CLASS.R1
    c.short_name = (c.app and "ACMD" or "CMD") .. c.index

    local b, e = begins[1], ends[6]
    emit(b, e, ROW_COMMANDS, (c.app and CLASS.FIRST_APP_COMMAND or CLASS.FIRST_COMMAND) + c.index, c.argument)
    emit(begins[6], e, ROW_FIELDS, CLASS.CRC7, rshift(bytes[6], 1))
    local always_checked = not c.app and (c.index == GO_IDLE_STATE or c.index == SEND_IF_COND)
    if not right_crc and (card.crc_on or always_checked) then emit(begins[6], e, ROW_ERRORS, CLASS.WRONG_CRC7) end

    if block then close_block(begins[6], e, true) end
    if c.index == GO_IDLE_STATE then end_busy(e) end
    pending = nil
    response = { command = c, waited = 0, rest = {}, stuff_due = c.index == STOP_TRANSMISSION }
  end

  local function may_start_command(mosi)
    if band(mosi, 0xC0) ~= 0x40 then return false end
    if not synced then return previous_mosi == 0xFF end
    return not block or mosi == 0x40 + GO_IDLE_STATE or mosi == 0x40 + STOP_TRANSMISSION
  end

  local function host_token(b, e, mosi)
    local is_token = mosi == TOKEN_START or mosi == TOKEN_START_MULTIPLE or mosi == TOKEN_STOP
    if not is_token then return end
    if pending and pending.write and not data_response_waited then
      if mosi == (pending.multiple and TOKEN_START_MULTIPLE or TOKEN_START) then
        start_block(b, e, mosi)
      elseif mosi == TOKEN_STOP and pending.multiple then
        emit(b, e, ROW_FIELDS, CLASS.STOP_TOKEN)
        pending, may_become_busy, stop_byte_due = nil, false, true
      end
    elseif synced and previous_mosi == 0xFF and not block and not (pending and pending.write) then
      skipping, pending = true, nil
    end
  end

  local function host_byte(b, e, mosi)
    if block and block.write then
      block_byte(b, e, mosi)
    elseif command then
      local n = #command.bytes + 1
      command.bytes[n], command.begins[n], command.ends[n] = mosi, b, e
      if n == 5 and command.fields_shown then
        emit(command.begins[2], e, ROW_FIELDS, CLASS.ARGUMENT, argument_of(command.bytes))
      end
      if n == 6 then finish_command() end
    elseif may_start_command(mosi) then
      command = { bytes = { mosi }, begins = { b }, ends = { e }, fields_shown = synced }
      if synced then emit(b, e, ROW_FIELDS, CLASS.INDEX, mosi - 0x40) end
      response, data_response_waited, may_become_busy = nil, nil, false
    else
      host_token(b, e, mosi)
    end
  end

  local function data(b, e, value, flags)
    if has(flags, bor(NO_MOSI, NO_MISO)) then
      if not missing_line_told then emit(b, e, ROW_ERRORS, has(flags, NO_MOSI) and CLASS.NO_MOSI or CLASS.NO_MISO) end
      missing_line_told = true
      return
    end
    if skipping then return end
    local mosi, miso = value % 256, floor(value / 0x100000000) % 256
    if stop_byte_due then
      stop_byte_due, may_become_busy = false, true
    else
      card_byte(b, e, miso)
    end
    host_byte(b, e, mosi)
    previous_mosi = mosi
  end

  local function end_transfer(b, e, flags)
    local capture_ended = has(flags, DAMAGED) and not has(flags, AFTER_PART)
    if block then
      if not capture_ended then emit(block.begin, e, ROW_ERRORS, CLASS.BLOCK_CUT) end
      close_block(b, e, true)
      pending = nil
    end
    show_busy(capture_ended and busy_end or e)
    may_become_busy = may_become_busy or stop_byte_due
    command, response, data_response_waited, stop_byte_due, skipping = nil, nil, nil, false, false
  end

  local last_begin, last_end
  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    last_begin, last_end = b, e
    if kind == BEGIN then
      synced = not has(flags, DAMAGED)
      previous_mosi = synced and 0xFF or nil
    elseif kind == DATA then
      data(b, e, value, flags)
    elseif kind == BOUNDARY then
      end_transfer(b, e, flags)
    end
    local open_since = b
    if command then open_since = math.min(open_since, command.begins[1]) end
    if response and response.begin then open_since = math.min(open_since, response.begin) end
    if block then open_since = math.min(open_since, block.begin) end
    if busy_begin then open_since = math.min(open_since, busy_begin) end
    sig.settle(open_since)
  end
  if block then close_block(last_begin, last_end, true) end
  show_busy(busy_end)
end

local IN_COMMANDS, IN_RESPONSES, IN_FIELDS = { ROW_COMMANDS }, { ROW_RESPONSES }, { ROW_FIELDS }
local IN_DATA, IN_ERRORS, IN_DATA_AND_ERRORS = { ROW_DATA }, { ROW_ERRORS }, { ROW_DATA, ROW_ERRORS }

local function classes()
  local all = {
    { id = CLASS.INDEX, name = "Index", format = "decimal", role = "control", rows = IN_FIELDS },
    { id = CLASS.ARGUMENT, name = "Argument", format = "hex", hex_digits = 8, role = "data", rows = IN_FIELDS },
    { id = CLASS.CRC7, name = "CRC7", format = "hex", hex_digits = 2, role = "info", rows = IN_FIELDS },
    { id = CLASS.START_TOKEN, name = "Start token", format = "hex", hex_digits = 2, role = "start", rows = IN_FIELDS },
    { id = CLASS.STOP_TOKEN, name = "Stop Tran token", role = "control", rows = IN_FIELDS },
    { id = CLASS.ERROR_TOKEN, name = "Error token", format = "hex", hex_digits = 2, role = "error", rows = IN_FIELDS },
    { id = CLASS.BLOCK, name = "", format = "text", role = "data", rows = IN_DATA },
    { id = CLASS.ACCEPTED, name = "Data accepted", role = "ok", rows = IN_DATA },
    { id = CLASS.REJECTED_CRC, name = "Data rejected: CRC error", role = "error", rows = IN_DATA_AND_ERRORS },
    { id = CLASS.REJECTED_WRITE, name = "Data rejected: write error", role = "error", rows = IN_DATA_AND_ERRORS },
    { id = CLASS.BUSY, name = "Busy", role = "info", rows = { ROW_BUSY } },
    { id = CLASS.R1, name = "R1", format = "text", role = "control", rows = IN_RESPONSES },
    { id = CLASS.R1B, name = "R1b", format = "text", role = "control", rows = IN_RESPONSES },
    { id = CLASS.R2, name = "R2", format = "text", role = "control", rows = IN_RESPONSES },
    { id = CLASS.R3, name = "R3", format = "text", role = "control", rows = IN_RESPONSES },
    { id = CLASS.R7, name = "R7", format = "text", role = "control", rows = IN_RESPONSES },
    { id = CLASS.WRONG_CRC7, name = "Wrong CRC7", role = "error", rows = IN_ERRORS },
    { id = CLASS.WRONG_CRC16, name = "Wrong CRC16", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_RESPONSE, name = "No response", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.DATA_ERROR, name = "Data error token", format = "text", role = "error", rows = IN_ERRORS },
    { id = CLASS.BLOCK_CUT, name = "Block cut", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_MOSI, name = "MOSI not captured", role = "error", rows = IN_ERRORS },
    { id = CLASS.NO_MISO, name = "MISO not captured", role = "error", rows = IN_ERRORS },
  }
  local function command_class(first, index, prefix, known)
    local name = prefix .. index .. (known and " " .. known[1] or "")
    all[#all + 1] = { id = first + index, name = name, format = "hex", hex_digits = 8, role = "control",
                      rows = IN_COMMANDS }
  end
  for index = 0, 63 do
    command_class(CLASS.FIRST_COMMAND, index, "CMD", COMMANDS[index])
    if APP_COMMANDS[index] then command_class(CLASS.FIRST_APP_COMMAND, index, "ACMD", APP_COMMANDS[index]) end
  end
  return all
end

decoder {
  name = "sd_spi",
  display = "SD card in SPI mode",
  version = "0.6.0",
  protocols = { "spi" },
  inputs = { { name = "in", description = "SPI transfers", type = "spi-transfers", width = 8, display = "Input" } },
  outputs = { { name = "blocks", description = "data blocks of card", type = "packets", width = 8, carries = "sd_bus",
                display = "Blocks" } },
  classes = classes(),
  rows = {
    { id = ROW_COMMANDS, name = "Commands" }, { id = ROW_RESPONSES, name = "Responses" },
    { id = ROW_FIELDS, name = "Fields" }, { id = ROW_DATA, name = "Data" }, { id = ROW_BUSY, name = "Busy" },
    { id = ROW_ERRORS, name = "Errors" },
  },
  decode = decode,
}
