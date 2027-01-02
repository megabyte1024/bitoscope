# Triggers

> [!WARNING]
> Software triggers are still an experimental feature. How they work, how they are edited and the format
> of trigger files can change in future versions.

A trigger is a row of 1 to 8 steps. The capture triggers at the sample where the last step
completes, after all others completed in order. It is evaluated in software on every sample, on any
supported analyzer.

The same trigger is used by the lane buttons, the Trigger view, the timing diagram, a JSON file and
the command line.

## Kinds of step

| Step | Conditions | Completes |
|---|---|---|
| Edge | rising, falling or either, on one line or any one of several; or all of several within a time (0: on the same sample). Optional levels of other lines and a value of a bus, both read at the edge or a set time before or after it | at the edge or, if levels and value are read after it, where they are read; "all within": at the last edge |
| Pulse | high or low; shorter than, longer than, between, outside | shorter, between: at its end; longer: once the time has passed |
| Interval | time between two edges (rising, falling or either): shorter than, longer than, between, outside | at the second edge; longer: once the time has passed |
| Quiet | no edge on one or more lines for a time | once the time has passed |
| Pattern | levels of several lines and/or a bus value (is, is not, range, outside range, below, above): holds, is entered, is left, has held for a time, or lasted some time | at once, at entry, at exit, or once the time has passed |
| Edge count | edge number N, more than N, fewer than N, between, outside. Counted after a pause, after the step before, between two edges of another line, or while a level lasts | number N: at edge N; more: at edge N + 1; fewer, between: where counting ends |
| Setup and hold | a data line changes less than a setup time before a clock edge, or less than a hold time after it | at the later of the two edges |
| Wait | a time since the step before | when it has passed |
| Decoded | items of a decoder row: values, names such as NACK, text, or a number; see "Decoded steps" | at the end of the last item |
| Any of | several of the kinds above | with the first that completes |

"Outside" of a width or count is exactly what "between" leaves out; "between" includes both limits.
Counting after the step before knows only "number N" and "more than N".
Between two edges of another line, and while a level lasts, an edge on the very sample where counting
begins is not counted, one on the sample where it ends is. At a low sample rate chip select and the
first clock edge can fall on one sample, and one clock less is counted: "not exactly 8 clocks" then
fires on a good transfer. Use a higher rate, or let 7 pass as well.

Every step can also have:

| Condition | Meaning |
|---|---|
| within T | completes at most T after the step before |
| not before T | completes at least T after the step before |
| while | levels that hold all the time from the step before until this one completes |
| without | lines that have no edge, no rising edge or no falling edge in that time |

## What the words mean

**then.** Each step completes at least one sample after the step before, at any later time unless
limited. What a step measures (a pulse, a gap) may begin on the very sample where the step before
completed: in "CS falls, then CS is low for longer than 1 ms" the low level is the one this edge
begins. The same holds for a value read before its edge: an edge that comes sooner after the step before
than this reading time does not count.

**within, not before.** Both count from the sample where the step before completed. For step 1 they
count from Run, the start of the capture. A step that waits for something that lasts (quiet, held for,
longer than, wait) completes at the first sample where it holds and "not before" has passed: "quiet for
500 us, not before 1 ms" completes at 1 ms on a line that is quiet all the time. Any other step that is
too early does not count.

**while, without.** Checked on every sample after the step before, up to and including the one where
the step completes.

**As soon as it is certain.** A pulse or interval that is too long is reported when the time has
passed, not when it ends. So a stuck line or a dead clock is found while it is stuck, also if it was
stuck before Run: "quiet for 1 s" and "longer than 1 s" count from Run, and in a later step from the
step before. An interval that is too long needs no first edge.

**Start of capture.** It is not an edge. A pulse cut by it is never "shorter than" or "between".
A level condition ("RX is low") can complete on the first sample.

**Step 1.** Its times count from Run. Whenever its "while" or "without" is broken, it begins anew
from that sample.

