-- SPDX-License-Identifier: MIT

local ROW_MESSAGES, ROW_FIELDS, ROW_REAL_TIME, ROW_ERRORS = 0, 1, 2, 3

local CLASS = {
  MESSAGE = 0,
  STATUS = 8, CHANNEL = 9, NOTE = 10, VELOCITY = 11, CONTROLLER = 12, VALUE = 13, PRESSURE = 14, PROGRAM = 15, BEND = 16,
  POSITION = 17, SONG = 18, MAKER = 19, DATA = 20,
  CLOCK = 32, START = 33, CONTINUE = 34, STOP = 35, SENSING = 36, RESET = 37,
  NO_STATUS = 48, CUT = 49, DAMAGED = 50, UNDEFINED = 51, NO_END = 52, END_WITHOUT_START = 53,
}

local SECONDS_OF_HALF_BYTE_WITH_ROOM = 160e-6
local EXCLUSIVE, END_OF_EXCLUSIVE, FIRST_REAL_TIME, PIECE = 0xF0, 0xF7, 0xF8, 16

local REAL_TIME = {
  [0xF8] = CLASS.CLOCK, [0xFA] = CLASS.START, [0xFB] = CLASS.CONTINUE, [0xFC] = CLASS.STOP, [0xFE] = CLASS.SENSING,
  [0xFF] = CLASS.RESET,
}

local CHANNEL_KINDS = {
  [0x8] = { name = "Note off", data = 2 }, [0x9] = { name = "Note on", data = 2 },
  [0xA] = { name = "Polyphonic key pressure", data = 2 }, [0xB] = { name = "Control change", data = 2 },
  [0xC] = { name = "Program change", data = 1 }, [0xD] = { name = "Channel pressure", data = 1 },
  [0xE] = { name = "Pitch bend", data = 2 },
}

local COMMON_KINDS = {
  [0xF1] = { name = "Time code quarter frame", data = 1 }, [0xF2] = { name = "Song position", data = 2 },
  [0xF3] = { name = "Song select", data = 1 },
}

local NOTES = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }

local CONTROLLERS = {
  [0] = "Bank select", [1] = "Modulation wheel", [2] = "Breath controller", [4] = "Foot controller",
  [5] = "Portamento time", [6] = "Data entry", [7] = "Channel volume", [8] = "Balance", [10] = "Pan",
  [11] = "Expression", [12] = "Effect control 1", [13] = "Effect control 2", [16] = "General purpose 1",
  [17] = "General purpose 2", [18] = "General purpose 3", [19] = "General purpose 4", [64] = "Damper pedal",
  [65] = "Portamento", [66] = "Sostenuto", [67] = "Soft pedal", [68] = "Legato footswitch", [69] = "Hold 2",
  [70] = "Sound variation", [71] = "Timbre", [72] = "Release time", [73] = "Attack time", [74] = "Brightness",
  [75] = "Sound controller 6", [76] = "Sound controller 7", [77] = "Sound controller 8",
  [78] = "Sound controller 9", [79] = "Sound controller 10", [80] = "General purpose 5",
  [81] = "General purpose 6", [82] = "General purpose 7", [83] = "General purpose 8", [84] = "Portamento control",
  [88] = "High resolution velocity prefix", [91] = "Reverb send level", [92] = "Effects 2 depth",
  [93] = "Chorus send level", [94] = "Effects 4 depth", [95] = "Effects 5 depth", [96] = "Data increment",
  [97] = "Data decrement", [98] = "NRPN LSB", [99] = "NRPN MSB", [100] = "RPN LSB", [101] = "RPN MSB",
}

local MODES = {
  [120] = "All sound off", [121] = "Reset all controllers", [122] = "Local control", [123] = "All notes off",
  [124] = "Omni mode off", [125] = "Omni mode on", [126] = "Mono mode on", [127] = "Poly mode on",
}

local QUARTERS = {
  [0] = "frames low", "frames high", "seconds low", "seconds high", "minutes low", "minutes high", "hours low",
  "hours high and rate",
}

local UNIVERSAL = { [0x7E] = "universal non-real time", [0x7F] = "universal real time" }

local floor, format, byte, concat = math.floor, string.format, string.byte, table.concat

local function text_value(s) return { byte(s, 1, -1) } end

