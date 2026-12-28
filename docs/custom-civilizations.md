# Create a custom civilization

Start with a folder that passes `civilization validate` and a preview sheet
you can inspect. You need three original images and a description of your
civilization. Music is optional. A still portrait is enough for this step.

ReRevved Tools prepares and checks the package. You can add an
animated leader later. For modeling, animation, sound and test procedures,
use the [agent guide](ai_agents/custom-civilizations.md).
The civilization commands do not build a 3D leader, install files, launch
ReRevved or test gameplay.

For a first static package, follow the steps through the
[art checklist](#static-art-checklist), then
[try the package](#try-the-finished-package). The figure and voice are optional.

## Make a first package

Use the command line tool from a release or a
[local build](development.md#build-and-check). In PowerShell, set `$tool` to
the executable and `$work` to an existing work folder outside the checkout.
Put your PNGs in its `art` subfolder. Keep the same shell for the steps below.

```powershell
$tool = (Resolve-Path .\out\build\win-amd64-debug\rerevved-asset-cli.exe).Path
$work = 'C:\Work'
Set-Location -LiteralPath $work
& $tool civilization new northmen .
if ($LASTEXITCODE) { throw "Could not create a new package" }
```

`new` requires an existing parent and a new package folder. It writes
`mod.toml` and `civilization.toml` with stand-in values and reports the three
missing image slots. Edit those TOML files before validation.

Keep the folder name and `[mod]` id in sync. Choose a short id using lowercase
letters, digits and single internal hyphens. Keep the generated manifest
structure and set the display name and version. In `civilization.toml`,
replace the people, leader, team colour and 16 cities, capital first. Fill in
the four era lines and any starting bonus or special unit text. Check the
actual effects separately in play. The generated folder contains no gameplay
script. For a first art test, leave the bonus descriptions empty where
allowed. To implement bonuses, [declare the rules](ai_agents/custom-civilizations.md#give-a-description-a-gameplay-effect)
and keep the text consistent with them.

See the [package contract](file-formats.md#civilization-package) for the exact
keys and the [limits table](../res/civilization_limits.toml) for the defaults.
`new` reports the built-in dimensions and filenames. If you supply a
different table, take dimensions and destination names from that table
and use the same `--limits <file>` with `image`, `audio`, `validate` and
`preview`. The [command reference](user-guide.md#content-commands) covers
their inputs, outputs and failure codes.

## Add original images

Use an 8 bit RGB or RGBA PNG. Pixels are copied without scaling.

```powershell
& $tool civilization image .\art\icon.png --slot icon .\northmen\icon.dds
if ($LASTEXITCODE) { throw "Icon conversion failed" }
& $tool civilization image .\art\small.png --slot leader .\northmen\leader.dds
if ($LASTEXITCODE) { throw "Small portrait conversion failed" }
& $tool civilization image .\art\large.png --slot leader-large .\northmen\leader_large.dds
if ($LASTEXITCODE) { throw "Large portrait conversion failed" }
```

With the default limits, `icon` and `leader` are 128 by 128 pixels.
`leader-large` is 348 pixels high and at most 512 pixels wide. The writer makes
uncompressed 32 bit A8R8G8B8 DDS files. It never replaces an existing
destination.

For first contact use `music.mp3`. Later meetings use `music_short.mp3`
when present and otherwise reuse the first track. See "Civilization greeting music" in the
target title's `docs/modding-api.md`.

If you have greeting music, add it now. Otherwise skip to validation.

## Add greeting audio

Audio conversion copies MPEG Layer 3 frames without re-encoding. It removes an
ID3v2 tag at the start and an ID3v1 tag at the end.

```powershell
& $tool civilization audio .\art\greeting.mp3 --slot greet .\northmen\music.mp3
if ($LASTEXITCODE) { throw "Greeting music conversion failed" }
```

Run this second command only if you also have a short version.

```powershell
& $tool civilization audio .\art\greeting-short.mp3 --slot greet-short .\northmen\music_short.mp3
if ($LASTEXITCODE) { throw "Short greeting music conversion failed" }
```

The reference format is 22050 Hz stereo at 64 kbit/s. Other valid MP3
formats get a note. After tag removal the complete Layer 3 frames must
fit the music and package file limits. The default music limit is 71136
bytes. `validate` reports a fault if `music_short.mp3` exists without
`music.mp3`. It can pass with no music at all, so check both the conversion
result and the list of tracks in the validation report.

Keep your full quality master outside the package. If a file exceeds the
limit, shorten or encode a copy and check the final note by ear. See the
[MP3 example](user-guide.md#content-commands) for encoder settings.

## Validate and inspect

```powershell
& $tool civilization validate .\northmen
if ($LASTEXITCODE) { throw "Fix the package before previewing it" }
& $tool civilization preview .\northmen .\northmen-sheet.png
if ($LASTEXITCODE) { throw "Could not write the preview sheet" }
```

Check the names, dimensions and music details in the JSON. For a failed
check, read the file and key in each diagnostic. For a revision, use fresh
destinations. Keep the last good package until the replacement passes.

Look at the large portrait at its native size and the small images on dark,
light and team colour backgrounds. Check for clipped hair, a halo around
transparent edges and a symbol that disappears against its own colour.
A clean sheet confirms framing on those backgrounds. Check selection and
the transition to motion separately in the game.

### Static art checklist

- [ ] `validate` passes, and the JSON reports 128 by 128 for both small images
      and a height of 348 for the large portrait.
- [ ] The preview sheet has clean alpha edges on dark and light panels. The
      icon and small portrait remain legible over the team colour panel.
- [ ] Verify the name. Compare both selection flags with `icon.dds`. Check
      the team colour separately against `colour` in the definition. Verify
      the icon and colour again in the lobby and loaded game.
- [ ] Start a new game, then save and load it. Check the small portrait in the
      status, statistics and save book screens and the large portrait in the
      winner and save/load screens.
- [ ] Return to the main menu and enter the civilization row again. Recheck the
      flags, team colour and both portraits. Move past the last custom
      leader and verify that Random still shows a question mark. Restart
      ReRevved after changing a package. Archives load at startup.

### Canada win achievement

The title registers **We the North** (15G) for the package id `canada`.
See "Civilization win achievement" in the title's `docs/modding-api.md`.
Adding this table to a different civilization does not register a new
achievement. To reproduce Canada's setup, put an uncompressed 128 by 128
A8R8G8B8 `achievement_win.dds` beside `civilization.toml` and add this table
to the definition.

```toml
[achievements]
win = "achievement_win.dds"
```

The civilization image command does not make this slot. Check its DDS header
and byte count separately, then verify the achievement with a local human
victory. A missing opt-in or an AI or network victory does not exercise it.

## Build an animated leader

Set `leader_figure` in `civilization.toml` to the lower-case stem of the
manifest that the title should load. Use 1 to 31 characters from the set of
lower-case ASCII letters, digits and underscores. The generic figure writer
also accepts names outside this narrower title limit. Choose a stem that
differs from every retail leader stem. The writer uses it for
`<stem>_model.gr2` and `<stem>.xml`.

In `civilization.toml`, put this key at the top level before the first
table header. A key below `[era_bonuses]` belongs to that table.

```toml
leader_figure = "northmen_figure"
```

`figure` reads a glTF 2.0 binary with one skinned mesh and one skin. Every
primitive needs `POSITION`, `NORMAL`, `TEXCOORD_0`, `JOINTS_0` and `WEIGHTS_0`
and must be a triangle list with a named material. It writes the model, manifest,
clips selected by the description, converted texture DDS files and `dlc.fpk`.
The output folder must not exist.

```powershell
$figureToml = Join-Path $work 'figure.toml'
$figureOut = Join-Path $work 'northmen-figure-out'
& $tool figure $figureToml $figureOut
if ($LASTEXITCODE) { throw "Leader figure conversion failed" }
```

Paths in `figure.toml` are relative to that file. A minimal description looks
like this. Add one `material` table for each material used by the mesh.

```toml
name = "northmen_figure"
glb = "northmen.glb"
scale = 1

[[material]]
name = "NorthmenBody"
technique = "skin"
base = "northmen_base.png"
normal = "northmen_normal.png"

[[animation]]
file = "northmen_figure_Greeting.gr2"
name = "Greeting"
ec = 1
clip = "Greeting"

[[animation]]
file = "northmen_figure_CameraIn.gr2"
name = "CameraIn"
ec = 2000
layer = "camera"
```

The camera row demonstrates an external reference. Replace its example
filename with a verified available file or omit that row for a first
conversion. A row without `clip` creates no animation file. A row
with `clip` samples the named glTF animation and writes a GR2 clip. Its `file`
must be a unique plain `<stem>.gr2` name that is not the model file. The writer
samples the sorted union of linear translation, rotation and scale key times.
It refuses morph targets, matrix animation, duplicate property channels,
non-increasing times, STEP or CUBICSPLINE interpolation and missing animation
names. Read the JSON `clips` entries for the sample count, duration and track
count before packaging.

The generated `dlc.fpk` contains the figure and the clips you supplied.
For a voiced leader, [add the sound markers](#match-the-voice-to-the-acting)
when assembling the final archive. Copying the writer output directly
would omit them.

For a leader without dialogue, set `leader_figure` and copy the generated
archive to a new destination.

```powershell
$content = Join-Path $work 'northmen\content'
$dlc = Join-Path $content 'dlc.fpk'
New-Item -ItemType Directory -Force -Path $content | Out-Null
if (Test-Path -LiteralPath $dlc) { throw "Refusing to replace content/dlc.fpk" }
Copy-Item -LiteralPath (Join-Path $figureOut 'dlc.fpk') -Destination $dlc
```

Keep the loose output for comparison. Use the
[archive checks](ai_agents/custom-civilizations.md#inspect-the-written-archive)
on the file you intend to distribute.

## Match the voice to the acting

On a title build with civilization dialogue support, add the optional
`[voice]` table to `civilization.toml`. See "Civilization dialogue" in the
title's `docs/modding-api.md`. Give each civilization its own prefix.
This example declares two entries.

```toml
[voice]
stem = "samplevox"
code = "SAMPLE"
entries = [1, 10]
```

For the Canada runtime in `rerevved:src/custom_civilization_definition.h`
and `readVoiceFiles` in the matching source file, use a stem of 1 to 31
lowercase ASCII letters, digits or underscores. Use 1 to 15 uppercase
ASCII letters or digits for the code. Declare 1 to 20 distinct numbers
from 1 to 9999. Each file must contain only complete
Layer 3 frames with no ID3 tags or trailing data. The size limit is
1 to 71136 bytes per file.

To remove tags from an existing MP3, reuse the audio converter with a new
destination. The `greet` slot applies its byte limit and reports a suggested
music filename. The destination below keeps the dialogue name. Repeat for
entry 10 with its own recording. Listen to each result.

```powershell
New-Item -ItemType Directory -Force -Path .\northmen\voice | Out-Null
& $tool civilization audio .\art\line1.mp3 --slot greet .\northmen\voice\samplevox1.mp3
if ($LASTEXITCODE) { throw "Voice conversion failed" }
```

Put `samplevox1.mp3` and `samplevox10.mp3` under `voice/` beside the
definition. The first clip uses event `AS3D_SAMPLE_VOX_1`. Include
`<leader_figure>.csv` next to the XML in the final `content/dlc.fpk`.
The figure writer creates the animation files and XML. Supply the marker CSV
at archive assembly and check the final member list with `entries`.
Greeting music plays separately. Keep the original game data intact.
Validation alone cannot verify event routing. Check both archive members
and listen to each event in game.

See [voice and music checks](ai_agents/custom-civilizations.md#time-the-voice-and-music)
for recording, markers and mouth timing.

## Try the finished package

1. Run [validation and preview](#validate-and-inspect) again with a fresh
   sheet name. Save the report beside the package, outside its folder.
2. For a title build with custom civilizations, put the finished folder
   under `mods/<id>/` in a test installation. Check that `mod.toml` sits
   directly inside that folder. Keep a separate copy of any installed
   version. Tools does not install or activate content.
3. Open **F2 > Mods > Civilizations**, enable the civilization, save and
   restart with the same profile. Inspect the load log for the package id
   and figure stem. A stand-in can appear when the manifest is missing.
4. Run the [static art checklist](#static-art-checklist). Play as the new
   civilization to verify its bonuses. Start a separate game against it
   to check diplomacy. To guarantee the opponent appears, use the
   [in-game checks](ai_agents/custom-civilizations.md#test-the-installed-package).