**Several attempts at once.** The trigger follows every way through the steps. RESET pulses at 0 ms
and 4 ms, CS falls at 6 ms, limit "within 5 ms": it fires, because the second pulse is in time.

**Edge count after a pause.** The first edge after a pause is number 1. A clock that already runs at
Run is counted only after its first pause. Edges exactly the pause time apart belong to one group.

**Times and samples.** Times are stored exactly and rounded to samples of the sample rate when the
capture starts. Everything is exact to one sample. A time that no whole number of samples can meet is
refused with a message that names the sample time.

**Trigger position.** The trigger can fire once the part kept before it is full; earlier steps may
lie in that part. If the steps look further back than you keep, the trigger still works, but the
capture does not hold its first steps. The Trigger view warns about this.

## Building a trigger in the window

**Lane buttons** (rising, high, falling, low, either) make a trigger of one step: edges on any of the
chosen lines, while all chosen levels hold. They show the same trigger as the Trigger view. When it has
steps they cannot express they are grayed, and lanes that it uses show the numbers of their steps
instead: click them to see the step.

**Cards.** The Trigger view (flag icon) shows one card per step and the whole trigger as a sentence.
"+ Add step" adds a card; "within" and "not before" sit between two cards. "more" on a card shows its
rarer settings: "within" and "not before" of step 1, "all within" and "+ value" of an edge. Times are
typed as `200 us` or `1.5 ms`. Ctrl+Up and Ctrl+Down move the selected card, Delete removes it.
"Before and after trigger" sets the share of the capture length kept before the trigger.

**Timing diagram** ("Timing diagram and graph", or View > Trigger timing) shows the steps as in a
datasheet. Hatched means "any level". Cards, sentence and diagram are one trigger.

| Mouse | Result |
|---|---|
| Click hatched gap, middle | new edge step there |
| Click hatched gap between two steps, near its lower or upper line | "while" low or high; click again for other level, "no edge", any |
| Click an edge, or a gap "no rising edge" of an interval | rising, falling, either |
| Click at a step's column near a line | level at that edge |
| Drag along a gap, low or high | pulse; type its time |
| Drag along a gap, middle | quiet; type its time |
| Drag an edge or step number | change order |
| Drag an edge onto an edge of the same line in the neighbor step | pulse, or interval for two equal directions |
| Click a time | type it: `< 5 ms`, `> 1 ms`, `1 ms to 2 ms` |
| Delete over a line, level, value or limit | remove it |

Keys: Tab and arrows move, Enter is the click, Delete removes, Ctrl+Left and Ctrl+Right move the
step. Ctrl+Z and Ctrl+Y undo and redo changes of the trigger. "+ Line" adds a row to draw on.
"Any of", pauses and other things that cannot be drawn exactly appear as a block: edit them on the
card.

**From the signal.** Right-click an edge, pulse or long level in a capture (or point at it and press
T or the menu key) and choose "Trigger on this". The menu shows the sentence first.

- Edge: an edge step.
- Pulse: its width less and plus 10 % (rounded outward).
- Long level: quiet for 90 % of its length.

"Add to trigger as step N" (or Shift) appends it instead of replacing. "Take from selected signal"
above the timing diagram turns the edges between the two cursors into steps: choose the lines,
optionally "With levels", and read the sentence before "Use". Measured times become "within" with 20 %
spare. Edges at most 2 samples or 20 ns apart become one "all within" step. At most 8 steps.

**Why does it not fire?** While a trigger of two or more steps waits, each card says how often its step was
reached ("seen 1'245 times", "never seen"). The Graph tab draws the steps as a state graph, fills the step
it waits at, and shows on dashed arrows what throws an attempt back (a "within" that passed, a lost
"while" level, a "without" edge). The counts stay after Stop.

## Decoded steps

A decoded step waits for items of a decoder row, such as SPI bytes, an I2C address or UART text. Any
decoder can be used, also one that reads another decoder. The decoder runs beside the capture, and the
trigger lands on the exact sample, although it is found a little later.

