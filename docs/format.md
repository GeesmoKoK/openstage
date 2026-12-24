# Concert, patch and layout files

What OpenStage reads and writes, and how sure we are. Evidence: seven concerts from other people (95 property lists, 164 strip
files), kept outside the repository. "Inferred" marks a reading that fits every sample but that no file states.
OpenStage's output has not been opened in the original program.

## Bundle
```
X.concert/data.plist                 document options
          base.plistZ                zlib keyed archive: selection and global tuning (always 0 in the samples; copied, not read)
          workspace.layout/setupZ.layout   zlib keyed archive: screen controls and hardware
          Concert.patch/data.plist   concert level; `nodes` lists the child folders in order
          Concert.patch/A.patch/...  set (has `nodes`) or patch; one .cst per channel strip
          openstage.json             ours, only when needed
          Media/                     ours: files used by OpenStage processors and backgrounds
```
A `.patch` is one such folder with its children. A `.layout` is a folder with `setupZ.layout`; a bare file is read too. An empty
name means the folder's name.

## Rules
- Each property list keeps key order, number types and widths. A file whose meaning did not change is written with the bytes it had.
  Otherwise only the fields that differ are set. Files we do not know follow their patch.
- After writing, the new bundle is read back and compared with the model. What the format cannot hold goes to `openstage.json`
  as a merge patch: `doc`, `layout`, `nodes` by folder path, `strips` by UUID. It wins on reading.
- Saving builds a sibling folder, swaps by renaming, and removes the old version last. A folder that is not a concert is never replaced.
- Folder and file names must be single plain components; links are not followed; sizes, depth and counts are limited. A damaged
  property list or layout is an error that names it; a damaged strip file is a warning and its bytes are kept.

## Values
- **Fader**: integer, top byte 0..127 with 24 fraction bits; 90 is 0 dB, 127 is +6 dB. Sends use position/127. We use
  gain = (value/90)^2, which meets both ends; the curve between them is inferred. Normalized volume and send values in
  mappings are the file's position 0..1, so 0 dB is 0.7087.
- **Buses** are 0-based in the file, 1-based in the model. Buses private to a patch start at 64, so the model has numbers above 64.
  Bus 0 in the model is an empty send; input or output -1 is none.
- **Send mode** is always 1; read as post pan (inferred). **Metre** denominator is a power of two exponent.
- **Tuning** mode -1 is "not set", 0 equal; other modes never seen.

## Channel strip (.cst)
A header (`OCuA`), blocks (`UCuA`) and an end mark; each length is at byte 28 plus 36. Header byte 40 is the kind: 40 audio, 42 aux,
43 instrument, 46 master, 4C output (hex). Block word 40 is the kind: 1 instrument or audio plug-in, 2 MIDI plug-in, 5 channel, 7 keyed archive;
word 42 is the order. In plug-in blocks: setting name at 50, name at 156 (12 characters), byte 148 = 1 is bypass (inferred: it
agrees with 31 plug-ins and one mapping). Instrument strips have the instrument at order 0.
The archives hold the strip's UUID and its layer: key and velocity range, floating split, transpose, two graphs, keyboard index.
In the key graph 0.5 leaves the velocity as it is (inferred). Plug-ins become slots with id `foreign`; `Slot::state` is their block.
If a slot is given one of our processors and keeps that block, the original plug-in stays in the file.

## Mappings
One keyed archive per control. Fader 7, expression 11 (one sample), sends 28 and up; plug-in slot and parameter; bypass (56 + slot,
`paramId` -1 in the model); MIDI controller; level meter. An empty list blocks the level above.
Actions: 0 previous patch, 1 patch name, 2 next patch, 3 previous set, 4 set name, 5 next set, from button labels and stored
previews. Others (7, 9 and 26 occur) stay raw: action None, number in `paramId`, and a warning.
Ranges of plug-in parameters are in the plug-in's own units: kept, but read as the full range, with a warning.
Pan, mute, solo and unlisted actions have no known number; those mappings live in `openstage.json`.

## Layout
140 units wide, origin at the bottom left. Controls on a tilted shelf are projected from the front; the place is approximate for
tall keyboards. Hardware: controller number, channel (0 all), port name; -1 with 14 bits is pitch bend, type 64 notes, type 6 relative
(its flavour is inferred). Colours become the nearest of our swatches. Named textures and icons are not used: such
backgrounds get our plain style. Only a picture stored inside the concert is shown, from the user's cache folder.

## Not understood, kept
Controller transform with input -7 (in every strip), folder colours, icon numbers, smart control layouts, looper data and
setting-name mappings, plug-in parameters and states, window state, the preview picture.
