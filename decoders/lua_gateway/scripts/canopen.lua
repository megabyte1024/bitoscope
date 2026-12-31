-- SPDX-License-Identifier: MIT

local ROW_MESSAGES, ROW_FIELDS, ROW_RESULTS, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  NMT_ALL = 0, NMT = 1, SYNC = 2, EMERGENCY = 3, TIME = 4,
  SDO_REQUEST = 5, SDO_ANSWER = 6, HEARTBEAT = 7, BOOT_UP = 8, GUARD_REQUEST = 9,
  LSS_REQUEST = 10, LSS_ANSWER = 11, OTHER = 12,
  FIRST_PDO = 16,
  COMMAND = 32, STATE = 33, COUNTER = 34, ERROR_CODE = 35, ERROR_REGISTER = 36,
  MANUFACTURER = 37, DATE = 38, OBJECT = 39, SIZE = 40, DATA = 41,
  SEGMENT = 42, REMOTE = 43, BLOCK_SIZE = 44, CRC = 45, NODE = 46,
  VALUE = 48,
  READ = 64, WRITTEN = 65,
  ABORT = 80, LENGTH = 81, TOGGLE = 82, MISSING = 83, NO_ANSWER = 84,
  WRONG_SIZE = 85, CRC_ERROR = 86, DAMAGED = 87, NOT_CANOPEN = 88, UNKNOWN_COMMAND = 89,
}

local U29, U30, U31, U32 = 2 ^ 29, 2 ^ 30, 2 ^ 31, 2 ^ 32

local PDOS = { "TPDO1", "RPDO1", "TPDO2", "RPDO2", "TPDO3", "RPDO3", "TPDO4", "RPDO4" }

local NMT_COMMANDS = { [1] = "Start", [2] = "Stop", [128] = "Enter pre-operational", [129] = "Reset node",
                       [130] = "Reset communication" }
local STATES = { [0] = "Boot-up", [4] = "Stopped", [5] = "Operational", [127] = "Pre-operational" }

local EMERGENCY_GROUPS = {
  [0x00] = "No error", [0x10] = "Generic error", [0x20] = "Current", [0x21] = "Current on input side",
  [0x22] = "Current inside device", [0x23] = "Current on output side", [0x30] = "Voltage", [0x31] = "Mains voltage",
  [0x32] = "Voltage inside device", [0x33] = "Output voltage", [0x40] = "Temperature", [0x41] = "Ambient temperature",
  [0x42] = "Device temperature", [0x50] = "Device hardware", [0x60] = "Device software", [0x61] = "Internal software",
  [0x62] = "User software", [0x63] = "Data set", [0x70] = "Additional modules", [0x80] = "Monitoring",
  [0x81] = "Communication", [0x82] = "Protocol error", [0x90] = "External error", [0xF0] = "Additional functions",
  [0xFF] = "Device specific",
}
local EMERGENCIES = {
  [0x8110] = "CAN overrun, frames lost", [0x8120] = "CAN error passive", [0x8130] = "Life guard or heartbeat error",
  [0x8140] = "Recovered from bus off", [0x8150] = "CAN ID collision", [0x8210] = "PDO too short, not processed",
  [0x8220] = "PDO too long", [0x8230] = "DAM MPDO not processed, no such object", [0x8240] = "Unexpected SYNC length",
  [0x8250] = "RPDO timeout",
}

local ABORTS = {
  [0x05030000] = "Toggle bit not changed", [0x05040000] = "Timeout", [0x05040001] = "Unknown command",
  [0x05040002] = "Invalid block size", [0x05040003] = "Invalid sequence number", [0x05040004] = "CRC error",
  [0x05040005] = "Out of memory", [0x06010000] = "Access not supported", [0x06010001] = "Object is write-only",
  [0x06010002] = "Object is read-only", [0x06020000] = "No such object",
  [0x06040041] = "Object cannot be mapped to PDO",
  [0x06040042] = "Mapped objects exceed PDO length", [0x06040043] = "Incompatible parameter",
  [0x06040047] = "Incompatible inside device", [0x06060000] = "Hardware error",
  [0x06070010] = "Wrong data type or length",
  [0x06070012] = "Data too long", [0x06070013] = "Data too short", [0x06090011] = "No such subindex",
  [0x06090030] = "Invalid value", [0x06090031] = "Value too high", [0x06090032] = "Value too low",
  [0x06090036] = "Maximum below minimum", [0x060A0023] = "No SDO connection free", [0x08000000] = "General error",
  [0x08000020] = "Data cannot be stored", [0x08000021] = "Data cannot be stored in local control",
  [0x08000022] = "Data cannot be stored in present state", [0x08000023] = "No object dictionary",
  [0x08000024] = "No data available",
}