A step waits for items that follow each other directly in one row. It completes at the end of the last
one, as its lane shows it: a UART byte ends before its stop bit, an I2C byte before its ACK. Marks
such as start, stop and bits are skipped unless named. Only items that begin when the step before has
completed, or later, count.

### In the window

**On a card.** Choose the kind "Decoded" for a step. Choose the decoder (those of the Decoders view
come first; "Add decoder..." opens that view) and the "Row", then type the items. Below the field,
each item shows as it was understood, or a message marks the mistake. "at any item", "at first item",
"at item number" and "repeating from item" say where the items may begin, counted from the step before
(for step 1: from Run). "+ while" and "+ without" work as on every card; "more" adds "+ number".
The trigger keeps a copy of the decoder's settings. In a new trigger the copy follows the decoder of the
Decoders view; a trigger that was saved or comes from a file keeps its copy until you choose a decoder
again. In the timing diagram a decoded step is a box on the decoder's row.

**From a capture.** Right-click an item on a decoder row and choose "Trigger on this". With the
pointer between the two cursors, the items of that row that lie wholly between them are taken (at most
256). The menu shows the sentence first; "Add to trigger as step N" appends it. The new step starts at
any item. T and the menu key work on channel lanes only.

**Items to type.** Values are hexadecimal, with all their digits (a byte has 2), also where the lane shows
a decimal number. Separate entries by spaces or commas.

| Entry | Matches |
|---|---|
| `9F` | this value |
| `4?`, `?F` | any digit in place of `?` |
| `??` | any item, also one without a value, such as NACK or a framing error |
| `not 00`, `below 10`, `above 80` | a range of values |
| `10 to 1F`, `not 10 to 1F` | inside, or outside, a range |
| `"ERR"` | the bytes of this text, one item each |
| `x7` behind an entry | the entry repeated, such as `?? x7` |

A row with several kinds of item takes the kind in front, such as `Address write 50` or
`Data read not 00`; some kinds stand alone, such as `NACK` or `Stop`. The tooltip of the items field
lists the names of the chosen row.

**A number.** "+ number" compares 1 to 4 items as one number, such as the bytes of a converter result,
with "is", "is not", "is from", "is not from", "is below" or "is above". Say which item holds the high
digits and whether the number is signed. Limits are decimal or hex (`100'000`, `-5`, `0x3F`).

### In a file

`"decoders"` names each decoder and binds its channels to lines; keys and options are those of `-P`,
with options in `"options"`. The step names the decoder, its `"row"` and `"items"`:

```json
{
  "bitoscope_trigger": 1,
  "name": "SPI command 9F after chip select",
  "lines": {"CS": 3, "CLK": 4, "MOSI": 5},
  "decoders": {"flash": {"decoder": "spi", "cs": "CS", "clk": "CLK", "mosi": "MOSI"}},
  "steps": [
    {"edge": "CS", "direction": "falling"},
    {"decoded": "flash", "row": "MOSI", "items": ["9F"], "start": "first", "while": {"CS": "low"}}
  ]
}
```

| Key of a decoded step | Meaning |
|---|---|
| `"decoded"` | name of a decoder listed in `"decoders"` |
| `"row"` | row of its lane, such as `"MOSI"`, `"RX"` or `"Bytes"`; upper and lower case are the same |
| `"items"` | list of entries as above, or one text such as `"9F ?? ??"` |
| `"start"` | `"any"` (default), `"first"`, `{"item": 3}` or `{"item": 1, "every": 4}` |
| `"number_of"` | in place of `"items"`: a number of 1 to 4 items, with `"first"` (`"high"`, `"low"`), `"signed"`, `"kind"` and one of `"is"`, `"is_not"`, `"from"`/`"to"`, `"not_from"`/`"not_to"`, `"below"`, `"above"` |
| `"while"` | levels that hold from the step before until the step completes, as for every step |

