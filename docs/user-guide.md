# User guide

ReRevved Tools has two pages: **Map** creates content, and **Workshop** shows
the game's leaders and opens game files read only for reference. Source files
are never modified in place.
See [Configuration and files](configuration.md) for session persistence and
output locations.

## Layout

Tools opens on the Map page, or on the Workshop page's Files tab when a
command line reference opens.
The window is laid out like the game's menu screens:

- The title band shows the ReRevved wordmark at the left. It is the window's
  title bar on Windows: it names the open map, with `*` while it has unsaved
  changes, the file open on Files or the archive listed on Leaders, and holds
  minimise, maximise and close.
  Drag it to move the window and double-click it to maximise. The window edges
  resize it and Snap works as usual. Elsewhere the system title bar stays.
- The tab band's first row switches pages: `Map` (`Ctrl+1`) and `Workshop`
  (`Ctrl+2`). Its second row holds the tabs of the page: the Map tabs, or
  `Leaders`, `Units` and `Files` on Workshop.
- The page sits in a centred panel.
- On the Map page, the help strip under the panel gives a hint for the current
  tab, with a warning in amber when one applies. Workshop has no help strip.
- The prompt bar at the bottom holds the current tab's actions with their keys.
  `Menu` (`Esc`) always holds `About ReRevved Tools` and `Exit`. While a map is
  open it also holds `New Map`, `Open Map...` (`Ctrl+O`), `Save` (`Ctrl+S`) and
  `Save As...` (`Ctrl+Shift+S`).