local OBJECTS = {
  [0x1000] = "Device type", [0x1001] = "Error register", [0x1002] = "Manufacturer status", [0x1003] = "Error history",
  [0x1005] = "SYNC ID", [0x1006] = "SYNC period", [0x1007] = "SYNC window", [0x1008] = "Device name",
  [0x1009] = "Hardware version", [0x100A] = "Software version", [0x100C] = "Guard time", [0x100D] = "Life time factor",
  [0x1010] = "Store parameters", [0x1011] = "Restore defaults", [0x1012] = "TIME ID", [0x1014] = "Emergency ID",
  [0x1015] = "Emergency inhibit time", [0x1016] = "Heartbeat consumer", [0x1017] = "Heartbeat time",
  [0x1018] = "Identity", [0x1019] = "SYNC counter overflow", [0x1029] = "Error behavior",
}
local OBJECT_RANGES = {
  { 0x1200, 0x127F, "SDO server parameter" }, { 0x1280, 0x12FF, "SDO client parameter" },
  { 0x1400, 0x15FF, "RPDO parameter" }, { 0x1600, 0x17FF, "RPDO mapping" }, { 0x1800, 0x19FF, "TPDO parameter" },
  { 0x1A00, 0x1BFF, "TPDO mapping" },
}

local LSS_COMMANDS = {
  [0x04] = "Switch state of all", [0x11] = "Set node ID", [0x13] = "Set bit rate", [0x15] = "Activate bit rate",
  [0x17] = "Store settings", [0x40] = "Select by vendor ID", [0x41] = "Select by product code",
  [0x42] = "Select by revision", [0x43] = "Select by serial number", [0x44] = "Selected",
  [0x46] = "Identify by vendor ID", [0x47] = "Identify by product code", [0x48] = "Identify by lowest revision",
  [0x49] = "Identify by highest revision", [0x4A] = "Identify by lowest serial number",
  [0x4B] = "Identify by highest serial number", [0x4C] = "Identify device without node ID", [0x4F] = "Identified",
  [0x50] = "Device without node ID", [0x51] = "Fast scan", [0x5A] = "Ask for vendor ID",
  [0x5B] = "Ask for product code",
  [0x5C] = "Ask for revision", [0x5D] = "Ask for serial number", [0x5E] = "Ask for node ID",
}

local REQUESTS = { [0] = "Write segment", "Write", "Read", "Read next segment", "Abort" }
local ANSWERS = { [0] = "Read segment", "Write segment done", "Read answer", "Write done", "Abort" }
local BLOCK_READ_REQUESTS = { [0] = "Block read", "Block read done", "Block received", "Block read start" }
local BLOCK_WRITE_ANSWERS = { [0] = "Block write accepted", "Block write done", "Block received" }

local MOST_BYTES_SHOWN, MOST_TEXT_SHOWN = 32, 128
local SDO_BYTES = 8
local MOST_SEGMENTS = 127
local SECONDS_OF_LONGEST_FRAME = 0.02

local floor, format, char, byte, concat = math.floor, string.format, string.char, string.byte, table.concat
local band, rshift, lshift, bxor = bit.band, bit.rshift, bit.lshift, bit.bxor

local function text_value(s) return { byte(s, 1, -1) } end

local function named(value, digits, name)
  local number = format("0x%0" .. digits .. "X", value)
  return name ~= nil and number .. " " .. name or number
end

local function object_text(index, sub)
  local name = OBJECTS[index]
  for _, r in ipairs(OBJECT_RANGES) do
    if index >= r[1] and index <= r[2] then name = format("%s %d", r[3], index - r[1] + 1) end
  end
  local place = format("0x%04X sub %d", index, sub)
  return name ~= nil and place .. " (" .. name .. ")" or place
end