local function grouped(number)
  local text = format("%d", number)
  return (text:reverse():gsub("(%d%d%d)", "%1'"):reverse():gsub("^'", ""))
end

local function note(number) return NOTES[number % 12 + 1] .. (floor(number / 12) - 1) end

local function controller(number)
  local name = CONTROLLERS[number]
  if name then return format("%s (%d) = ", name, number) end
  local low = number >= 32 and number < 64
  if low then
    local base = CONTROLLERS[number - 32]
    return format("%s, LSB (%d) = ", base or ("Controller " .. number - 32), number)
  end
  return format("Controller %d = ", number)
end

local function mode(number, value)
  local name = MODES[number]
  if number == 122 then
    if value == 0 then return name .. " off" end
    if value == 127 then return name .. " on" end
  elseif number == 126 then
    return format("%s, %d channels", name, value)
  elseif value == 0 then
    return name
  end
  return format("%s, value %d", name, value)
end

local function channel_text(status, first, second)
  local kind, channel = floor(status / 16), status % 16 + 1
  if kind == 0xB and first >= 120 then return format("Channel mode, channel %d: %s", channel, mode(first, second)) end
  local lead = format("%s, channel %d: ", CHANNEL_KINDS[kind].name, channel)
  if kind == 0x8 or kind == 0x9 then return format("%s%s, velocity %d", lead, note(first), second) end
  if kind == 0xA then return format("%s%s, pressure %d", lead, note(first), second) end
  if kind == 0xB then return lead .. controller(first) .. second end
  if kind == 0xC then return lead .. "program " .. first end
  if kind == 0xD then return lead .. first end
  local bend = first + 128 * second - 8192
  return lead .. (bend < 0 and "-" or "") .. grouped(math.abs(bend))
end

local function common_text(status, first, second)
  if status == 0xF1 then
    return format("Time code quarter frame: %s, %d", QUARTERS[floor(first / 16)], first % 16)
  end
  if status == 0xF2 then return "Song position: " .. grouped(first + 128 * second) end
  return "Song select: " .. first
end

local function channel_fields(emit, status, data, at)
  local kind = floor(status / 16)
  local function field(k, cls, value) emit(at[k].b, at[k].e, ROW_FIELDS, cls, value or data[k]) end
  local k = #data
  if kind == 0x8 or kind == 0x9 then
    field(k, k == 1 and CLASS.NOTE or CLASS.VELOCITY)
  elseif kind == 0xA then
    field(k, k == 1 and CLASS.NOTE or CLASS.PRESSURE)
  elseif kind == 0xB then
    field(k, k == 1 and CLASS.CONTROLLER or CLASS.VALUE)
  elseif kind == 0xC then
    field(k, CLASS.PROGRAM)
  elseif kind == 0xD then
    field(k, CLASS.PRESSURE)
  elseif k == 2 then
    emit(at[1].b, at[2].e, ROW_FIELDS, CLASS.BEND, data[1] + 128 * data[2])
  end
end

local function common_fields(emit, status, data, at)
  local k = #data
  if status == 0xF1 then
    emit(at[1].b, at[1].e, ROW_FIELDS, CLASS.VALUE, data[1])
  elseif status == 0xF3 then
    emit(at[1].b, at[1].e, ROW_FIELDS, CLASS.SONG, data[1])
  elseif k == 2 then
    emit(at[1].b, at[2].e, ROW_FIELDS, CLASS.POSITION, data[1] + 128 * data[2])
  end
end

local function id_length(id) return id[1] == 0 and 3 or 1 end

local function exclusive_head(x)
  if x.pieces > 0 then return "System exclusive, continued" end
  local id = x.id
  if #id == 0 then return "System exclusive, empty" end
  if #id < id_length(id) then return "System exclusive" end
  if UNIVERSAL[id[1]] then return "System exclusive, " .. UNIVERSAL[id[1]] end
  local parts = {}
  for k = 1, #id do parts[k] = format("0x%02X", id[k]) end
  return "System exclusive, maker " .. concat(parts, " ")
end

local function hex_list(values)
  local parts = {}
  for k = 1, #values do parts[k] = format("%02X", values[k]) end
  return concat(parts, " ")
end