The whole layout scales with the window. See
[Display scale](configuration.md#display-scale). Short confirmations and failed
opens appear as notices in the top right corner.

The colours follow the game's own menus: royal blue panels, bright blue
highlighted rows, light blue section headings over a rule and light keycaps
in the prompt bar. Labels, tabs and buttons use Title Case. `Ctrl+Tab` does
not switch windows.

The Map page keeps its open map when you switch pages. See
[Map files](#map-files) for saving it.

## Map page

Before a map is open, the second tab row offers Create and Recent. Once it
exists, the row offers Grid and Export.

1. **Start:** On Create, type the map's name in `Map Name`, pick the starting
   land and press `Create Map` (or `Enter`). The name becomes the map's title.
   Tools picks a free scenario ID of 100 or higher, a one letter map name, a
   pack ID and the lowest free scenario file slot that recent maps and the
   folders they export to do not already use. The first three show in the Pack
   rows, and the slot is under Advanced on the Export tab. Starting land is
   grouped into six tabs:

   | Group | Land | Shape |
   |---|---|---|
   | Landmasses | `Blank` | All sea to draw on |
   | | `Pangaea` | One landmass |
   | | `Continents` | Three continents and a few small islands |
   | | `Small Continents` | Six smaller continents and a few small islands |
   | | `Oval` | One rounded landmass in the middle |
   | | `Fractal` | Ragged land with long ridges of mountains |
   | | `Terra` | An old world in the east where every player starts, and an empty new world in the west |
   | | `Tilted Axis` | Three continents, with the climate running west to east instead of north to south |
   | | `Shuffle` | Any land that grows with Land Size, at a random size |
   | Islands | `Archipelago` | Many small islands |
   | | `Large Islands` | A few large islands |
   | | `Tiny Islands` | A scatter of very small islands |
   | | `Four Corners` | Four landmasses in the corners and a small one in the middle |
   | Inland Water | `Ring` | Five lobes of land joined in a ring around a sea |
   | | `Donut` | A ring shaped landmass around a lake |
   | | `Inland Sea` | A ring of land around a central sea |
   | | `Lakes` | Nearly all land, with lakes |
   | Matchups | `Skirmish` | Central land whose left and right halves mirror each other |
   | | `Hemispheres` | Two continents, west and east |
   | | `North vs South` | Nearly all land, split by a desert band across the equator |
   | | `West vs East` | Two halves of land split by a channel |
   | Climates | `Highlands` | Mostly land, heavy with hills and mountains |
   | | `Arborea` | Three continents under forest |
   | | `Sandstorm` | Three continents, mostly desert |
   | | `Ice Age` | Land only in a band along the equator, with wide polar ice |
   | | `Frontier` | One landmass with mountains scattered across it |
   | | `Great Plains` | Mostly open grassland and plains |
   | | `Boreal` | Three continents of forest and hills, with no desert |
   | Real World | `Earth` | The world's continents |
   | | `Japanese Mainland` | Japan's four main islands |
   | | `British Isles` | Great Britain, Ireland and the isles around them |
   | | `Mediterranean` | The sea between southern Europe and North Africa |
   | | `Americas` | North, Central and South America |
   | | `Europe` | Europe and its seas |
   | | `Africa` | Africa and the coasts across its seas |
   | | `Australia` | Australia and the islands near it |
   | | `Caribbean` | The Caribbean Sea, its islands and the coasts around it |

   The `Land Size` arrows pick `Small`, `Medium` or `Large`, which sets how
   much of the 32 x 32 grid is land. Blank, Shuffle and the Real World lands
   ignore it. `Randomize` picks another layout. On a Real World land it keeps the
   coastline and changes the terrain and start markers.

   `Players` picks 2 to 7 start markers, one per player. 5 is the default and
   what every retail map has. The game never fills a missing start, so play the
   map with no more players than it has starts. `Mirror` copies one half of the
   land onto the other as the grid shows it: `Left to Right` copies the left
   half onto the right, and `Top to Bottom` copies the top half onto the
   bottom. On a mirrored map the starts come in mirrored pairs. With an odd
   number of players, the last one starts on the mirror line, on land raised
   for it where the line is sea. Skirmish always mirrors left to right, and
   Terra, the Real World lands and Blank never mirror. For those lands the Mirror
   buttons are greyed out. With a mirror on, Shuffle picks only lands that
   mirror.

   Every choice puts polar ice on file columns 0-1 and 30-31, as the game's
   maps do. Every choice but Blank places its start markers on grassland or
   plains and gives each one at least two grassland, two sea and two forest
   tiles among the eight tiles around it. Starts keep four tiles apart, and
   further when the land per player allows, or three where the land leaves no
   room for four. With teams, teammates start near each other and away from the
   mirrored opponents.

   Each start's share of the land also gets good city sites: one for every 20
   land tiles beyond the start's own neighbourhood, up to three. A good site
   has at least two forest, two grassland or plains, and two sea or desert
   tiles around it, and keeps three tiles from starts and other sites.
   Land terrain groups no more than on the game's own maps: a four-connected
   group holds at most 11 grassland, 9 plains, 10 forest, 4 hill, 10 desert
   or 16 mountain tiles, a straight run at most 6, 7, 6, 3, 5 or 7 of them,
   and no land terrain fills a three by three block. Two by two blocks of
   grassland, plains and forest come at most at the game's rates of about
   0.7, 0.57 and 0.4 per map, and fewer on a mirrored map. A Climates land's
   own terrain, with r times its usual share, may run r times as far, group r
   squared times as large and form r to the fourth times as many two by two
   blocks. Arborea's and Boreal's forest and Great Plains' plains form any
   number of them. Its solid squares grow with its share but never reach
   five by five. Boreal has no desert at all. North vs South's desert band is
   left whole. The same land, size, layout, players, mirror and teams always
   give the same grid.

   The name may use printable ASCII except `&`, `<` and `>`, the characters
   the game's scenario files allow. Runs of spaces become one. Used values are
   reread every few seconds while the page is open and again when the map is
   created. When all 26 letters are taken, or a pack or recent map cannot be
   read in full, a warning appears in the help strip. Choose the letter under
   Advanced on the Export tab before exporting.

   Recent lists the maps you last opened or saved, newest first. `Open` opens
   one, and `Open Map` (`Ctrl+O`) finds any other.
2. **Grid:** Pick a tool in the toolbar: Select, Terrain or Start Marker. The
   Terrain brush lists the game's eight terrains by name: Sea, Grassland,
   Plains, Forest, Hill, Desert, Mountain and Polar Ice. The Start Marker brush
   adds or removes markers. The game reads the first eight start markers in file
   order as civilization start positions. The grid numbers them 1 to 8 and marks
   later ones with x. Which marker each player gets is unproved. Brushes keep
   the tile's other bits and the 64 byte footer unchanged. `Undo` and `Redo` in
   the prompt bar (`Ctrl+Z`, `Ctrl+Y`) work per stroke. The grid always fits
   its canvas.

   `Randomize Terrain` at the right of the toolbar rerolls the land's terrain
   into grassland, plains, forest, hills, desert and some mountains, keeping the
   coastline, polar ice, terrain codes 8-15, start markers and every tile's
   other bits. A start marker on land keeps grassland or plains under it and,
   where its land neighbours allow, two grassland and two forest tiles around
   it. Its sea neighbours are left as drawn. Where the start markers leave
   room, the terrain keeps the group, run and block limits of a new map, and
   each start's share of the land gets city sites the same way. When the land
   is mirrored left to right or top to bottom, the new terrain is mirrored the
   same way. Each press gives a new mix, and one `Undo` restores the
   previous terrain.

   The tile details sit in a column beside the grid. They show the selected
   tile's position and terrain, with any advisory finding for it, such as a
   start marker after the first eight or a terrain code 8-15 (which has no game
   terrain, but a draft that holds one keeps it). Hovering a tile
   shows its terrain. The grid and the Files preview draw the map as the game
   shows it, the transpose of file order: file rows run left to right (the top
   numbers) and file columns top to bottom (the left numbers), with north up.
   Arrow keys move on screen.

3. **Export:** Writes a map pack: a folder with
   `asset-pack.toml` and `assets/map-pack/dlc.fpk`. Details holds the
   `Title`, shown in the game's scenario list in every language and used as
   the pack's name, an optional `Description`, also in every language,
   `Multiplayer` and an optional `Author`. `Save To` picks the folder to save
   in with `Choose`.

   Advanced holds the values Tools picked for the map. It opens by itself when
   one of them blocks export. `Pack ID` takes lowercase letters, digits and
   single dashes, up to 39 characters, and follows the title until you change
   it. `Scenario ID` is 100 or higher, since the game's own scenarios use lower
   IDs, and `Map Letter` is one letter that no other enabled pack uses.
   `Version` and the `Scenario File Slot`, 5 to 31, complete it.

   Choosing a `Save To` folder that already holds map packs, such as
   ReRevved's `maps` folder, replaces any slot, scenario ID, map letter or
   pack ID of this map that a pack there already uses, and a message names the
   change. If no slot or letter is free, or a pack cannot be read in full, a
   warning says so and you choose under Advanced. A folder restored with a saved
   map is not a new choice and changes nothing.

   Game Rules, also closed at first, lists the scenario's Xbox variator
   levels with readable names. Hovering a row shows its XML name and default,
   and `Use Defaults` resets them all. What most of them do in game is not
   yet known.

   `Before You Export` lists what still blocks export, such as a map with fewer
   than two start markers, then advice that does not: fewer than five start
   markers (every retail map has five, and the game never fills a missing one,
   so that player starts at leftover coordinates from an earlier game) and
   counts of tiles with advisory findings. `Export Map Pack` in the prompt bar
   (or `Enter`) packs `DLCScenarioData<slot>.xml`, `<letter>.map` (the grid
   with a 0xFF footer) and the three DDS images into `dlc.fpk`, writes the pack
   without overwriting an existing folder, validates it and reads `dlc.fpk`
   back. The receipt shows the folder and map. `Copy Receipt` copies the full
   text, including the size and SHA-256.

   To play it, put the pack folder in ReRevved's `maps` folder (next to
   `rerevved.exe`), add its ID to the profile's `map_order.txt` and restart.
   The map then appears in Choose Scenario. Each enabled map pack needs its own
   slot, map letter and scenario IDs, which choosing the `maps` folder as
   `Save To` arranges. ReRevved refuses a pack that repeats an
   earlier one and names it in its log.

### Map images

A map pack carries three images: `Map<letter>_Heights.dds`,
`Map<letter>_MountainHill_Blends.dds` and `Map<letter>_Lightmap.dds`. Tools
generates all three from the grid, so there is nothing to draw or import. They
are generated when the map is created or opened, and again when you leave the
Grid tab after editing the tiles. Generation runs in the background and takes a
moment, during which the window stays responsive. `Export Map Pack` becomes
available once the images match the grid. Until then `Before You Export` lists
"Generating map images...". Sea depth follows the distance to land, hills rise
as smoothed peaks, neighbouring mountains join into ranges with a ridge along
the middle, blends mark hills in red and mountains in green with blue deep
inside, and the lightmap shades the relief. The levels follow the game's own DLC
maps, in which the image is the file grid transposed: image row i, column j is
file row j, column i. Generation is deterministic for a given grid. Heights use
the 512 x 512 16 bit layout every shipped heights file uses. Blends (2048 x
2048) and the lightmap (4096 x 4096) are DXT1, like the shipped files. The game
loaded all three in a map pack trial. Its height scale and alignment with the
tile grid are not yet measured.

## Map files

A map is saved as a `.rrmap` file wherever you choose. `Save` (`Ctrl+S`) writes
it to its file, asking where the first time. `Save As...` (`Ctrl+Shift+S`)
always asks. An opened map returns with its grid, scenario, export form and open
tab, and its images are generated again from the grid. Undo history starts
empty. `Export Map Pack` is separate: it writes the game's map pack, not the
editable map. The file format is described in
[Configuration and files](configuration.md#map-files).

`Open Map...` also opens an exported map pack: choose its `asset-pack.toml` or
its `assets/map-pack/dlc.fpk`. Tools reads the grid and scenario from the
archive and the export form from the manifest, and generates the images again.
The pack itself is never changed. The map opens unsaved, so `Save` asks where
to write its `.rrmap` file. Exporting it again needs a new Pack ID or the old
pack folder removed, because export never replaces a pack.

A new map counts as unsaved until its first save. While a map has unsaved
changes, `New Map`, `Open Map...`, `Exit` and the window close button ask whether
to save them: `Save` saves first, `Don't Save` drops the changes and `Cancel`
returns to the map. `New Map` ends on the Create tab.

While a map has unsaved changes, Tools also keeps a copy of them about a second
after each change, and deletes it once the map is saved or closed. If Tools
stops before that, the next launch offers to restore the changes. `Discard`
deletes the copy instead. Restored changes stay unsaved until you save them.

## Map pack suites

`rerevved-map-suite` writes several map packs from a plan file, without a
window. It sits beside `rerevved-tools.exe` in the build directory:

```powershell
.\out\build\win-amd64-debug\rerevved-map-suite.exe suite.plan .\packs C:\Games\ReRevved\maps
```

The second argument is an existing output folder. Any further folders are maps
folders whose pack IDs, scenario IDs and `MAP` names the plan must not reuse.
With `--save-maps <folder>` before the plan, each map is also saved in that
existing folder as `<pack id>--<MAP>.rrmap`, a map file the editor opens.
The plan holds `[pack]` sections, each followed by the `[map]` sections it
packs, with one `key = value` per line. Lines starting with `#` are comments.

```text
[pack]
id = my-duels
name = My Duels
slot = 6

[map]
land = West vs East
players = 4
mirror = Left to Right
teams = yes
id = 101
map = rr_west_east_2v2
title = West vs East 2v2
```

A `[pack]` takes `id`, `name` and `slot`, and optionally `version` (default
`1.0`), `author` and `description`. A `[map]` takes `land`, `id`, `map` and
`title`, and optionally `description`, `size`, `players`, `mirror`, `seed`,
`teams`, `multiplayer` and `displaycard`. Lands, sizes and mirrors are named as
on the Create tab, and the defaults match a new map there. `map` is the map's `MAP` name, up
to 20 letters, digits and underscores. `teams = yes` needs a mirror and an even
player count, and numbers the starts on the first side of the mirror before
their mirrored partners. `multiplayer = yes` also lists the map in multiplayer.
`displaycard` sets the scenario's `DISPLAYCARD` variator.

A `[map]` with `source` imports a map instead: a map file or a pack that holds
one map, relative to the plan. It keeps the source's grid, `MAP` name, ID,
texts and scenario settings unless the plan sets `id`, `map`, `title`,
`description`, `multiplayer` or `displaycard`, and takes none of the land keys. `randomize =
<seed>` rerolls its land terrain as `Randomize Terrain` does, with that seed.

Each `[pack]` becomes one pack whose `DLCScenarioData<slot>.xml` lists every
map in it. The plan is checked for repeated or used pack IDs, slots, scenario
IDs and `MAP` names, and every pack is assembled once, before any is written.
A map without room for every start, or a pack whose `dlc.fpk` would pass
95 MiB (about 9 maps), stops the run before any writing, which keeps each pack
under GitHub's 100 MiB file limit. Existing folders and map files are never
replaced, and the same plan writes the same bytes. `Open Map...` opens only
packs that hold one map.

## Content commands

On Windows, extract `rerevved-asset-cli-v*-windows-x64.zip` from the
[latest release](https://github.com/ReRevvedRecomp/rerevved-tools/releases/latest).
Open PowerShell in the extracted folder and use `.\rerevved-asset-cli.exe` in
place of the Debug build path in the examples below.

`rerevved-asset-cli` reads an archive and prints what it holds as JSON, without a
window. It only reads its source, and the commands that write a file never
replace one:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe entries C:\Games\ReRevved\leaderhead.FPK
.\out\build\win-amd64-debug\rerevved-asset-cli.exe leaders C:\Games\ReRevved\leaderhead.FPK
```

`entries` lists every entry of an FPK version 6 archive with its index, name,
payload offset and size. `leaders` reads each entry whose name ends in `.xml` as
an [asset manifest](file-formats.md#asset-manifest) and lists its elements with
their attributes. An element with a `file` attribute also reports `inArchive`,
and `entrySize` when the archive holds that file. Names match without regard to
ASCII letter case, and the first matching entry is reported. A manifest that
cannot be read is listed with an `error` text, and the command carries on.

`skeleton`, `mesh` and `clip` describe one [GR2](file-formats.md#gr2) entry,
named without regard to ASCII letter case:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe skeleton C:\Games\ReRevved\leaderhead.FPK leader_model.gr2 C:\Games\ReRevved\Pregame.FPK
.\out\build\win-amd64-debug\rerevved-asset-cli.exe mesh C:\Games\ReRevved\leaderhead.FPK leader_model.gr2 C:\Games\ReRevved\Pregame.FPK
.\out\build\win-amd64-debug\rerevved-asset-cli.exe clip C:\Games\ReRevved\leaderhead.FPK leader_greeting.gr2 C:\Games\ReRevved\Pregame.FPK --values
```

The optional third path is a string archive, an FPK archive that holds
`stringdatabase.gsd`. A GR2 entry that names its strings by index needs it.
`skeleton` lists each skeleton with the name, parent index, `lodError`, transform
and inverse world matrix of every bone. `mesh` lists each mesh with its vertex and
triangle counts, whether its vertices are `weighted`, the `minimum` and
`maximum` of its stored positions and the bones it follows. It also reports
`hasNormals` and `hasTextureCoordinates`, each material with its `texture` entry
name and the `textureSource` path that name comes from, and each triangle group
with its material index and triangle range. `clip` lists each animation with its
duration and time step, and each track group with the `lodError` of every transform track that has one
and the codec, degree, dimension, knot count and control row count of every
track curve. `--values` adds the
`knots` and `controls` of each curve to `clip`, and the `positions`, `normals`,
`textureCoordinates`, `indices`, `boneIndices` and `boneWeights` of each mesh to
`mesh`, the last two giving four lanes per vertex. This makes the output
much larger.

`pose` places the bones of a model entry at a time in seconds of a clip entry:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe pose C:\Games\ReRevved\leaderhead.FPK leader_model.gr2 leader_greeting.gr2 1.5 C:\Games\ReRevved\Pregame.FPK
```

It uses the first skeleton of the model and the first animation and track group
of the clip. The output gives the clip `duration` and `timeStep`, the count of
`trackedBones` that a track of the same name drives, and for every bone its
`position` and its 16 value `world` matrix. A time past the duration gives the
pose at the end of each curve.

`store` writes one GR2 entry to a new file with its sections uncompressed, as
[GR2](file-formats.md#gr2) describes:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe store C:\Games\ReRevved\units.FPK unit_model.gr2 C:\Work\unit_model_stored.gr2
```

The destination must not exist. The output gives the entry, the new file's name,
the `sourceBytes` and `storedBytes` sizes and whether the file has its
`ownStrings`. A string archive as a fourth path makes the new file hold its own
strings in place of indices into `stringdatabase.gsd`. The new file holds the
entry's content in another encoding, so the same rights cover it as the archive
it came from.

`piece` writes a rigid piece, such as a helmet, with the mesh of a Wavefront OBJ
file in place of its own:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe piece C:\Games\ReRevved\units.FPK helmet.gr2 C:\Games\ReRevved\Pregame.FPK C:\Work\spike.obj C:\Work\spike.gr2 helmet=spike
```

The entry is the template, a GR2 file with one rigid mesh on one bone, as
[GR2](file-formats.md#gr2) describes. The OBJ file holds triangles with a
position, texture coordinate and normal at every corner, in the template's own
space and units. Each `from=to` pair after the destination renames the strings
whose file name is `from`, such as the mesh, model and bone names. The
destination must not exist. The output gives the `template`, the new `file`, its
`vertexCount`, `triangleCount` and `bytes`. The new file keeps the template's
skeleton, material and texture names, so the same rights cover it as the archive
the template came from.

`obj` writes the meshes of a GR2 entry to a new Wavefront OBJ file, and `png`
writes the first level of a DDS entry to a new PNG file:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe obj C:\Games\ReRevved\leaderhead.FPK leader_model.gr2 C:\Games\ReRevved\Pregame.FPK C:\Work\leader.obj
.\out\build\win-amd64-debug\rerevved-asset-cli.exe png C:\Games\ReRevved\leaderhead.FPK leader_diff.dds C:\Work\leader_diff.png
```

The OBJ file holds every mesh as an object with its positions, and its texture
coordinates and normals when the vertices store them, in the stored space and
units. Each triangle group follows a `usemtl` line for its material. Triangles
that no group holds, and meshes without groups, follow a `usemtl` line for a
material of no image. It is called `None` unless a material already has that
name, and then it takes a numeric suffix. Texture coordinate and normal indices
are counted apart from position indices, across the meshes that write them. A
material file of the same name with the extension `.mtl` is written beside it,
and names for each material an image called after its texture entry with the
extension `.png`. Materials that share a name get a numeric suffix so each keeps
its own image, and so do texture entries whose names would give one image name.
The output lists each material with that `texture` entry, which `png` converts.
Bone weights and the skeleton are not exported. `png` reads the formats the DDS
preview reads. The new files hold the entry's content in another encoding, so
the same rights cover them as the archive they came from.

`swap` writes a unit model with one of its weighted meshes, such as a weapon
held in the hands, swapped for the mesh of a Wavefront OBJ file:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe swap C:\Games\ReRevved\units.FPK archer_model.gr2 C:\Games\ReRevved\Pregame.FPK Bow_new C:\Work\crossbow.obj C:\Work\crossbow_model.gr2
```

The entry is the template, and the fourth argument names the mesh to swap, as
`mesh` lists it. [GR2](file-formats.md#gr2) describes the meshes that fit. The
OBJ file holds triangles with a position, texture coordinate and normal at every
corner, in the model's bind pose. Each `g` line names the bone the faces after
it follow, which must be one the mesh is bound to. The `mesh` command lists them
as `boneBindings`. A line `#bone <n> <bone name>` binds position vertex n, counted
from 1 as `v` lines are, to that bone at every corner that uses it instead of its
face's bone, so one mesh can span two bones, such as a string whose ends follow
different bones. Each such vertex has that one bone with full weight, and the
bone must be bound as for `g`. A `#bone` line without a number and a name, a
number past the last `v` line, and two lines for one vertex are refused. Other
comments are ignored. The destination must not exist. The output gives the
`template`, the `mesh`, the new `file`, its `vertexCount`, `triangleCount`, the
`vertexBones` count of vertices that `#bone` lines named, the
`bones` the groups and `#bone` lines named and `bytes`. The new file keeps the template's
skeleton, other meshes and materials, so the same rights cover it as the archive
the template came from.

`hide` writes a unit model with chosen triangles of one mesh made degenerate,
so the game draws nothing for them and nothing else changes:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe hide C:\Games\ReRevved\units.FPK archer_model.gr2 Archer C:\Work\triangles.json C:\Games\ReRevved\Pregame.FPK C:\Work\archer_noquiver.gr2
```

The entry is the model, and the third argument names the mesh, as `mesh` lists
it. The triangles file is JSON of up to 16 MiB holding an array of triangle
numbers, such as `[79,80,81,2040]`, counted in the order `mesh --values` and
`obj` list the mesh's triangles. Each listed triangle gets its first index in
all three corners. The index count, vertices, weights and bone bindings keep
their bytes, and only the header checksum differs besides. An empty list, a
number past the last triangle, a number listed twice, an unknown mesh and a mesh
whose indices cannot be rewritten in place are refused, as [GR2](file-formats.md#gr2)
describes. The destination must not exist. The output gives the `template`, the
`mesh`, the new `file`, the count of `hiddenTriangles` and `bytes`. The new file
keeps the model's skeleton, other meshes and materials, so the same rights cover
it as the archive the model came from.

`animate` writes a unit animation with new position and orientation tracks for
the bones of a poses file, using an existing clip as the template:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe animate C:\Games\ReRevved\units.FPK archer_model.gr2 archer_attacka.gr2 C:\Games\ReRevved\Pregame.FPK C:\Work\poses.json C:\Work\archer_new.gr2
```

The first entry gives the skeleton, and the second is the template clip, whose
duration, time step, names and tracks of other bones are kept. The poses file is
JSON of up to 16 MiB: `{"frames":[{"time":0,"bones":[{"name":"Bone_root","world":[...]}]}]}`,
with 16 numbers per `world` in the cell order `pose` prints, the translation in
cells 12 to 14. A bone may give `local` instead, its transform in its parent's
space in the same cell order. Its parent must be unlisted, which leaves the
parent's track alone, or also `local`, so a chain such as an arm can be given by
locals under an unlisted clavicle. A bone keeps its form in every frame, and a
`world` bone's parent must be a `world` bone. The first frame is at time 0 and the last at the template's
duration, within 0.001 seconds, and every frame lists the same bones. A template needs a curve of each codec the result uses, but one with D3K8uC8u
and no D3K16uC16u curve, as most retail Archer clips are, still gets keyed
positions. A listed bone without a track in
the template, or whose matrix carries scale or shear that its track's curve does
not, is an error that names it. [GR2](file-formats.md#gr2) describes how the
curves are written. Each written track also takes the largest LOD error of
its track group, because the game holds a track still while its error is below
the allowed error, and the template's error belongs to its own motion. The
destination must not exist. The output gives the
`template`, the new `file`, the `frameCount`, the `replacedTracks` and `bytes`.
The new file keeps the template's other content, so the same rights cover it as
the archive the template came from.

`figure` builds a leader figure from an artist's skinned model, with no template
and no file from the game. See [Leader figure
writing](file-formats.md#leader-figure-writing) for what it reads and writes.

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe figure C:\Work\canada\figure.toml C:\Work\canada\out
```

The first argument is a TOML description and the second a folder that does not
exist yet. The paths in the description are relative to its own folder.

```toml
name = "can_macdonald"
glb = "macdonald.glb"
scale = 1

[[material]]
name = "Macdonald"
technique = "skin"
base = "macdonald_diff.png"
normal = "macdonald_norm.png"
sss = "Black_2x2.dds"
sref = "Black_2x2.dds"
rim = "macdonald_rim.png"

[[material]]
name = "Macdonald Eye Overlay"
technique = "eye_overlay"
env = "gen_Leader_Eye_ENVI.dds"

[[animation]]
file = "can_macdonald_Greeting.gr2"
name = "Greeting"
ec = 1
clip = "Greeting"

[[animation]]
file = "can_macdonald_CameraIn.gr2"
name = "CameraIn"
ec = 2000
layer = "camera"
```

`name` is 1 to 64 letters, digits, underscores and hyphens, and gives the
`<name>_model.gr2` and `<name>.xml` files. `glb` is the glTF binary and `scale`
the factor from its units to the model's, 1 when left out. Each `[[material]]`
describes a glTF material by `name`. `technique` is `skin`, `eye_overlay` or
`lash`. The texture keys are `base`, `normal`, `sss`, `sref`, `rim` and `env`,
and all are optional. An eye overlay takes no `sss`, `sref` or `rim`, and a skin
or lash material takes no `env`. A texture is a `.png` file to
convert, written as a `.dds` file of the same name, or the bare name of a `.dds`
file the game supplies, which is only named. Each `[[animation]]` gives a manifest
row from `file`, `name`, an integer `ec`, an optional `layer` and an optional
`clip`. Without `clip` it names a clip the game finds elsewhere, and no file is
made for it. With `clip`, the name of an animation in the glTF file, `file` must
be a plain `<stem>.gr2` name that no other row uses, in any letter case, and not
the model's file. `figure` then writes that animation as a GR2 clip of that name.
See [Leader figure writing](file-formats.md#leader-figure-writing) for how the
clip is sampled and written. A `clip` that names no animation of the file, or more
than one, is refused. Unknown keys are refused. A glTF material that no triangle
uses is listed as unused and left out. A material the glTF file uses must be
described.

The folder holds the model, the manifest, the clips, the converted `.dds` files
and `dlc.fpk` with all of them, ready for `content/dlc.fpk` of a package. The
output gives the `folder`, each file with its `bytes`, the `archive` entries, the
`bones`, the `addedBones` the writer supplied, the `bindings`, `vertices`,
`triangles`, `animations`, the `clips` with their `file`, `animation`, `samples`,
`duration` and `tracks`, the `suppliedTextures` and the `unusedMaterials`.
The files are written into a staging folder next to the destination and renamed
into place as one step, so a refused description, model or texture, or a failed
write, leaves no folder behind, and no file or folder is replaced.

`civilization` makes and checks a [civilization
package](file-formats.md#civilization-package), the folder ReRevved loads as a
custom civilization:

```powershell
.\out\build\win-amd64-debug\rerevved-asset-cli.exe civilization new northmen C:\Work
.\out\build\win-amd64-debug\rerevved-asset-cli.exe civilization image C:\Work\symbol.png --slot icon C:\Work\northmen\icon.dds
.\out\build\win-amd64-debug\rerevved-asset-cli.exe civilization audio C:\Work\greeting.mp3 --slot greet C:\Work\northmen\music.mp3
.\out\build\win-amd64-debug\rerevved-asset-cli.exe civilization validate C:\Work\northmen
.\out\build\win-amd64-debug\rerevved-asset-cli.exe civilization preview C:\Work\northmen C:\Work\northmen-sheet.png
```

`new` writes a folder named after the id inside a folder that exists. It holds
`mod.toml` and `civilization.toml` with a placeholder value for every key, and
the output lists the `missingImages` with the size each takes. The id is 1 to 63
lowercase letters, digits and single hyphens, with no hyphen at either end.

`image` writes an 8 bit RGB or RGBA PNG as the DDS file of a slot. `icon` and
`leader` take 128 by 128 pixels, and `leader-large` takes a height of 348 and a
width up to 512. Pixels are copied, never scaled, and a PNG of another size is
refused.

`audio` writes the MPEG audio Layer 3 frames of an MP3 file as an optional music
file. `greet` suggests `music.mp3` and `greet-short` suggests `music_short.mp3`,
and the slot changes nothing else. It removes an ID3v2 tag at the start and an
ID3v1 tag at the end, and copies the frames without encoding them again. It
refuses a file that is not whole frames or is over 71136 bytes, and names the
duration that limit allows at the file's own bitrate. The output gives the
`bytes`, `limit`, `frames`, `sampleRate`, `channelMode`, `bitrateKbit`
(`"variable"` when the frame bitrates differ), `durationMs`, `tagBytesRemoved`
and `notes`. A note says when the file is not 22050 Hz stereo at 64 kbit/s, the
format of the game's own greeting music. A note also says when the first frame
carries a Xing or Info header, which is kept.

`validate` applies the game's limits to a package folder. It prints the `id`,
the `civilization` and `leader` names, each image's size, and each music file's
size, duration and format. `mixed` is set when a music file's frames differ in
sample rate or channel mode. `music_short.mp3` without `music.mp3` is a fault
because the game ignores it. A package with faults prints one line for every
file and key at fault on standard error and exits with 1.

`preview` writes a PNG sheet of a valid package: the large portrait at its own
size in a 512 by 348 box, and the icon and small portrait over a dark, a light
and a team colour panel. This shows clear edges and framing without the game. It
is not a picture of a game screen, and its `regions` give the place of each
image on the sheet.

No command replaces a folder or file that exists. `validate`, `image`, `audio`
and `preview` take `--limits <file>` to read the limits table of another game
version in place of the one built in. A package holds only what you put in it,
so use your own art and music, not files taken from the game. No encoder runs.
One way to make a suitable MP3 from a WAV file is
`ffmpeg -i greeting.wav -ar 22050 -ac 2 -b:a 64k -c:a libmp3lame -id3v2_version 0 -write_xing 0 greeting.mp3`,
which writes no ID3 tag and no Xing header.

JSON goes to standard output and diagnostics to standard error. Bytes outside
printable ASCII in a name appear as `\u00XX` escapes of the byte value. The exit
code is 0 on success, 1 when a source cannot be read or is refused, and 2 for an
unknown or incomplete command, which prints the usage text.

## Workshop page

Workshop has three tabs. It opens on `Leaders` and keeps the tab you last chose
while Tools runs.

`Leaders` lists the leaders of a leader archive. Choose `Choose Archive` in the
prompt bar, press `Ctrl+O`, or drop the archive on the tab. Where the system has
no file dialog, `Choose Archive` asks for the archive's path instead. Each of
the two archive tabs keeps its own archive. The archive is an FPK file that
holds one asset manifest per leader, and it is only read. The list shows one row
per manifest, named by the manifest without its extension. Selecting a leader
shows the model, clips and textures its manifest names. A clip row gives the
clip name, its layer when it has one, and its file. Each file is marked
`In archive` or `Missing`, by name without regard to ASCII letter case. A leader
with a missing file or an unreadable manifest is drawn in amber. An archive
without manifests is refused with a message.

The view above the clip list draws the selected leader in the pose the model
stores. `Textured` draws its surfaces with their textures, `Outline` draws its
meshes as faint triangle outlines, `Bones` draws its skeleton as lines between
bones, and `Both` draws outlines and bones. A model without a mesh always shows
its bones. The view uses the first model the manifest names.

Pick a clip row to play it, and pick the same row again to return to the stored
pose. A clip loops. `Pause` and `Play` stop and resume it, the slider moves to a
time and pauses there, and `0.25x`, `0.5x` and `1x` set the speed. While a clip
plays, the mesh follows the bones, and a bone the clip does not drive is drawn
faint. Picking a clip fits the figure again and keeps the angle.

Drag in the view to turn it, drag with the right button to move it, and turn the
wheel to zoom. `Fit View` restores the starting view.

A unit that has an [attachment table](file-formats.md#asset-manifest) shows
`Wears` under the playback row. Its menu lists the civilization codes of that
table, and choosing one puts every piece the table gives that civilization on
the unit. `Nothing` takes them off. The choice stays while you move to another
unit whose table has the same code. Each piece stands on the bone its row names
and follows it through a clip. A unit may wear pieces named after another unit,
because the table decides and the file names do not.

Each surface takes the texture its material names. The view looks for that
texture by file name, without regard to ASCII letter case, in the archive and
then in the other FPK archives of the same folder. A surface whose texture is
missing or unreadable is drawn plain grey, and the view names the first such
texture. Names that point at one range of an archive share one decoded copy. The
textures the shown model uses may hold 512 MiB of decoded pixels together, and a
texture that would pass that is not read. Taking an attachment set off lets go
of the textures only it used. The view reads the tables of the other archives in
the folder until they have taken 64 MiB, so a larger folder may leave a texture
unfound. Surfaces are lit from the viewer's side. Normal maps and specular maps
are not applied.

The two tabs read a texture's stored alpha differently. On `Units` it marks the
cloth that takes a team colour, and the swatches beside `Fit View` choose that
colour. They are sample colours, not the game's own team colours. A material
whose name contains `no_team` is drawn without a team colour. On `Leaders` the
stored alpha is transparency, so hair and eyelashes show what is behind them.
Both rules are read from the textures themselves and may not match the game for
every model.

Most clips name their strings by index into a string database. The view looks
for it in `Pregame.FPK` in the leader archive's folder, by name without regard
to ASCII letter case. A model or clip that cannot be read shows the reason in
the view.

`Units` is the same view over a unit archive. Its manifests cover units and the
attachments a civilization adds to a unit, such as a helmet, so the list is
long. Attachment tables are not listed. An attachment often has a single bone
and no clips.

The box above either list shows only the rows whose name holds the text you
type, without regard to ASCII letter case. Opening another archive clears it.

`Files` is described below.

## Files tab

Files arranges Sources, Preview and Inspector as side by side panes. Open Files
at the top of Sources lists the open files: click one to show it, or its `x` to
close it. Two files with the same name also show the nearest folder that tells
them apart. `Close File` (`Ctrl+W`) in the prompt bar closes the selected one.
The folder you browse is listed under it. The panes have no tab bars and cannot
be undocked. Drag the borders between them to resize. Switching pages preserves
their documents and selections, and opening a reference never replaces the open
map.

## Open and close files

Use any of these entry points:

- Choose `Open File` in the Files prompt bar or press `Ctrl+O` on the Files
  tab. The system file dialog opens. When it is unavailable, a path field
  appears instead.
- Drop one or more files onto the window. They open on the Files tab, except
  an FPK archive dropped on the Leaders or Units tab, which is listed there.
- Pass one or more file paths on the `rerevved-tools` command line. Dropped and
  command line references switch to the Files tab.
- Double-click a regular file in Sources, or select it and choose `Open`.

A typed path rejected by file I/O leaves the field, input, and exact error
available for correction. Recognized regular files whose loader fails still open
as inspection only documents: source path, size, and header remain visible, with
the exact diagnostic in Inspector and Preview. Their status does not claim a
successful parse. Reopening the same lexical path selects the existing document.
Aliases are not canonicalized. Displayed source paths are captured as absolute
paths at open time, while lexical input spelling remains the reuse key.

The tooltip for each Open Files item shows its complete source path. The active
Inspector and Preview show source identity and status. Closing the active middle
document selects its successor. Closing the last selects its predecessor.
Closing the only document returns to the empty state. Other documents retain
their independent archive selection and CPU preview controls.

A dropped, command line or dialog chosen file that fails to open shows a notice
naming the file and its error, one per file in a batch. Sources and the typed
path field show their errors in place. See
[Configuration and files](configuration.md) for saved state and output
locations.

The keyboard can select documents and activate buttons, including Open File in
the empty Preview.

ReRevved Tools identifies FPK, DDS, GFX, BIK, MP3, NIF, and MAP by extension.
Other regular files receive generic header inspection. An extension does not
guarantee parsing or preview support.

## Browse folders

Choose `Browse Folder` in the Files prompt bar and pick a folder in the system
dialog. When that dialog is unavailable, enter a directory path and choose
`Browse` or press Enter. This replaces the current Sources root without closing
opened documents. Use a fully qualified
path or an ordinary relative path. Windows drive relative paths are rejected.
Paths and directory listings are kept only for the session.

Selecting a source row highlights it and shows its full path. Expanding a
directory requests only its immediate children. It never reads an asset header,
parses a file, or opens a document. Regular files open only through `Open` or
double-click, using the same inspection and outcome flow as other file inputs.
Directory double-click expands or collapses its row.

Directory errors identify the affected path and preserve the filesystem's
message. Select that directory and use `Retry / refresh` after correcting the
cause. `Cancel Listing` cancels that directory's queued or running request. It
can be retried. Changing the root cancels old requests and rejects their late
results. Browsing does not follow directory reparse points, junctions, symbolic
links, or linked ancestors. Such paths remain visibly blocked. Linked files are
also excluded from Sources Open. Explicit Open and double-click recheck source
metadata. This is not an atomic guarantee against external filesystem changes
during an operation. An explicitly typed file path retains the existing file
open contract.

Listings are bounded. A partial listing has a visible reason and is never
presented as complete. Browse a smaller directory to reduce its scope. The
retained subset is sorted by filename after enumeration. Filesystem enumeration
order determines which entries fit before a limit, so the subset may differ
after retry. Collapsing a loaded directory retains its listing.
`Retry / refresh` refreshes it. Browsing never recursively indexes the root.

## Archive Explorer

Opening a valid version 6 FPK displays the archive toolbar and entry table above
Preview and the `FPK archive` Inspector. A nonempty archive initially selects
entry 1. An empty archive remains unselected. The work area breadcrumb shows the
archive filename, with the full path in its tooltip, and the original entry
number.

Initial selection does not infer a format, open an embedded document, decode a
preview, extract a file, or write data.

### Navigate entries

- Select an `Entry N` row in the entry/header hint/byte range table.
- Use the `Previous` and `Next` arrow buttons to select the preceding or
  following matching entry.
- Enter a one based number in the `Entry number` field, then press Enter or
  select `Go to entry`.

Invalid, zero, empty, or out of range jumps preserve the current selection and
show the navigation error. Very large indexes use clipped row rendering and an
explicit selectable entry limit rather than silently narrowing a parser result.

`Filter metadata` matches a case insensitive literal substring of the original
entry number, header hint, decimal or hexadecimal range, or raw unknown bytes.
It filters retained metadata without opening entries. Matching rows stay in
source order and keep their original numbers. They are never renumbered. The
table shows offset + size = exclusive end in decimal and hexadecimal. Scroll
horizontally if the full range does not fit.

Numeric jumps address the original index even when the requested entry does not
match the filter. A hidden selection notice identifies that entry. Inspector,
Open, and Extract still address it. Filtering alone preserves the selected
entry, parser choice, opened document, and preview. With no matches, Previous
and Next are disabled. Clear the filter to restore all selectable rows.

The Inspector's `Entry N` section displays the entry number and validated byte offset,
size, and exclusive end in decimal and uppercase hexadecimal. `Copy byte range`
copies that exact summary. The two unknown record fields remain uninterpreted.

### Open an embedded document

Archive records do not provide a proved filename or format. The entry list and
`Entry N` metadata show a conservative header identification when an entry
starts with the recognized DDS, GFX/CFX, NIF, or ID3 signature. ID3 is labeled
as tagged audio rather than a validated MP3. Other entries remain `Unknown`.
Raw MP3 and MAP data have no identification rule. A header identification does
not validate the complete document.

`Open As` starts at `Choose parser`, with opening disabled. Select the intended
type, then select `Open Selected in Memory`. Choosing a parser does not open the
entry. Hints never select or invoke parsers. Available formats are:

- DDS texture
- GFX movie
- Gamebryo NIF
- MP3 audio
- Xbox DLC map

ReRevved Tools parses the selected byte range directly from archive memory and
does not create a temporary retail file. A mismatch reports the selected
parser's exact malformed, truncated, or unsupported content reason in both
Inspector and Preview, while retaining the selected range and generic header.
Correct the format choice or select another entry. ReRevved Tools never guesses.

`Close Opened Entry` releases only the opened embedded document and its preview
state. The archive, selection, explicit format choice, metadata, extraction
path, extraction result, and source bytes remain available. The same entry can
be opened again immediately. Each archive retains one opened embedded document.
Switching top level documents preserves each archive's independent filter,
selection, parser choice, extraction
input/results, opened document, and CPU preview controls. Selecting another
entry resets Open As to `Choose parser` and releases its previous opened
document and preview. Reselecting the same entry preserves those states.

### Extract one entry

Select `Extract Selected...`, enter a new destination path, and press Enter or
select `Extract`. Both submission paths perform the same operation.

- An existing destination is never overwritten.
- Failure keeps the dialog open, preserves the typed destination, and displays
  the exact extraction error.
- Success clears the destination and closes the dialog.
- `Cancel` closes the dialog without erasing the typed destination.

Extraction revalidates the selected range before writing. There is no bulk
extraction, archive rewriting, or repacking workflow. Extraction is available
without choosing a parser and after a parse or preview failure. For destination
requirements and incomplete outputs, see
[Configuration and files](configuration.md#source-and-output-locations).

## DDS, GFX, MP3, and MAP views

### DDS

Supported legacy 32 bit RGB/RGBA and DXT1/3/5 DDS files display in Preview. RGB
without declared alpha is shown opaque. DDS headers do not record Xbox tiling,
so a direct DDS file offers `Linear` and `Xbox tiled` above the preview. Files
open as Linear, and the other choice rereads the file. The wrong choice shows
scrambled pixels or an error, and the choice stays available after a failed
read. Embedded DDS entries in archives always read as Linear. When a file holds
several mip levels, the arrows step through them. A problem with a later level
is shown as a warning while the readable levels stay available. The Inspector
lists the payload layout and decoded level count.

Unsupported compression, DX10 pixel formats, cubemaps, volume textures, mask
layouts, bit counts, or truncated pixels produce an explicit preview error
instead of a guessed image. DDS metadata errors are labeled parse failures.
Canonical unsupported encoding errors, including a metadata valid DX10 header,
are capability limits, as are tiled dimensions that are not powers of two,
packed Xbox mip tails and images over the 64 megapixel preview limit. Invalid
dimensions, mip counts, size overflow, and truncated pixels are preview decoding
failures. Generic path/header inspection remains available when the loader
returns no DDS document. No additional DDS metadata is promised for those
failures.

### GFX

Supported uncompressed GFX v2 files expose movie and external image metadata in
Inspector. Names are escaped byte strings because no text encoding or path
policy is proved. ReRevved Tools does not execute, decompress, render, export,
or write GFX content.

### MP3

Preview displays a peak waveform for at most the first ten seconds of an MP3
stream after complete frame structure validation. ReRevved Tools does not play,
transcode, export, or write audio.

### Xbox DLC MAP

Preview displays the retained 1024 byte core as a 32 by 32 byte grid in game
view (file rows left to right, file columns top to bottom) and the separate 64
byte footer as raw bytes. Cell color is one of 16 palette entries keyed by the
low nibble. The legend names codes 0-7, and codes 8-15 have no game terrain. A
corner dot marks flag `0x40`, a corner triangle flag `0x80`, an inset outline
raw bit `0x10` and a diagonal hatch raw bit `0x20`. Hover details expose the
raw byte and high bit states without assigning terrain semantics. This
inspection preview stays read only. Use the [Map page](#map-page) for a separate
editable map.

## Direct and embedded NIF wireframes

Open a supported NIF directly, or explicitly open an FPK entry as
`Gamebryo NIF`. Both routes use the same read only Inspector and wireframe
presentation. Selecting an archive entry never opens or previews it as NIF.

The initial view selects the first assembled mesh, `Auto` projection, and a
fitted view. Preview controls are:

- `Mesh` selector: select any assembled mesh or `All Meshes`. Individual labels
  contain only the mesh number, shape block index, and data block index.
- `Projection` segmented control: choose `Auto`, `XY`, `XZ`, or `YZ`. Auto
  chooses the raw axis pair whose transformed bounds have the greatest area.
- Pan: drag the wireframe with the left mouse button.
- Zoom: use the mouse wheel while the wireframe region is hovered.
- `Fit/Reset` button beside the projection control: restore the centered, aspect
  preserving fitted view.

Changing mesh or projection restores a fitted view. `All Meshes` draws every
supported assembled mesh in common transformed space and fits their combined
transformed bounds. It does not combine the document owned geometry arrays.
Separate direct documents and archives retain independent mesh, projection, pan,
and zoom state.

Preview applies retained static node and shape transforms to positions while
generating two dimensional edges. It does not transform normals, fill faces,
shade materials, load textures, infer winding, handedness, up axis, or
coordinate space, or create GPU model resources.

Parse, model assembly, nonfinite position, unrepresentable transform, empty
bounds, and degenerate projection failures remain explicit. An assembly or
presentation failure does not hide the parsed Inspector or Archive Explorer
controls. The common context labels the failed stage and retains the exact
reason. An unclassified loader failure remains labeled as such.

## NIF material and texture source Inspector

Inspector presents the complete retained document inventory, not only the
property references of the selected Preview mesh. Direct and explicitly opened
archive NIFs share the same Inspector presentation.

### Material properties

Every retained `NiMaterialProperty` appears in source block order and is
identified by source block index. Fields appear in this order:

1. Ambient color - three retained f32 components
2. Diffuse color - three retained f32 components
3. Specular color - three retained f32 components
4. Emissive color - three retained f32 components
5. Glossiness
6. Alpha

Finite values use up to nine significant decimal digits. Positive and negative
zero remain distinct, and infinity and NaN are named explicitly. The text does
not clamp, normalize, replace, or convert these values. It makes no claim about
valid ranges, lighting, blending, shading, or appearance. An empty inventory is
reported directly.

### Texturing properties and sources

Every retained `NiTexturingProperty` and `NiSourceTexture` appears in source
block order. Texturing rows preserve the fixed nine slot sequence, raw presence
bytes, conditional descriptors and transforms, Bump and Parallax extensions, and
ordered shader records. Raw values are shown as neutral decimal, hexadecimal, or
binary32 text without assigning enum or renderer meaning.

Source rows show both retained carriers. Printable ASCII filename bytes remain
literal, backslashes are doubled, and NUL or other nonprintable bytes use
uppercase `\xNN` escapes. This is byte safe metadata display, not path or URL
interpretation. Only the exact validated combination of Use External equal to
one, a valid nonnull filename index, and a null Pixel Data reference is labeled
`Supported external source`. Every other retained combination is labeled
`Unsupported source combination`.

ReRevved Tools does not resolve these names, search archives or directories, load or
decode external textures, interpret embedded pixel data, or change Preview.

## Narrow panels

Archive Explorer actions, extraction controls, NIF Preview controls, and NIF
Inspector text use the active panel or work area width. Controls stay reachable
by shrinking or stacking when needed, and long values wrap instead of requiring
horizontal clipping.

For parser layouts, evidence qualifications, and unsupported format boundaries,
read [File format support](file-formats.md). For failed operations, start with
[Troubleshooting](troubleshooting.md).