local function date_text(milliseconds, days)
  local z = days + 5113 + 719468
  local era = floor(z / 146097)
  local doe = z - era * 146097
  local yoe = floor((doe - floor(doe / 1460) + floor(doe / 36524) - floor(doe / 146096)) / 365)
  local doy = doe - (365 * yoe + floor(yoe / 4) - floor(yoe / 100))
  local mp = floor((5 * doy + 2) / 153)
  local month = mp < 10 and mp + 3 or mp - 9
  local year = yoe + era * 400 + (month <= 2 and 1 or 0)
  local seconds = floor(milliseconds / 1000)
  return format("%04d-%02d-%02d %02d:%02d:%02d.%03d", year, month, doy - floor((153 * mp + 2) / 5) + 1,
                floor(seconds / 3600), floor(seconds / 60) % 60, seconds % 60, milliseconds % 1000)
end

local function crc16(bytes)
  local crc = 0
  for i = 1, #bytes do
    crc = bxor(crc, lshift(bytes[i], 8))
    for _ = 1, 8 do
      crc = band(band(crc, 0x8000) ~= 0 and bxor(lshift(crc, 1), 0x1021) or lshift(crc, 1), 0xFFFF)
    end
  end
  return crc
end

local function little_endian(bytes, first, last)
  local v = 0
  for i = last, first, -1 do v = v * 256 + bytes[i] end
  return v
end

local function printable(bytes)
  for i = 1, #bytes do
    if bytes[i] < 0x20 or bytes[i] > 0x7E then return false end
  end
  return #bytes > 0
end

