# Script: MIDI effects in JavaScript

The Script effect (`osg.script`) runs your JavaScript for every MIDI message of its strip. Put it in a MIDI FX slot, write, apply.
Without a script, or after an error, MIDI passes unchanged.

**Timing.** Scripts run beside the audio, never inside it. Every message leaves a fixed time after it arrived (parameter *Latency*,
1 to 50 ms, 10 at first), so distances between notes stay exact. Lower it for a tighter feel; if notes start to arrive unevenly, raise it.
One call may take 100 ms and loading 1 s at most: a longer one is stopped and the script is switched off, with the reason shown.

## Functions you write (all optional)
| Function | Called |
|---|---|
| `HandleMIDI(event)` | for every message. What you do not `send()` is dropped. Without this function everything passes. |
| `ProcessMIDI()` | once per audio block, after its messages; for things that happen by themselves |
| `ParameterChanged(index, value)` | when a parameter moves, and once for each one after loading |
| `Reset()` | when the effect is reset (panic, patch gone silent) |

## Events
`NoteOn`, `NoteOff` (both are `Note`): `pitch`, `velocity` · `PolyPressure`: `pitch`, `value` · `ControlChange`: `number`, `value` ·
`ProgramChange`: `number` · `ChannelPressure`: `value` · `PitchBend`: `value` from -8192 to 8191. All are `Event` and have `channel` (1-16) and
`beatPos` (the beat at which it arrived). Make one with `new NoteOn`, or copy with `new NoteOn(other)`.

| Method | Effect |
|---|---|
| `send()` | now |
| `sendAfterMilliseconds(ms)` | later |
| `sendAfterBeats(beats)` | later, at the current tempo |
| `sendAtBeat(beat)` | at a position; the first beat is 1. A position already gone means now. |
| `trace()`, `toString()` | writes it to the log / gives it as text |

Values are rounded and kept within 0-127. Send a note-off for every note-on you make.

## Other names
- `Trace(text)`: writes a line to the log.
- `GetTimingInfo()`: `playing`, `tempo`, `blockStartBeat`, `blockEndBeat`, `blockLength` (samples), `meterNumerator`, `meterDenominator`, and
  `cycling`, `leftCycleBeat`, `rightCycleBeat` (always off here). Beats also run while the transport is stopped.
- `MIDI`: `noteName(60)` is `"C3"`, `noteNumber("C3")` is 60, `ccName(n)`, `allNotesOff()`, `normalizeStatus`, `normalizeChannel`, `normalizeData`.
- `PluginParameters`: an array that becomes the effect's parameters (up to 128), which screen controls can be mapped to. Read with
  `GetParameter(nameOrIndex)`, write with `SetParameter(nameOrIndex, value)`. Each entry: `name`, `type` (`"lin"`, `"log"`, `"menu"`, `"checkbox"`,
  `"momentary"`, `"text"`), `minValue`, `maxValue`, `defaultValue`, `numberOfSteps`, `unit`, `valueStrings` (for menus). `"log"` moves like `"lin"`.

There is no access to files, network, timers or modules. `Idle()` and articulation IDs are not used. Declare functions and `PluginParameters` with
`function` and `var` at the top level.

## Example: every note once more, softer, an eighth later
```js
var PluginParameters = [{ name: "Level", type: "lin", minValue: 0, maxValue: 100, numberOfSteps: 100, defaultValue: 60, unit: "%" }];

function HandleMIDI(event) {
  event.send();
  if (event instanceof NoteOn) event.velocity = Math.max(1, event.velocity * GetParameter("Level") / 100);
  if (event instanceof Note) event.sendAfterBeats(0.5);
}
```