In a file, text in quotes is written with escaped quotes: `"items": ["\"bitoscope\""]`. For example,
two bytes of SPI MISO as a number above 61'000 (the demo driver answers `EF 40` to the command `9F`):

```json
{"decoded": "flash", "row": "MISO", "number_of": 2, "above": 61000, "while": {"CS": "low"}}
```

Four examples that work with the demo driver at 1 MHz are beside this file:

| File | Waits for |
|---|---|
| `uart_text.json` | the text "bitoscope" on the 115200 baud line (channel 0) |
| `spi_read_id.json` | CS falls, then `9F` is the first byte of MOSI (channels 3 to 5) |
| `i2c_register_read.json` | register number `00` is written to address `50`, then this address is read (channels 13 and 14) |
| `flash_read_id.json` | an SPI flash is asked for its ID (`9F`) and answers with manufacturer `EF` (channels 3 to 6) |

```sh
bitoscope_cli --driver demo -c samplerate=1m --time 20ms --pre-time 5ms -C 3,4,5 \
  --trigger-file spi_read_id.json -P spi:cs=3:clk=4:mosi=5 -o read_id.h5
```

Use `-C 0` for `uart_text.json`, `-C 13,14` for `i2c_register_read.json` and `-C 3,4,5,6` for
`flash_read_id.json`.

### Decoders that read other decoders

A step can wait for what a higher decoder says, such as a command of an SPI flash or a packet that
begins with `01`. In the window, pick such a decoder like any other: it brings the decoders below it
along, and both follow the Decoders view. "Trigger on this" works on its rows too. Several steps may
name different levels of one stack, such as SPI `MOSI`, then `Fields` of the flash decoder.

In a file, an input stands beside the channels, as `DECODER.OUTPUT`: a name of `"decoders"` and an
output of that decoder, as for `-P`. The order of the decoders does not matter:

```json
{
  "bitoscope_trigger": 1,
  "name": "Flash answers 9F with manufacturer EF",
  "lines": {"CS": 3, "CLK": 4, "MOSI": 5, "MISO": 6},
  "decoders": {
    "bus": {"decoder": "spi", "cs": "CS", "clk": "CLK", "mosi": "MOSI", "miso": "MISO"},
    "flash": {"decoder": "spi_nor_flash", "in": "bus.transfers"}
  },
  "steps": [{"decoded": "flash", "row": "Fields", "items": ["Opcode 9F", "Manufacturer EF"]}]
}
```

`Opcode 9F` names the kind, because `9F` alone would also fit a data byte of the same row. If a line
has the name of an output, such as a line called `bus.transfers`, write the input in
`"inputs": {"in": "bus.transfers"}`.

A packet that begins with `01`, on COBS over UART:

```json
{
  "bitoscope_trigger": 1,
  "name": "Packet begins with 01",
  "lines": {"RX": 4},
  "decoders": {
    "link": {"decoder": "uart", "rx": "RX", "options": {"baudrate": 115200}},
    "packets": {"decoder": "cobs", "in": "link.rx"}
  },
  "steps": [{"decoded": "packets", "row": "Data", "items": ["Delimiter", "01"]}]
}
```

`Delimiter` ends the packet before, so `01` is the first byte of the next one. The first packet of a
capture has no delimiter before it.

The rows `Errors` of COBS and SPI NOR flash cannot trigger: some of what they show is certain only
when the next byte or chip select has come, any time later. A row `Commands` of the flash decoder
completes when chip select rises.

### While it waits