local function result_text(transfer)
  local bytes = transfer.bytes
  local shown
  if transfer.expedited then
    shown = format("0x%0" .. 2 * #bytes .. "X", little_endian(bytes, 1, #bytes))
  elseif #bytes == 0 then
    shown = "empty"
  elseif printable(bytes) then
    shown = {}
    for i = 1, math.min(#bytes, MOST_TEXT_SHOWN) do shown[i] = char(bytes[i]) end
    shown = '"' .. concat(shown) .. '"'
    if #bytes > MOST_TEXT_SHOWN then shown = format("%s ... (%d bytes)", shown, #bytes) end
  else
    shown = {}
    for i = 1, math.min(#bytes, MOST_BYTES_SHOWN) do shown[i] = format("%02X", bytes[i]) end
    shown = concat(shown, " ")
    if #bytes > MOST_BYTES_SHOWN then shown = format("%s ... (%d bytes)", shown, #bytes) end
  end
  return object_text(transfer.index, transfer.sub) .. " = " .. shown
end

local function decode(sig, emit)
  local input = sig.inputs["in"]
  local DATA, BOUNDARY, BEGIN, DAMAGED = sig.DATA, sig.BOUNDARY, sig.BEGIN, sig.DAMAGED
  local settle = sig.settle

  local frame_begin, frame_end, header = nil, 0, 0
  local bytes, begins, ends = {}, {}, {}
  local transfers = {}

  local function message(cls, value) emit(frame_begin, frame_end, ROW_MESSAGES, cls, value or 0) end
  local function fault(cls, value) emit(frame_begin, frame_end, ROW_ERRORS, cls, value or 0) end
  local function field(first, last, cls, value) emit(begins[first], ends[last], ROW_FIELDS, cls, value or 0) end
  local function words(first, last, cls, s) field(first, last, cls, text_value(s)) end
  local function data_bytes(first, last)
    if last < first then return end
    local shown = {}
    for i = first, last do shown[#shown + 1] = bytes[i] end
    field(first, last, CLASS.DATA, shown)
  end
  local function long_enough(least, most)
    most = most or least
    if #bytes >= least and #bytes <= most then return true end
    fault(CLASS.LENGTH, #bytes + (#bytes < least and least or most) * U32)
    return #bytes >= least
  end
  local function command(name)
    if name == nil then
      fault(CLASS.UNKNOWN_COMMAND, bytes[1])
    else
      words(1, 1, CLASS.COMMAND, name)
    end
  end

  local function append(transfer, first, last)
    for i = first, last do transfer.bytes[#transfer.bytes + 1] = bytes[i] end
  end
  local function object()
    local index, sub = bytes[2] + bytes[3] * 256, bytes[4]
    words(2, 4, CLASS.OBJECT, object_text(index, sub))
    return index, sub
  end
  local function finish(node, transfer)
    transfers[node] = nil
    if transfer.bytes == nil then return end
    if transfer.size ~= nil and transfer.size ~= #transfer.bytes then
      fault(CLASS.WRONG_SIZE, text_value(format("%d of %.0f bytes", #transfer.bytes, transfer.size)))
    end
    emit(frame_begin, frame_end, ROW_RESULTS, transfer.reads and CLASS.READ or CLASS.WRITTEN,
         text_value(result_text(transfer)))
  end

  local function request_in(last)
    if #last < SDO_BYTES then return nil end
    local kind, low = rshift(last[1], 5), band(last[1], 3)
    if kind ~= 1 and not (kind == 6 and low % 2 == 0) then return nil end
    local transfer = { index = last[2] + last[3] * 256, sub = last[4], reads = false, bytes = {}, toggle = 0 }
    if kind == 6 then
      transfer.checked = band(last[1], 4) ~= 0
      transfer.size = band(last[1], 2) ~= 0 and little_endian(last, 5, 8) or nil
    elseif band(last[1], 2) ~= 0 then
      transfer.expedited = true
      local stop = band(last[1], 1) ~= 0 and SDO_BYTES - band(rshift(last[1], 2), 3) or SDO_BYTES
      for i = 5, stop do transfer.bytes[#transfer.bytes + 1] = last[i] end
    elseif band(last[1], 1) ~= 0 then
      transfer.size = little_endian(last, 5, 8)
    end
    return transfer
  end

  local function initiate(transfer)
    transfer.bytes = {}
    transfer.toggle = 0
    local expedited, sized = band(bytes[1], 2) ~= 0, band(bytes[1], 1) ~= 0
    if expedited then
      local last = sized and SDO_BYTES - band(rshift(bytes[1], 2), 3) or SDO_BYTES
      transfer.expedited = true
      append(transfer, 5, last)
      field(5, last, CLASS.VALUE + last - 5, little_endian(bytes, 5, last))
    elseif sized then
      transfer.size = little_endian(bytes, 5, 8)
      field(5, 8, CLASS.SIZE, transfer.size)
    end
  end
  local function check_toggle(transfer, advance)
    if transfer == nil or transfer.toggle == nil then return end
    if band(rshift(bytes[1], 4), 1) ~= transfer.toggle then fault(CLASS.TOGGLE) end
    if advance then transfer.toggle = 1 - band(rshift(bytes[1], 4), 1) end
  end
  local function segment(transfer)
    local last = SDO_BYTES - band(rshift(bytes[1], 1), 7)
    data_bytes(2, last)
    if transfer ~= nil and transfer.bytes ~= nil then append(transfer, 2, last) end
    return band(bytes[1], 1) ~= 0
  end
  local function abort(node, client_aborts)
    local code = little_endian(bytes, 5, 8)
    object()
    fault(CLASS.ABORT, text_value(named(code, 8, ABORTS[code])))
    local transfer = transfers[node]
    transfers[node] = nil
    if transfer ~= nil and transfer.receiving and transfer.reads == client_aborts
        and transfer.expected <= transfer.block_size then
      transfers[node] = { on_their_way = transfer.expected, block_size = transfer.block_size, reads = transfer.reads,
                          last_frame = transfer.last_frame }
    end
  end
  local function segment_on_its_way(node, transfer)
    if transfer == nil or transfer.on_their_way == nil then return false end
    if band(bytes[1], 127) ~= transfer.on_their_way or transfer.on_their_way > transfer.block_size then
      transfers[node] = nil
      return false
    end
    field(1, 1, CLASS.SEGMENT, band(bytes[1], 127))
    data_bytes(2, SDO_BYTES)
    transfer.last_frame = bytes
    transfer.on_their_way = bytes[1] < 128 and transfer.on_their_way + 1 or transfer.block_size + 1
    return true
  end
  local function is_segment(transfer)
    local number = band(bytes[1], 127)
    if number == 0 or number > transfer.block_size then return false end
    if number == transfer.expected or transfer.block_is_new then return true end
    return not (bytes[1] == 0x40 and little_endian(bytes, 5, 8) == 0)
  end

  local function block_segment(transfer)
    local number = band(bytes[1], 127)
    field(1, 1, CLASS.SEGMENT, number)
    data_bytes(2, SDO_BYTES)
    if number ~= transfer.expected then fault(CLASS.MISSING, transfer.expected) end
    transfer.expected = number + 1
    transfer.block_is_new = false
    transfer.last_frame = bytes
    transfer.block[number] = { bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8] }
    if bytes[1] >= 128 then transfer.last = number end
  end
  local function start_block(transfer)
    transfer.receiving = true
    transfer.block_is_new = true
    transfer.block_size = transfer.block_size or MOST_SEGMENTS
    transfer.expected = 1
    transfer.block = {}
    transfer.last = nil
  end
  local function block_received(transfer)
    field(2, 2, CLASS.SEGMENT, bytes[2])
    field(3, 3, CLASS.BLOCK_SIZE, bytes[3])
    if transfer == nil or transfer.block == nil then return end
    for i = 1, bytes[2] do
      for _, b in ipairs(transfer.block[i] or {}) do transfer.bytes[#transfer.bytes + 1] = b end
    end
    if transfer.last ~= nil and transfer.last == bytes[2] then
      transfer.receiving = false
    else
      transfer.block_size = bytes[3]
      start_block(transfer)
    end
  end
  local function block_opened(transfer)
    transfer.bytes = {}
    transfer.checked = (transfer.checked == nil or transfer.checked) and band(bytes[1], 4) ~= 0
  end
  local function block_size_announced(transfer)
    if band(bytes[1], 2) ~= 0 then
      transfer.size = little_endian(bytes, 5, 8)
      field(5, 8, CLASS.SIZE, transfer.size)
    end
  end
  local function block_ended(transfer)
    local crc = little_endian(bytes, 2, 3)
    field(2, 3, CLASS.CRC, crc)
    if transfer == nil or transfer.block == nil then return end
    for _ = 1, band(rshift(bytes[1], 2), 7) do transfer.bytes[#transfer.bytes] = nil end
    transfer.ended = true
    if transfer.checked and crc16(transfer.bytes) ~= crc then fault(CLASS.CRC_ERROR) end
  end

  local function request(node)
    local transfer = transfers[node]
    if transfer ~= nil and not transfer.reads and segment_on_its_way(node, transfer) then return end
    if transfer ~= nil and transfer.receiving and not transfer.reads and bytes[1] ~= 128 then
      if is_segment(transfer) then
        block_segment(transfer)
        return
      end
      transfers[node] = nil
    end
    transfer = transfers[node]
    local kind, low = rshift(bytes[1], 5), band(bytes[1], 3)
    if transfer ~= nil and transfer.waiting and kind ~= 4 then fault(CLASS.NO_ANSWER) end
    if kind == 5 then
      command(BLOCK_READ_REQUESTS[low])
    elseif kind == 6 then
      command(low % 2 == 0 and "Block write" or "Block write end")
    else
      command(REQUESTS[kind])
    end
    if kind == 1 or kind == 2 or (kind == 5 and low == 0) or (kind == 6 and low % 2 == 0) then
      local index, sub = object()
      transfer = { index = index, sub = sub, reads = kind == 2 or kind == 5 }
      transfers[node] = transfer
      if kind == 1 then
        initiate(transfer)
      elseif kind == 5 then
        transfer.checked = band(bytes[1], 4) ~= 0
        transfer.block_size = bytes[5]
        field(5, 5, CLASS.BLOCK_SIZE, bytes[5])
      elseif kind == 6 then
        transfer.checked = band(bytes[1], 4) ~= 0
        block_size_announced(transfer)
      end
    elseif kind == 0 then
      check_toggle(transfer, false)
      local last = segment(transfer)
      if transfer ~= nil then transfer.ended = last end
    elseif kind == 3 then
      check_toggle(transfer, false)
    elseif kind == 4 then
      abort(node, true)
      return
    elseif kind == 5 and low == 1 then
      if transfer ~= nil and transfer.ended then finish(node, transfer) end
      return
    elseif kind == 5 and low == 2 then
      block_received(transfer)
    elseif kind == 5 and transfer ~= nil and transfer.bytes ~= nil then
      start_block(transfer)
    elseif kind == 6 then
      block_ended(transfer)
    end
    if transfer ~= nil then transfer.waiting = true end
  end

  local function is_answer_to_request()
    local kind, low = rshift(bytes[1], 5), band(bytes[1], 3)
    return kind == 2 or kind == 3 or (kind == 5 and low == 0) or (kind == 6 and low % 2 == 0)
  end

  local function answer(node)
    local transfer = transfers[node]
    if transfer ~= nil then transfer.waiting = false end
    if transfer ~= nil and transfer.reads and segment_on_its_way(node, transfer) then return end
    local segments_expected = transfer ~= nil and not transfer.reads
        and (transfer.receiving or transfer.on_their_way ~= nil)
    if segments_expected and is_answer_to_request() then
      transfer = request_in(transfer.last_frame or {})
      transfers[node] = transfer
    elseif transfer ~= nil and transfer.on_their_way ~= nil then
      transfers[node], transfer = nil, nil
    end
    if transfer ~= nil and transfer.receiving and transfer.reads and bytes[1] ~= 128 then
      block_segment(transfer)
      return
    end
    local kind, low = rshift(bytes[1], 5), band(bytes[1], 3)
    if kind == 5 then
      command(BLOCK_WRITE_ANSWERS[low])
    elseif kind == 6 then
      command(low % 2 == 0 and "Block read answer" or "Block read end")
    else
      command(ANSWERS[kind])
    end
    if kind == 0 then
      check_toggle(transfer, true)
      local last = segment(transfer)
      if last and transfer ~= nil and transfer.bytes ~= nil then finish(node, transfer) end
    elseif kind == 1 then
      check_toggle(transfer, true)
      if transfer ~= nil and transfer.ended then finish(node, transfer) end
    elseif kind == 2 then
      local index, sub = object()
      transfer = { index = index, sub = sub, reads = true }
      transfers[node] = transfer
      initiate(transfer)
      if transfer.expedited then finish(node, transfer) end
    elseif kind == 3 then
      object()
      if transfer ~= nil and transfer.expedited then finish(node, transfer) end
    elseif kind == 4 then
      abort(node, false)
    elseif kind == 5 and low == 0 then
      object()
      field(5, 5, CLASS.BLOCK_SIZE, bytes[5])
      if transfer ~= nil then
        block_opened(transfer)
        transfer.block_size = bytes[5]
        start_block(transfer)
      end
    elseif kind == 5 and low == 1 then
      if transfer ~= nil and transfer.ended then finish(node, transfer) end
    elseif kind == 5 and low == 2 then
      block_received(transfer)
    elseif kind == 6 and low % 2 == 0 then
      object()
      if transfer ~= nil then
        block_opened(transfer)
        block_size_announced(transfer)
      end
    elseif kind == 6 then
      block_ended(transfer)
    end
  end

  local function heartbeat(node)
    if not long_enough(1) then
      message(CLASS.HEARTBEAT, node)
      return
    end
    local state = bytes[1] % 128
    message(bytes[1] == 0 and CLASS.BOOT_UP or CLASS.HEARTBEAT, node)
    words(1, 1, CLASS.STATE, STATES[state] or named(state, 2))
  end

  local function emergency(node)
    message(CLASS.EMERGENCY, node)
    if not long_enough(8) then return end
    local code = little_endian(bytes, 1, 2)
    words(1, 2, CLASS.ERROR_CODE, named(code, 4, EMERGENCIES[code] or EMERGENCY_GROUPS[floor(code / 256)]))
    field(3, 3, CLASS.ERROR_REGISTER, bytes[3])
    field(4, 8, CLASS.MANUFACTURER, { bytes[4], bytes[5], bytes[6], bytes[7], bytes[8] })
  end

  local function network_management()
    if #bytes < 2 then
      message(CLASS.OTHER, 0)
      long_enough(2)
      return
    end
    local everybody = bytes[2] == 0
    message(everybody and CLASS.NMT_ALL or CLASS.NMT, everybody and 0 or bytes[2])
    long_enough(2)
    command(NMT_COMMANDS[bytes[1]])
    if not everybody then field(2, 2, CLASS.NODE, bytes[2]) end
    for node in pairs(transfers) do
      if bytes[1] >= 129 and (everybody or bytes[2] == node) then transfers[node] = nil end
    end
  end

  local function time_stamp()
    message(CLASS.TIME)
    if not long_enough(6) then return end
    words(1, 6, CLASS.DATE, date_text(little_endian(bytes, 1, 4) % 2 ^ 28, little_endian(bytes, 5, 6)))
  end

  local function other(id)
    message(CLASS.OTHER, id)
    data_bytes(1, #bytes)
  end

  local function remote(id, group, node)
    if group == 14 and node ~= 0 then
      message(CLASS.GUARD_REQUEST, node)
    elseif group >= 3 and group <= 10 and node ~= 0 then
      message(CLASS.FIRST_PDO + group - 3, node)
      emit(frame_begin, frame_end, ROW_FIELDS, CLASS.REMOTE, 0)
    else
      message(CLASS.OTHER, id)
      emit(frame_begin, frame_end, ROW_FIELDS, CLASS.REMOTE, 0)
    end
  end

  local function frame()
    local id = header % U29
    if floor(header / U31) % 4 ~= 0 then
      fault(CLASS.NOT_CANOPEN, id)
      return
    end
    local group, node = floor(id / 128), id % 128
    if floor(header / U30) % 2 == 1 then
      remote(id, group, node)
    elseif id == 0 then
      network_management()
    elseif id == 0x080 then
      message(CLASS.SYNC)
      long_enough(0, 1)
      if #bytes > 0 then field(1, 1, CLASS.COUNTER, bytes[1]) end
    elseif id == 0x100 then
      time_stamp()
    elseif id == 0x7E4 or id == 0x7E5 then
      message(id == 0x7E5 and CLASS.LSS_REQUEST or CLASS.LSS_ANSWER)
      if long_enough(8) then
        command(LSS_COMMANDS[bytes[1]])
        data_bytes(2, 8)
      end
    elseif node == 0 then
      other(id)
    elseif group == 1 then
      emergency(node)
    elseif group >= 3 and group <= 10 then
      message(CLASS.FIRST_PDO + group - 3, node)
      data_bytes(1, #bytes)
    elseif group == 11 or group == 12 then
      message(group == 12 and CLASS.SDO_REQUEST or CLASS.SDO_ANSWER, node)
      if long_enough(SDO_BYTES) then
        if group == 12 then request(node) else answer(node) end
      end
    elseif group == 14 then
      heartbeat(node)
    else
      other(id)
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    if kind == BEGIN then
      frame_begin, header = b, value
      bytes, begins, ends = {}, {}, {}
    elseif kind == DATA then
      local n = #bytes + 1
      bytes[n], begins[n], ends[n] = value, b, e
    elseif kind == BOUNDARY and frame_begin ~= nil then
      frame_end = e
      if band(flags, DAMAGED) ~= 0 then
        fault(CLASS.DAMAGED)
      else
        frame()
      end
      frame_begin = nil
    end
    settle(frame_begin or b)
  end
end

local IN_MESSAGES, IN_FIELDS, IN_RESULTS, IN_ERRORS = { ROW_MESSAGES }, { ROW_FIELDS }, { ROW_RESULTS }, { ROW_ERRORS }

local classes = {
  { id = CLASS.NMT_ALL, name = "NMT to all nodes", role = "control", rows = IN_MESSAGES },
  { id = CLASS.NMT, name = "NMT to node", format = "decimal", role = "control", rows = IN_MESSAGES },
  { id = CLASS.SYNC, name = "SYNC", role = "control", rows = IN_MESSAGES },
  { id = CLASS.EMERGENCY, name = "Emergency from node", format = "decimal", role = "error", rows = IN_MESSAGES },
  { id = CLASS.TIME, name = "Time", role = "control", rows = IN_MESSAGES },
  { id = CLASS.SDO_REQUEST, name = "SDO request to node", format = "decimal", role = "address", rows = IN_MESSAGES },
  { id = CLASS.SDO_ANSWER, name = "SDO answer from node", format = "decimal", role = "address", rows = IN_MESSAGES },
  { id = CLASS.HEARTBEAT, name = "Heartbeat from node", format = "decimal", role = "ok", rows = IN_MESSAGES },
  { id = CLASS.BOOT_UP, name = "Boot-up of node", format = "decimal", role = "start", rows = IN_MESSAGES },
  { id = CLASS.GUARD_REQUEST, name = "Guard request to node", format = "decimal", role = "control",
      rows = IN_MESSAGES },
  { id = CLASS.LSS_REQUEST, name = "LSS request", role = "control", rows = IN_MESSAGES },
  { id = CLASS.LSS_ANSWER, name = "LSS answer", role = "control", rows = IN_MESSAGES },
  { id = CLASS.OTHER, name = "Other ID", format = "hex", hex_digits = 3, role = "info", rows = IN_MESSAGES },
  { id = CLASS.COMMAND, name = "Command", format = "text", role = "control", rows = IN_FIELDS },
  { id = CLASS.STATE, name = "State", format = "text", role = "info", rows = IN_FIELDS },
  { id = CLASS.COUNTER, name = "Counter", format = "decimal", role = "data", rows = IN_FIELDS },
  { id = CLASS.ERROR_CODE, name = "Error code", format = "text", role = "error", rows = IN_FIELDS },
  { id = CLASS.ERROR_REGISTER, name = "Error register", format = "hex", hex_digits = 2, role = "error",
      rows = IN_FIELDS },
  { id = CLASS.MANUFACTURER, name = "Manufacturer data", format = "bytes", role = "data", rows = IN_FIELDS },
  { id = CLASS.DATE, name = "Date", format = "text", role = "data", rows = IN_FIELDS },
  { id = CLASS.OBJECT, name = "Object", format = "text", role = "address", rows = IN_FIELDS },
  { id = CLASS.SIZE, name = "Size", format = "decimal", role = "info", rows = IN_FIELDS },
  { id = CLASS.DATA, name = "Data", format = "bytes", role = "data", rows = IN_FIELDS },
  { id = CLASS.SEGMENT, name = "Segment", format = "decimal", role = "control", rows = IN_FIELDS },
  { id = CLASS.REMOTE, name = "Remote request", role = "control", rows = IN_FIELDS },
  { id = CLASS.BLOCK_SIZE, name = "Segments in block", format = "decimal", role = "info", rows = IN_FIELDS },
  { id = CLASS.CRC, name = "CRC", format = "hex", hex_digits = 4, role = "info", rows = IN_FIELDS },
  { id = CLASS.NODE, name = "Node", format = "decimal", role = "address", rows = IN_FIELDS },
  { id = CLASS.READ, name = "Read", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.WRITTEN, name = "Written", format = "text", role = "data", rows = IN_RESULTS },
  { id = CLASS.ABORT, name = "SDO abort", format = "text", role = "error", rows = IN_ERRORS },
  { id = CLASS.LENGTH, name = "Wrong length", format = "n_of_m_bytes", role = "error", rows = IN_ERRORS },
  { id = CLASS.TOGGLE, name = "Toggle bit not changed", role = "error", rows = IN_ERRORS },
  { id = CLASS.MISSING, name = "Expected segment", format = "decimal", role = "error", rows = IN_ERRORS },
  { id = CLASS.NO_ANSWER, name = "Request before got no answer", role = "error", rows = IN_ERRORS },
  { id = CLASS.WRONG_SIZE, name = "Wrong size of value", format = "text", role = "error", rows = IN_ERRORS },
  { id = CLASS.CRC_ERROR, name = "CRC error", role = "error", rows = IN_ERRORS },
  { id = CLASS.DAMAGED, name = "Damaged frame", role = "error", rows = IN_ERRORS },
  { id = CLASS.NOT_CANOPEN, name = "Not CANopen ID", format = "hex", hex_digits = 8, role = "info", rows = IN_ERRORS },
  { id = CLASS.UNKNOWN_COMMAND, name = "Unknown command", format = "hex", hex_digits = 2, role = "error",
      rows = IN_ERRORS },
}
for i, name in ipairs(PDOS) do
  local from_or_to = i % 2 == 1 and " from node" or " to node"
  classes[#classes + 1] = { id = CLASS.FIRST_PDO + i - 1, name = name .. from_or_to, format = "decimal", role = "data",
                            rows = IN_MESSAGES }
end
for size = 1, 4 do
  classes[#classes + 1] = { id = CLASS.VALUE + size - 1, name = "Value", format = "hex", hex_digits = 2 * size,
                            role = "data", rows = IN_FIELDS }
end

decoder {
  name = "canopen",
  display = "CANopen",
  version = "0.6.0",
  protocols = { "can" },
  inputs = {
    { name = "in", description = "CAN frames", type = "packets", width = 8, display = "Input" },
  },
  classes = classes,
  rows = {
    { id = ROW_MESSAGES, name = "Messages" }, { id = ROW_FIELDS, name = "Fields" },
    { id = ROW_RESULTS, name = "Results" }, { id = ROW_ERRORS, name = "Errors" },
  },
  late_samples = function(facts) return floor(facts.sample_rate_millihertz / 1000 * SECONDS_OF_LONGEST_FRAME) end,
  decode = decode,
}