local function decode(sig, emit)
  local BOUNDARY = sig.BOUNDARY
  local input = sig.inputs["in"]
  local running, pending, exclusive = nil, nil, nil
  local seen, ignored = false, false

  local function forget()
    running, pending, exclusive = nil, nil, nil
    seen, ignored = false, false
  end

  local function message(b, e, text) emit(b, e, ROW_MESSAGES, CLASS.MESSAGE, text_value(text)) end

  local function piece(x, last_end, last)
    local bytes = #x.data > 0 and x.data or (x.pieces == 0 and #x.id < id_length(x.id) and x.id) or nil
    local text
    if x.pieces > 0 and bytes == nil then
      text = "System exclusive, end"
    else
      text = exclusive_head(x)
      if bytes and #bytes > 0 then text = text .. ": " .. hex_list(bytes) end
    end
    if not last then text = text .. ", more" end
    message(x.begin, last_end, text)
    x.pieces, x.data, x.begin = x.pieces + 1, {}, nil
  end

  local function exclusive_data(b, e, value)
    local x = exclusive
    x.begin = x.begin or b
    if #x.id < id_length(x.id) then
      x.id[#x.id + 1] = value
      x.id_begin = x.id_begin or b
      if #x.id == id_length(x.id) then
        local maker = 0
        for k = 1, #x.id do maker = maker * 256 + x.id[k] end
        emit(x.id_begin, e, ROW_FIELDS, CLASS.MAKER, maker)
      end
      return
    end
    x.data[#x.data + 1] = value
    emit(b, e, ROW_FIELDS, CLASS.DATA, value)
    if #x.data == PIECE then piece(x, e, false) end
  end

  local function status_byte(b, e, status)
    local was_seen = seen
    seen, ignored = true, false
    if exclusive then
      if status == END_OF_EXCLUSIVE then
        emit(b, e, ROW_FIELDS, CLASS.STATUS, status)
        exclusive.begin = exclusive.begin or b
        piece(exclusive, e, true)
        exclusive = nil
        return
      end
      emit(exclusive.begin or b, e, ROW_ERRORS, CLASS.NO_END)
      exclusive = nil
    elseif pending and (pending.explicit or #pending.data > 0) then
      emit(pending.begin, e, ROW_ERRORS, CLASS.CUT, text_value(pending.kind.name:lower()))
    end
    running, pending = nil, nil

    if status < EXCLUSIVE then
      local middle = b + floor((e - b) / 2)
      if middle > b then emit(b, middle, ROW_FIELDS, CLASS.CHANNEL, status % 16 + 1) end
      emit(middle, e, ROW_FIELDS, CLASS.STATUS, status)
      running = status
      pending = { status = status, kind = CHANNEL_KINDS[floor(status / 16)], begin = b, explicit = true, data = {}, at = {} }
      return
    end
    emit(b, e, ROW_FIELDS, CLASS.STATUS, status)
    if status == EXCLUSIVE then
      exclusive = { begin = b, id = {}, data = {}, pieces = 0 }
    elseif COMMON_KINDS[status] then
      pending = { status = status, kind = COMMON_KINDS[status], begin = b, explicit = true, data = {}, at = {} }
    elseif status == 0xF6 then
      message(b, e, "Tune request")
    elseif status == END_OF_EXCLUSIVE then
      if was_seen then emit(b, e, ROW_ERRORS, CLASS.END_WITHOUT_START) end
    else
      ignored = true
      emit(b, e, ROW_ERRORS, CLASS.UNDEFINED, status)
    end
  end

  local function data_byte(b, e, value)
    if exclusive then return exclusive_data(b, e, value) end
    if pending == nil and running then
      pending = { status = running, kind = CHANNEL_KINDS[floor(running / 16)], begin = b, data = {}, at = {} }
    end
    if pending == nil then
      if seen and not ignored then emit(b, e, ROW_ERRORS, CLASS.NO_STATUS, value) end
      return
    end
    local p = pending
    local k = #p.data + 1
    p.data[k], p.at[k] = value, { b = b, e = e }
    local channel = p.status < EXCLUSIVE
    if channel then
      channel_fields(emit, p.status, p.data, p.at)
    else
      common_fields(emit, p.status, p.data, p.at)
    end
    if k == p.kind.data then
      message(p.begin, e, (channel and channel_text or common_text)(p.status, p.data[1], p.data[2]))
      pending = nil
    end
  end

  while true do
    local b, e, kind, value, flags = input.next()
    if b == nil then break end
    local damaged = flags % 2 == 1
    if kind == BOUNDARY then
      if not damaged then forget() end
    elseif damaged then
      emit(b, e, ROW_ERRORS, CLASS.DAMAGED)
      forget()
    else
      value = value % 256
      if value >= FIRST_REAL_TIME then
        if REAL_TIME[value] then
          emit(b, e, ROW_REAL_TIME, REAL_TIME[value])
        else
          emit(b, e, ROW_ERRORS, CLASS.UNDEFINED, value)
        end
      elseif value >= 0x80 then
        status_byte(b, e, value)
      else
        data_byte(b, e, value)
      end
    end
    sig.settle((exclusive and exclusive.begin) or (pending and pending.begin) or b)
  end
end

local function classes()
  local all = { { id = CLASS.MESSAGE, name = "", format = "text", role = "data", rows = { ROW_MESSAGES } } }
  local function add(row, id, name, role, format_name, digits)
    all[#all + 1] = { id = id, name = name, role = role, format = format_name, hex_digits = digits, rows = { row } }
  end
  add(ROW_FIELDS, CLASS.STATUS, "Status", "control", "hex", 2)
  add(ROW_FIELDS, CLASS.CHANNEL, "Channel", "address", "decimal")
  add(ROW_FIELDS, CLASS.NOTE, "Note", "data", "decimal")
  add(ROW_FIELDS, CLASS.VELOCITY, "Velocity", "data", "decimal")
  add(ROW_FIELDS, CLASS.CONTROLLER, "Controller", "address", "decimal")
  add(ROW_FIELDS, CLASS.VALUE, "Value", "data", "decimal")
  add(ROW_FIELDS, CLASS.PRESSURE, "Pressure", "data", "decimal")
  add(ROW_FIELDS, CLASS.PROGRAM, "Program", "data", "decimal")
  add(ROW_FIELDS, CLASS.BEND, "Pitch bend", "data", "hex", 4)
  add(ROW_FIELDS, CLASS.POSITION, "Song position", "data", "hex", 4)
  add(ROW_FIELDS, CLASS.SONG, "Song", "data", "decimal")
  add(ROW_FIELDS, CLASS.MAKER, "Maker", "address", "hex", 2)
  add(ROW_FIELDS, CLASS.DATA, "Data byte", "data", "hex", 2)
  add(ROW_REAL_TIME, CLASS.CLOCK, "Timing clock", "control")
  add(ROW_REAL_TIME, CLASS.START, "Start", "control")
  add(ROW_REAL_TIME, CLASS.CONTINUE, "Continue", "control")
  add(ROW_REAL_TIME, CLASS.STOP, "Stop", "control")
  add(ROW_REAL_TIME, CLASS.SENSING, "Active sensing", "info")
  add(ROW_REAL_TIME, CLASS.RESET, "System reset", "control")
  add(ROW_ERRORS, CLASS.NO_STATUS, "Data byte without status", "error", "hex", 2)
  add(ROW_ERRORS, CLASS.CUT, "Message cut", "error", "text")
  add(ROW_ERRORS, CLASS.DAMAGED, "Damaged byte", "error")
  add(ROW_ERRORS, CLASS.UNDEFINED, "Undefined status", "error", "hex", 2)
  add(ROW_ERRORS, CLASS.NO_END, "System exclusive without end", "error")
  add(ROW_ERRORS, CLASS.END_WITHOUT_START, "End of system exclusive without start", "error")
  return all
end

decoder {
  name = "midi",
  display = "MIDI",
  version = "0.6.0",
  protocols = { "uart" },
  inputs = { { name = "in", description = "bytes of MIDI line", type = "words", width = 8, display = "Input" } },
  classes = classes(),
  rows = { { id = ROW_MESSAGES, name = "Messages" }, { id = ROW_FIELDS, name = "Fields" },
           { id = ROW_REAL_TIME, name = "Real time" }, { id = ROW_ERRORS, name = "Errors" } },
  late_samples = function(facts)
    return math.ceil(facts.sample_rate_millihertz / 1000 * SECONDS_OF_HALF_BYTE_WITH_ROOM)
  end,
  decode = decode,
}