The capture keeps the signal until the decoder has answered. It therefore needs memory for at least
500 ms (below 65 kHz: 32'768 samples) after the trigger position, even if you keep less, and for a copy of
the decoder's lines. If that does not fit, the start is refused or warned about, and the message names
these samples or bytes.

A decoder that is further behind than this ends the capture, and nothing is saved:

`trigger cannot go on at sample N: decoder 'spi' is 500 ms behind: use lower sample rate or trigger
without it`

The name is the kind of decoder; where the trigger calls it otherwise, the message adds that, such as
`('flash' in trigger)`. Use a lower sample rate, or a trigger without the decoder. A decoder starts
with the capture: one that starts in the middle of a UART frame may misread the first bytes.

### Refused before the start

On a card the message stands at its step; on the command line it names the step or the decoder. Correct
the card or the file:

| Message is about | What to do |
|---|---|
| decoder is not available | install it, or name one of those listed |
| no row of that name, row made from words of another row, row that needs a line | take a row the message names, or add the line to the decoder |
| item does not fit: too few digits, too large (an I2C address is 7 bits: `Address write 50`, not `Address write A0`), no such kind in this row | type the item as the lane shows it; the message says what fits |
| no such channel or option of the decoder, or a value that the option does not allow | take one that the message lists |
| sample rate too low for the decoder, such as for the baud rate | raise the sample rate |
| line that is not captured | select its channel (`-C`, or "Capture channel" on the card) |
| input is required, or names a decoder without output | write `"in": "bus.transfers"`, or add the decoder below in the Decoders view |
| no such input or output, wrong type or width, decoder is designed for other decoders, output needs a line | take an output the decoder can read and bind its line |
| decoders read each other in circle, or a decoder reads its own output | let each decoder read a decoder below it |
| decoder "does not tell how far it has read", or a row that "comes any time after it has ended" | see "Decoders of your own" |

## Matches in the capture on screen

While the Trigger view is shown, the trigger is run over the capture on screen: number of matches,
F4 and Shift+F4 step through them, and "Save as table..." in the "..." menu beside them writes them as
CSV. A condition that stays true counts once. This is a fast way to check a trigger before waiting for a
rare event. The search starts at the first sample of the capture, so steps that happened before it are
not seen.

With decoded steps, items of a decoder lane with the same decoder, options and lines are used;
otherwise the decoder runs once over the capture in the background ("Decoding SPI to look for
matches: N %"). `--open` runs it over the file. A match is at the end of the last item, where the
armed trigger lands. The decoder begins at the first sample of the capture: a UART that starts in the
middle of traffic may misread the first bytes, and a match among them is not found.

## Saved triggers

The list at the top of the Trigger view holds your saved triggers and the examples of the program. "Save"
is beside it. The "..." menu has "Save as...", "Rename...", "Delete...", "Open file...", "Open folder" and
"New trigger". Each trigger is one JSON file:

| System | Folder |
|---|---|
| Linux | `~/.config/bitoscope/triggers/` (or under `$XDG_CONFIG_HOME`) |
| Windows | `%APPDATA%\bitoscope\triggers\` |

To share a trigger, send the file. When it is loaded, a line whose name matches a lane's name moves
to that lane's channel; other lines keep the file's channel, and the "Lines" section changes them.
If two lines would then share a channel, all lines keep the file's channels, and "Lines" says so.
A saved capture keeps a copy of its trigger.

## Trigger files

The full format with all keys is in the JSON Schema [trigger.schema.json](../trigger.schema.json),
also printed by `bitoscope_cli --trigger-schema`. Editors and scripts can validate against it.
Unknown keys are refused, not skipped, `"$schema"` too. Times are text with a unit (`ps`, `ns`, `us`,
`ms`, `s`, `min`, `h`). The decimal point is `.`, thousands are grouped only with an apostrophe.

Keys: `bitoscope_trigger` (1), `lines` (name to channel 0-31) and `steps` are required; `name`, `note` and
`decoders` are optional.

A short RESET pulse, then CS, then the flash clock stops:

```json
{
  "bitoscope_trigger": 1,
  "name": "Flash clock stops",
  "lines": {"RESET": 4, "CS": 1, "CLK": 0},
  "steps": [
    {"pulse": "RESET", "level": "low", "shorter_than": "10 us"},
    {"edge": "CS", "direction": "falling", "within": "5 ms"},
    {"quiet": "CLK", "for": "200 us", "while": {"CS": "low"}}
  ]
}
```

An SPI transfer that does not have exactly 8 clocks:

```json
{
  "bitoscope_trigger": 1,
  "name": "SPI transfer is not 8 clocks",
  "lines": {"CS": 0, "CLK": 1},
  "steps": [
    {"edge_count": "CLK", "direction": "rising", "outside": [8, 8], "while_level": {"CS": "low"}}
  ]
}
```

A write of 0x3F to a 6 bit bus, followed by data that breaks setup or hold at the rising edge of WR
(needs 100 MS/s or more):

```json
{
  "bitoscope_trigger": 1,
  "name": "Write of 0x3F with bad setup or hold",
  "lines": {"WR": 0, "D0": 1, "D1": 2, "D2": 3, "D3": 4, "D4": 5, "D5": 6},
  "steps": [
    {"edge": "WR", "direction": "falling",
     "value": {"bus": ["D0", "D1", "D2", "D3", "D4", "D5"], "is": "0x3F"}},
    {"setup_hold": "WR", "direction": "rising", "data": ["D0", "D1", "D2", "D3", "D4", "D5"],
     "setup": "20 ns", "hold": "10 ns", "within": "1 us"}
  ]
}
```

A watchdog: the interrupt is missing for over 2 ms, or two strobes fall together while EN is high
(needs 50 MS/s or more):

```json
{
  "bitoscope_trigger": 1,
  "name": "IRQ missing or double strobe",
  "lines": {"IRQ": 0, "STB1": 1, "STB2": 2, "EN": 3},
  "steps": [
    {"any_of": [
      {"interval": "IRQ", "direction": "rising", "longer_than": "2 ms"},
      {"edge": {"STB1": "falling", "STB2": "falling"}, "all_within": "20 ns", "levels": {"EN": "high"}}
    ]}
  ]
}
```

More examples that work with the demo driver at 1 MHz are beside this file:

| File | Waits for |
|---|---|
| `pwm_pulse_width.json` | end of a high pulse of 60 us to 70 us (channel 25) |
| `spi_long_transfer.json` | 33rd rising clock edge after CS falls: a transfer longer than four bytes (channels 3 and 4) |
| `spi_two_transfers.json` | a transfer that begins within 500 us after the end of one that took at most 200 us (channel 3) |

## Command line

```sh
# one step: CS (channel 3) falls
bitoscope_cli --driver demo -c samplerate=1m --time 100ms -C 3,4 --trigger 3=f -o cs.h5

# a file, with 10 ms kept before the trigger, give up after 5 s
bitoscope_cli --driver demo -c samplerate=1m --time 100ms -C 3,4 \
  --trigger-file spi_two_transfers.json --pre-time 10ms --trigger-timeout 5 -o spi.h5

# try a trigger on a saved capture, no analyzer needed
bitoscope_cli --open spi.h5 --trigger-file spi_two_transfers.json --matches-to matches.csv
```

| Option | Meaning |
|---|---|
| `--trigger SPEC` | `CHANNEL=CONDITION[,...]`, condition `r`, `f`, `e`, `0`, `1`. Edges: any of them. Levels: all of them, at that edge. Levels only: fires as soon as they hold |
| `--trigger-file FILE` | trigger of a file, in place of `--trigger`; checked against `-C` and the sample rate before the device is touched |
| `--trigger-line NAME=CHANNEL` | put a line of the file on another channel; repeatable |
| `--pre-samples N`, `--pre-time T`, `--capture-ratio P` | part of the length kept before the trigger (at most one; default 0) |
| `--trigger-timeout S` | seconds to wait; 0 (default) waits forever |
| `--repeat N` | N captures one after another, each waits for the trigger anew; 0: until Ctrl+C. `-o spi.h5` writes `spi_0001.h5`, `spi_0002.h5` and so on |
| `--open FILE` | search a saved capture; without `--trigger` or `--trigger-file`, with the trigger the capture keeps |
| `--open-device N` | device of FILE to search, counted from 1; needed only when FILE holds several |
| `--matches-to FILE.csv` | all matches as `number,sample,time_s,width_s` (at most 100 are printed). `time_s` counts from the trigger of the capture, else from its first sample; `width_s` is the width that a last step such as a pulse has measured, else empty |
| `--trigger-schema` | print the format of trigger files |
| `--decoder-dir DIR`, `--decoder-plugin NAME`, `--decoder-script-dir DIR` | where decoders of decoded steps are found, as for `-P` |

When a trigger of several steps does not fire, one line says how far it got:
`step 1 seen 1'245 times, step 2 never seen`.

| Exit code | Capture | `--open` |
|---|---|---|
| 0 | whole length captured | at least one match |
| 1 | failed, too little memory to start, output file exists already, or trigger never fired (timeout, Ctrl+C): nothing saved | no match, file cannot be read, or decoder fails |
| 2 | command line or trigger refused, also by a decoder of the trigger: nothing started | command line, device choice or trigger refused, also by a decoder of the trigger |
| 3 | memory filled first, short capture kept | - |

## Limits

- 8 steps, each "any of" with up to 32 parts; 32 lines on captured channels 0 to 31, and 32 decoders. A
  bus has up to 32 lines, the first one is bit 0.
- Resolution is one sample. A pulse shorter than a sample cannot be seen reliably.
- The trigger sample is exact, but the program looks at the signal in blocks of about 2 ms, and at
  least 8'192 samples. At low rates it notices the trigger that much later (8 ms at 1 MHz, 0.8 s at
  10 kHz).
- A trigger of several steps may have to remember events. It gets up to 64 MiB, which counts in the
  memory check before the start. If that is not enough, the capture ends with a message naming the
  step: use a shorter time or a rarer event.
- Refused before the start: a line that is not captured, a step that is not finished, a time below
  one sample, a step that takes longer than its "within", two rising (or falling) edges less than
  2 samples apart, a value that does not fit its bus.
- A decoded step takes at most 256 items.
- A trigger file is at most 1 MiB. A saved capture keeps its trigger only up to 64 KiB of text.

## Decoders of your own

A decoder that reads lines, or other decoders, can be a trigger:

- It says how late its results can be. A decoder that emits a result only after it has searched
  beyond the result's end (a frame decoder that emits its parts once the frame is complete) says the
  most samples that lie between: `bitoscope_reply_late_samples()` in the check (C), `lateSamples()`
  (C++) or `late_samples` (Lua). Without one of these the value is 0. A result that comes later than
  said ends the capture: "decoder 'x' tells row 'y' too late for trigger".
- A row whose results can come at any time after their end (such as an error known only from what
  follows) is listed in `told_late_rows` (C, Lua) or `toldLateRows` (C++). The host refuses a trigger
  on it; other rows of the decoder can be used. A result that a pause ends need not be late: a decoder
  of another one's items can wait for silence of a given length (`bitoscope_next_item_until()` in C,
  `nextUntil()` in C++, `next(until)` in Lua).
- It looks at most 500 ms ahead: `bitoscope_reply_look_ahead_samples()` (C), `lookAheadSamples()` (C++) or
  `look_ahead_samples` (Lua).
- It is built with the present plugin kit; an older one "does not tell how far it has read".
- To let users type items, each class says which rows it stands in (`rows`), a value format (hex with its
  number of digits, or 7-bit address), and a name if a row holds several kinds. A value of format decimal
  is typed in hexadecimal too and cannot be compared as a number. Classes with the role start,
  stop or bit are skipped unless named. A row that needs a channel says so (`requires_channel`).
  A row made from words of another row cannot be a trigger.
- For a decoder that reads another one, the values of late results add up from the lowest decoder to
  it.
- What a decoder tells only because the signal has ended (such as a transfer or packet that was cut)
  does not count; a trigger that did not fire names it: "decoder 'x' told row 'y' only after signal had
  ended" ("output 'y'" where another decoder reads it).
