# File format support

ReRevved Tools identifies known formats by filename extension. It reads at most
16 bytes for the generic header display. Recognizing an extension does not mean
ReRevved Tools can parse that file.

| Format | Current support |
|---|---|
| FPK | Version 6 indexing, selected entry extraction, and embedded document opening from a validated entry |
| Asset manifest | Strict XML subset listing through `rerevved-asset-cli` |
| GR2 | Skeleton, mesh, track and animation listing through `rerevved-asset-cli`, for version 7 files. Rewriting with stored sections, with own strings, a rigid piece with another mesh, a model with one weighted mesh swapped, a model with triangles of a mesh hidden, a clip with new position and orientation tracks. Mesh export to Wavefront OBJ |
| Leader figure | A skinned glTF binary and PNG textures to a model, manifest, DDS textures and dlc.fpk through `rerevved-asset-cli figure` |
| Civilization package | New package folders, limit checks, PNG to DDS image writing, MP3 to music file writing and a preview sheet through `rerevved-asset-cli` |
| DDS | Standard and DX10 metadata parsing. Legacy 32 bit RGB/RGBA and DXT1/3/5 preview with mip levels |
| GFX | Uncompressed GFX v2 movie metadata and external image inspection |
| BIK | Extension recognition and generic file inspection |
| MP3 | Decoded waveform preview limited to ten seconds |
| NIF | Gamebryo 20.3.0.9 scene, geometry, material, texturing, source carrier, assembly, and static wireframe support |
| MAP | Xbox DLC 1088 byte envelope inspection |
| Other regular files | Generic file inspection with an unknown kind |

## FPK version 6

The core parser accepts an explicit range of bytes and returns an entry list.
All integers use little-endian byte order. The 14 byte header contains a 32 bit
version, the `FPK_` signature, two preserved unknown bytes, and a 32 bit entry
count.

Each table record has variable length. It contains a 32 bit byte count, that
many uninterpreted bytes aligned to four bytes, two preserved unknown 32 bit
fields, a 32 bit payload size, and a 32 bit payload offset. A record therefore
occupies `20 + align4(byte_count)` bytes. Payload offsets and sizes use bytes.

The parser rejects truncated tables, arithmetic overflow, records that overlap
the table, and payload ranges outside the archive.

The unknown fields remain uninterpreted, and the variable data is skipped rather
than exposed. The header field order and record alignment are also documented by
the public
[QuickBMS Civilization script](https://mirror.aluigi.org/bms/civilization.bms).

Archive entry inspection recognizes only exact leading DDS, GFX/CFX, NIF, and
ID3 signatures. ID3 is identified only as tagged audio, not as a validated MP3.
The result is a header identification, not a filename or a complete parse.
Entries without one of those signatures remain unknown. Entry length alone does
not identify MAP data, and raw MP3 frames are not inferred.

The core can write one selected entry to an explicit destination chosen by the
caller. It checks the selected byte range again, creates only a new file, and
reports selection, range, destination, open, write, and finalization failures
separately from parse errors. It never modifies the source bytes or overwrites
an existing destination.

The embedded document API can explicitly route one validated selected payload to
the existing DDS, GFX, NIF, MP3, or MAP span parser. The retained archive bytes
and selected range are unchanged, and no temporary retail file is created. A
format mismatch preserves the selected parser's exact malformed, truncated, or
unsupported content reason. Automatic format naming, bulk extraction, archive
rewriting, and repacking are outside this capability. Archive navigation and
extraction usage are documented in the
[User guide](user-guide.md#archive-explorer).

## Asset manifest

A leader archive names the files of each leader in a small XML entry. The core
reader accepts a strict ASCII subset of XML. The root is `<Asset>` or
`<Attachments>`, and each child is a self closing element whose attributes use
double quotes:

```xml
<Asset>
<Model file="hero.gr2"/>
<Animation file="hero_wave.gr2" name="Wave" ec="10" layer="camera"/>
<Texture file="hero.dds"/>
</Asset>
```

The reader keeps element and attribute order and returns every value as raw
text. It does not interpret element names, attribute names or values. It accepts
at most 64 KiB, 4096 elements and 16 attributes per element.

A unit archive also holds attachment tables. A table has the root
`<Attachments>` and one `Attachment` row for each piece a civilization adds to a
unit, such as a helmet:

```xml
<Attachments>
<Attachment file="Hero_Helmet_CHIN.xml" civ="CHIN" bone="Dummy_Helmet"/>
</Attachments>
```

`file` is the asset manifest of the piece, `civ` is a civilization code and
`bone` is the bone of the unit the piece stands on. The table of the unit
`<unit>.xml` is the entry `<unit>_attachments.xml`. The leader library keeps
tables apart from the manifests it lists. Entries that name the same bytes share
one parse, and each is listed under its own name.

Bytes outside ASCII, entities, declarations, comments, processing instructions
and elements with content are reported as unsupported XML. A repeated attribute,
a missing separator or an unterminated value is an error. Command usage is
documented in the [User guide](user-guide.md#content-commands).

## GR2

The core reads skeletons, meshes, transform tracks and animations from Granny
GR2 files. It accepts format version 7 with 32 bit pointers and eight sections:

| Profile | Byte order | Sections | Strings |
|---|---|---|---|
| Stored | Little-endian | Uncompressed | Pointers to text |
| Packed | Big-endian | Oodle1 or uncompressed, section by section | Indices into a string database |

Any other signature, version or section count, any other compression, and a
compressed section in a little-endian file are reported as unsupported. A file
is at most 2 MiB and its sections expand to at most 4 MiB. The header CRC is not
checked.

Each section holds a run of 32 bit values, a run of 16 bit values, then bytes.
For a big-endian file the reader reverses the first two runs, and the values of
the objects that the marshalling fixups place in the byte run, so that every
later read is little-endian. Pointers are never read from section bytes. The
pointer fixup table maps each pointer position to a section and offset, and a
position without a fixup is a null pointer. Fixups outside their section,
marshalled objects that overlap, and type definitions with more than 128 members
or an array width over 64 are errors. The strings one parse returns add up to at
most 4 MiB, and a track group that counts vector or text tracks must have the
whole array behind each count inside its section. A material's maps are searched
for a texture once per material and depth across the file, so maps that lead
back to each other, or to one shared graph, cost one search.

Oodle1 is an adaptive arithmetic coder over literals and copies. Each section
stream starts with nine 32 bit words, three per run, followed by one coded
stream. The decoder always produces the expanded size the section states and
reports a stream that ends before it is decoded, which is never completed with
zeros, or that its header cannot describe.

`StoreGr2Sections` writes a file again with every section uncompressed. The
header and each section's pointer fixups, marshalling fixups and expanded bytes
follow one another, each section padded to four bytes. Byte order, objects and
strings are unchanged. The header takes the new file size and a new CRC, which
is the CRC-32 of zlib over the bytes from the section table to the end of the
file. A file that would pass the 2 MiB limit once stored is an error. The game
was observed to load one unit model written this way, served under a new name.

`EmbedGr2Strings` also gives a file that names a string database its own text.
It walks the type definitions and objects from the root through every member
type that refers to another object, and takes each member name and each string
member it reaches as a string slot. Each distinct string is added once, zero
terminated, at the end of section 0, which is then padded to four bytes. Each
slot is cleared and gains a pointer fixup, kept in slot order with the section's
other fixups, and the header's string database CRC becomes zero. A slot that
already has a fixup, or an index past the database, is an error. The game was
observed to load one unit model written this way, served under a new name.

`ReplaceGr2RigidMesh` writes a rigid piece with another mesh, using a file with
its own strings as the template. A template fits when it has one mesh with one
triangle group and one bone binding, its vertices hold `Position`, `Normal`,
`Tangent`, `Binormal` and `TextureCoordinates0` as three 32 bit floats each and
fill a section of their own, and its `Indices16` fill the 16 bit run of their
section, padded to four bytes or not, with `Indices` empty. Two bytes after an
odd count of indices are padding only when nothing refers to them. Other
templates are errors. The new mesh has up to 65535 vertices of position, normal
and texture coordinate, and whole triangles of 16 bit indices. Normals are
written at unit length. Tangent and binormal are the negated directions in which
U and V grow across a vertex's triangles, made perpendicular to the normal and
unit length. The third texture coordinate is written as zero, and its meaning is
not established. The 16 bit run takes the new indices padded to four bytes, and
every pointer fixup, marshalling fixup and header reference into the byte run
after it moves by the change in length. The vertex count, index count, the
group's first triangle and triangle count and the binding's `OBBMin` and
`OBBMax` take the new mesh's values. A rename gives every string whose file name
equals `from` new text at the end of section 0, and leaves the old text in
place. It is an error when the vertices are in section 0, which is replaced
whole. The vertices of a big-endian template become 32 bit words, so their
section's marshalling fixups are dropped. A field the writer sets that the
template places inside a replaced run or past the end of its section is an
error. The game was observed to draw one piece written this way on a unit's
helmet bone, served under a new name.

`ParseObjRigidMesh` reads Wavefront OBJ text into such a mesh. It takes `v`,
`vt`, `vn` and `f` lines, needs three corners per face with a position, texture
coordinate and normal index each, and ignores other lines. Corners with the same
three indices share a vertex. V is written as one minus the OBJ value. Negative
indices, faces of more than three corners and numbers that are not finite are
refused.

`ReplaceGr2WeightedMesh` writes a model again with one weighted mesh, found by
name, swapped for another, using a file with its own strings as the template.
The mesh fits when no other mesh shares its vertex data or topology, its
vertices hold `Position`, `BoneWeights` and `BoneIndices` as four normalized and
four plain bytes, then `Normal`, `Tangent`, `Binormal` and `TextureCoordinates0`
as three 32 bit floats each, it has one triangle group, 16 bit indices with
`Indices` empty, and no morph targets, vertex or triangle maps, annotation sets
or per binding triangle lists. The new mesh gives positions in the model's bind
pose and up to four bones per vertex, named and weighted out of 255 with a sum
of 255. Each named bone must be one of the template mesh's bone bindings, whose
list is kept. A vertex stores the binding indices largest weight first, with
unused lanes zero. Normals, tangents, binormals and the third texture coordinate
are written as for a rigid piece. The vertex run and the 16 bit index run are
replaced where they stand, each padded so what follows keeps its four byte
alignment, and every pointer fixup, marshalling fixup, header reference and
section boundary after either moves by the change in length. A reference into
either run other than at its start is an error, as is an empty vertex or index
array and a field the writer sets that the template places inside either run or
past the end of its section. The vertex array's marshalling fixup takes the new
vertex count. A binding's `OBBMin` and `OBBMax` become the bounds of the
vertices weighted to its bone, each position multiplied as a row vector by the
bone's `InverseWorldTransform`. Bindings no vertex uses keep their boxes. The
four binding boxes of one retail unit model's weighted bow mesh equal bounds
computed this way. The game was observed to draw a unit body written this way,
served under a new name, with the swapped mesh in the hands.

`HideGr2Triangles` writes a model again with chosen triangles of one mesh, found
by name, made degenerate: all three of a triangle's indices become its first.
Triangle n is the 16 bit indices 3n to 3n+2 of the mesh's `Indices16`, the order
`mesh` lists them in. The index count, vertices, weights, bone bindings and
every other byte stay as they are, so only the indices and the header checksum
differ. The file must hold its own strings. The mesh must keep its indices in
`Indices16` alone, with `Indices` empty, a count of whole triangles, the run
inside its section and, in a big-endian file, outside the 32 bit word run, and
no other mesh may share its topology. An empty list, a triangle number past the
last, a number listed twice and an unknown or ambiguous mesh name are refused.

`ParseGr2TriangleList` reads the list of triangle numbers as JSON, an array of
whole numbers without signs, fractions or exponents, up to a million of them.

`ParseObjWeightedMesh` reads OBJ text as `ParseObjRigidMesh` does, with each
face following one bone as a whole: the bone the last `g` line before it names,
which is the rest of that line and may hold spaces. A face before any `g` line,
or after a bare `g`, is refused. Corners in different groups do not share a
vertex. A comment line `#bone <n> <bone name>`, with the position vertex number
n counted from 1 as `v` lines are and the rest of the line as the name, gives
that position vertex the named bone with full weight at every corner that uses
it, instead of its face's bone. A corner whose vertex has such a line needs no
`g` line, and corners of the vertex that agree in texture coordinate and normal
share one vertex whatever their groups. `ReadObjWeightedMesh` refuses a `#bone`
line without a whole number and a name after the word, a number of 0 or past the
last `v` line, and two lines for one position vertex, and reports which. Other
comments, including `#boner` and `# bone`, are ignored. The mesh's
`overriddenVertices` counts the position vertices that `#bone` lines name.
`ParseObjRigidMesh` ignores `g` and `#bone` lines.

`ReplaceGr2ClipPoses` writes a clip again with new position and orientation
curves for the bones of a list of poses, using a file with its own strings as
the template. The template must hold one animation and one track group, and the
animation must name exactly that group, which is the clip that `pose` and `clip`
read. A pose frame is a time in seconds and
one matrix per bone in the cell order `pose` prints, with the translation in
cells 12 to 14. A bone gives exactly one of `world`, its world matrix, or `local`,
its transform in its parent's space, and keeps that form in every frame; giving
both, neither, or changing form is an error that names the bone. The first frame is within 0.001 seconds of 0 and the last
within 0.001 seconds of the animation's duration, and the writer moves them onto
0 and the duration. There are 2 to 4096 frames, times increase strictly in
between, and every frame lists the same bones, at least one, each a bone of the skeleton, so no frame lists more bones than
the skeleton holds. A listed bone needs a transform track of its name. A world bone needs its parent
listed unless it is a root, and that parent must be a world bone too, so a world
bone under a local bone is an error. A local bone's parent must be unlisted or a
local bone, so a local bone under a listed world bone is an error too, and an unlisted parent keeps its curves. A world bone's local transform is its parent's
inverse world matrix times its own, and a local bone's is the matrix given, and the track's scale and shear curve, read
at the frame time, is divided out of its 3 x 3 block. A remainder that is not a
rotation to within 0.001 is an error that names the bone. Quaternions are made
sign-continuous from frame to frame. A track whose local orientation or position
is the same in every frame within 0.0001 gets a `D4Constant32f` or
`D3Constant32f` curve when the template holds that codec, and any other gets a
degree 1 `D4nK16uC15u` or `D3K16uC16u` curve with one knot per frame, which the
reader evaluates as linear blends of neighbouring frames. Each curve is built
from the template's own curve of its codec, which gives its type and its object
layout, and the template must hold one of every codec but D3K16uC16u that the
result uses. A template with no D3K16uC16u curve, which most retail Archer clips
are, gets a position keyed when its D3K8uC8u and D4nK16uC15u curves are present:
the writer adds the type `CurveDataHeader_D3K16uC16u` to the types, with the
members of the D3K8uC8u type except that `KnotsControls` takes the 16 bit element
type of D4nK16uC15u, and its curves carry format 10. Retail files declare the two
types alike in that way. The type's member records are appended to the section that
holds the curve types, number 6, which must be all 32 bit words, as retail files
store it, and the name string follows the other strings. No marshalling is needed
for the records, since the section is swapped as words, and the section's word run is
widened to cover them. A keyed curve must not point at
anything but its value array, whose element must be one unsigned 16 bit member.
A constant curve holds its float controls inline. A 15 bit quaternion stores each component in the
narrowest of the eight range table rows that holds its values over all frames,
and a vector curve scales each axis to the range of its values. Knots are 16 bit
values of a scale chosen so that the last decodes closest to the duration, and
frames whose knots would fall together are refused. The written file is then read
back as the reader reads it, and every frame's local position and orientation
are compared with their targets. A position may differ on each axis by one
thousandth of that axis's range over the frames plus 0.001, and an orientation by
0.0005 radians of rotation. The skeleton is also posed from the written curves, and the world matrix of
each listed bone may differ from the expected one by 0.05 in translation and
0.002 in each other cell, which catches local errors that add up down a chain. A
world bone's expected matrix is the authored one. A local bone's is its authored
local matrix times its parent's expected world matrix, and for an unlisted
parent that is the world matrix posed from the written file.
A larger difference, which frames too close in time or values too far apart for
16 bit knots and controls cause, is an error that names the bone. A retail clip
of 77 tracks written with 27 frames used under one twentieth of the position
tolerance, about one seventh of the orientation tolerance and under one tenth
of the world tolerances. Scale and
shear curves, tracks of unlisted bones, vector tracks, text tracks, the
animation's duration, time step and names stay as they are. The curve objects
and their value arrays are added at the end of the section that holds the track
objects, the track's curve slots point at them, and the old curve data stays in
place unused. Each new object is built from the template curve as the reader
sees it, wherever the template keeps it, and stored for the end of the section.
A big-endian template gets a marshalling fixup for each new object. The `clip`
and `pose` commands read such a file, and a retail clip of 77 tracks written with
27 frames reads back through `pose` within 0.01 world units and 0.0002 per
rotation cell of the authored matrices at the frame times. The game has not been
observed to play one.

`ParseGr2PoseFrames` reads the JSON text
`{"frames":[{"time":0,"bones":[{"name":"Root","world":[...16 numbers]}]}]}`,
where a bone may give `local` instead of `world`; a bone with both or neither is
read and refused by the writer. Other keys are skipped, whatever their values. Numbers follow the JSON grammar
and must be finite. A matrix of any other length, a key repeated in any object, a
bone name with a code point over 00FF, or text after the document is refused.

Objects are read through the type definitions stored in the file. Members are
found by name and member type, and a missing member is an error. A file with a
nonzero string database CRC stores a string index wherever a stored file has a
string pointer. It needs the database whose `DatabaseCRC` matches, which is
itself a stored profile file with a `Strings` array.

A skeleton has a name, an LOD type and up to 1024 bones. A bone has a name, a
parent index, a transform of flags, position, orientation quaternion and a 3 x 3
scale and shear matrix, and a 4 x 4 inverse world matrix. A parent index outside
the skeleton or a parent cycle is an error.

A track group has a name and up to 1024 transform tracks. A track has a name,
flags and an orientation, position and scale and shear curve of 4, 3 and 9
components. The reader accepts these curve codecs:

| Codec | Stored form | Result |
|---|---|---|
| `DaIdentity` | A dimension | No knots or controls |
| `D3Constant32f`, `D4Constant32f`, `DaConstant32f` | One float row | One control row |
| `DaK32fC32f` | Float knots and controls | One control row per knot |
| `DaKeyframes32f` | A dimension and float controls | One control row per keyframe and no knots |
| `DaK8uC8u`, `DaK16uC16u` | Quantized knots and controls, with a float scale and offset per component | Knots divided by the knot scale, controls scaled and offset per component |
| `D3K16uC16u`, `D3K8uC8u` | Quantized knots and three controls per knot | Knots divided by the knot scale, controls scaled and offset per component |
| `D3I1K16uC16u`, `D3I1K8uC8u` | Quantized knots and one value per knot | The one value scaled and offset into all three components |
| `D9I1K16uC16u`, `D9I1K8uC8u` | Quantized knots and one value per knot | A 3 x 3 row with the one value scaled and offset into the three diagonal cells |
| `D9I3K8uC8u` | Quantized knots and three values per knot | A 3 x 3 row with each value scaled and offset into its diagonal cell |
| `D4nK16uC15u`, `D4nK8uC7u` | Quantized knots and three quaternion components per knot | The dropped component rebuilt from unit length and its stored sign |

Any other codec is reported as unsupported for the whole file. Knot order and
quaternion length are not checked. Every float the reader returns is finite, or
the file is refused.

A curve is evaluated at a time in seconds. A keyed curve of degree 0 gives the
row of the first knot past the time. Degree 1 blends the two rows around the
time and degree 2 blends three rows as a quadratic B-spline. A higher degree is
reported as unsupported. `DaKeyframes32f` rows sit one animation time step apart
and are blended linearly, which is a choice of this reader between the stored
rows. A blended quaternion is normalized, and each key is taken with the sign
that keeps it within a quarter turn of the key before it, so the blend follows
the shorter arc. `DaIdentity` gives zeros, the identity quaternion or the
identity matrix.

A pose places every bone of a skeleton at one time. Each track drives the bone
of the same name, and a bone without a track keeps its stored transform. A local
matrix is the rotation times the scale and shear matrix, followed by the
position, and a world matrix is the parent's world matrix times the local one.
World matrices use the cell order of the stored inverse world matrix, with the
translation in cells 12 to 14. The placement a model stores for its skeleton is
not applied.

A file may hold up to 64 meshes. A mesh has a name, up to 65536 vertex
positions, up to 1048576 triangle indices from its 32 bit or its 16 bit index
array, and the names of up to 256 bones it follows. A vertex may carry up to
four weights out of 255 and as many indices into those bone names. An index
count that is not a multiple of three, an index past the vertices or a weighted
index past the bone names is an error. A file whose root has no `Meshes` member
has no meshes.

A vertex may also carry a normal and a first texture coordinate set, each stored
as 32 bit floats. A mesh binds up to 256 materials. A material has a name and a
texture source, the path of the source file as the exporter stored it. A
material without a texture of its own takes the first one its maps reach,
through at most four materials. The file name at the end of that path is the
name of the texture's archive entry. A mesh may split its triangles into up to
4096 groups, each a run of triangles with a material index. A group that runs
past the triangles is an error. A group whose material index is past the bound
materials has no material.

Skinning moves a stored position by each bone it follows: the bone's inverse
world matrix, then its posed world matrix, blended by the weights. A mesh
without vertex weights follows its first bone as a whole. A bone name the
skeleton lacks is an error.

Tangents, further texture coordinate sets, morph targets, material parameters,
texture pixels, vector tracks and text tracks are outside this capability.
Writing is supported only for `StoreGr2Sections`, `EmbedGr2Strings`,
`ReplaceGr2RigidMesh` and `ReplaceGr2WeightedMesh`. No other change to a GR2
file is written. Command usage is documented in the
[User guide](user-guide.md#content-commands).

The section, fixup, type, skeleton, mesh, curve and Oodle1 reading and the curve
evaluation are ported from
[blendergranny](https://github.com/Rasetsuu/blendergranny/tree/aec91bbd8e244d82277d1f5435dc20feff3086f9)
under its [MIT terms](../licenses/blendergranny-LICENSE.txt). The `D3K8uC8u`,
`D3I1K8uC8u`, `DaConstant32f`, `DaK32fC32f`, `DaKeyframes32f`, `DaK8uC8u`,
`DaK16uC16u`, `D9I1K16uC16u`, `D9I1K8uC8u` and `D9I3K8uC8u` layouts follow
[lslib](https://github.com/Norbyte/lslib/tree/6f5f6987d10d8485876b8368431c948e4dea4f83/LSLib/Granny/Model/CurveData)
under its [MIT terms](../licenses/lslib-LICENSE.txt). Tests use only files built
in the test from synthetic values. No retail file or decoder output is included.

## Leader figure writing

`BuildLeaderFigure` makes the files of a leader figure from a figure
description, a skinned glTF binary and PNG textures, with no template and no
file taken from the game. `BuildFigureGr2` writes the model from a
`FigureInput`, and `ReadGltfFigure` reads that input from a `.glb` file. Usage
is in the [User guide](user-guide.md#content-commands).

`ReadGltfFigure` reads glTF 2.0 binary through
[cgltf](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)
under its [MIT terms](../licenses/cgltf-LICENSE.txt). The file holds one mesh
node with one skin. Every primitive is a triangle list with a named material and
`POSITION`, `NORMAL`, `TEXCOORD_0`, `JOINTS_0` and `WEIGHTS_0`. Primitives that
read the same five accessors share one vertex array, and others are
concatenated. Non-zero `WEIGHTS_1`, sparse accessors, accessors with no buffer
view, accessor or buffer view ranges outside their buffer, non-finite matrices,
morph targets, Draco compression and buffers in separate files are refused, and
each accessor is checked before any element is read. The skin's joints, every
node under its skeleton root and every node named like a convention bone become
bones, so non-deforming helper nodes are kept. A joint's inverse bind matrix
must equal the inverse of its node's bind world matrix, so a posed armature is
refused by bone name.

Every glTF animation is sampled at the sorted union of the keyframe times of its
channels, shifted so the first is 0, into one world matrix per bone and sample.
Translation, rotation and scale channels with LINEAR interpolation are read,
rotations are blended by spherical interpolation, and a node or property
without a channel keeps its rest value. Keyframe times are one sample only when
they are exactly equal. Each world matrix is composed through
the whole node hierarchy, including ancestors that are not bones. STEP and
CUBICSPLINE samplers, morph target weights, channels that do not target a node's
translation, rotation or scale, two channels for one property, an animated node
with a matrix, keyframe times that do not strictly increase and more than 256
animations, 4096 samples in one animation, 262144 keyframes in one animation,
1048576 keyframes in all or about a million bone matrices in all are refused.

The writer emits big-endian version 7 with eight sections: the objects, a
16 bit index zone and the pointer arrays and strings in section 0, the skinned
vertices in section 3, and its own type definitions in section 6. The file
holds no string database and no compression. One marshalling fixup covers up to
20000 vertices. The file is limited to 65535 vertices, 255 bone bindings, 4096
triangle groups and 2 MiB. A vertex keeps its four largest influences, each
rounded to a weight out of 255 with a sum of exactly 255. The types declare the
members that retail leader models were observed to hold and omit the members the
3ds Max exporter added to materials, bitmaps and the camera bone. These are
observations from retail files, and their significance at run time is
unverified. One model of a retail leader's size, written this way, was observed
to load and animate in the game. Vertices are 64 bytes: position, four weights,
four bone indices, normal, tangent, binormal and one texture coordinate pair.
The tangent is the negated direction in which U grows, made perpendicular to the
normal. The binormal is perpendicular to both, on the side the negated direction
in which V grows points to, so skewed texture coordinates do not skew the frame.

The skeleton has `GrannyRootBone` as its only root. `Bone_Camera01`,
`LeaderHead_POINT`, `Target_PushByLeader` and `_EYE_TARGET` follow it as its
children, and the model's other bones after those, parents first. A convention
bone the glTF file holds keeps its transform, scaled with the rest of the
figure. One it lacks is added with fixed values that the scale does not change,
and reported. `EYE_TARGET` also counts as the eye target. Only
`Bone_Camera01` has `ExtendedData`: `GrannyTrackMasks` with `TrackMaskGlobalLayer`
0 and `TrackMaskcamera` 1, and a `CameraInfo` of a simple camera.

Mesh space is the glTF space turned to Z up, so a point `(x, y, z)` becomes
`(x, -z, y)`, then scaled by one uniform factor. `InitialPlacement` is a turn of
-90 degrees about Z, and each bone's inverse world transform is the inverse of
its bind world matrix in mesh space, in row vector layout. Skeleton space is
mesh space turned back by the placement, and each local transform is read from
the skeleton space world matrices, as position, orientation and scale and shear
with the flags set only for a part that is not the identity. A bone with a
negative scale keeps its mirror in the scale and shear, and a bone with a zero or
non-finite scale is refused. Each binding's oriented box holds its
vertices in the bone's own space. A bone's `LODError` is the longest offset of
its children, or half its own offset for a leaf.

Each material is one of three techniques. `skin` and `lash` use the skin shader
and `eye_overlay` the eye overlay shader. A texture name is written as given.
The base texture is also stored as the material's base map, and the other roles
fill the shader's texture slots by number, with no slot for a role the technique
does not have.

`BuildFigureClipGr2` writes one sampled animation as a clip file of its own, in
the same big-endian version 7 container, with no meshes, materials or
skeletons. The file holds one track group named `GrannyRootBone` and one
animation named for the clip, with `Duration` the last sample time, `TimeStep`
the median gap between samples (a thirtieth of a second for a single sample)
and `Oversampling` 1. The group's `InitialPlacement` is the model's. There is
one transform track for every bone the model holds, the root and the convention
bones included, in byte order of name, with `Flags` 0 and a
`TransformLODErrors` entry that is the bone's `LODError` in the model. Each
sample is converted exactly as the model's bones are, with the same scale, Z up
turn and placement, so the clip's local transforms match the model's. A
convention bone the figure lacks stays at its typed values. A quaternion that
points away from the one before it is negated first.

An orientation that stays within 1e-6 of its first sample is a `D4Constant32f`
curve, a position a `D3Constant32f` curve, and a scale and shear that stays
within 1e-6 of the identity a `DaIdentity` curve of dimension 9. A constant scale
and shear that is not the identity is a `DaConstant32f` curve. Any other curve
is `DaK32fC32f` of degree 2 with one control per sample. Its knots are 0, then
for each sample but the first and last the sample time less half the gap before
it, then the last sample time. The controls are solved so that the curve, as the
pose code evaluates it, passes through every sample: the evaluation blends three
neighbouring controls at each sample time, which gives a tridiagonal system with
the first and last rows the samples themselves. A clip whose sample times are too
close together or too far apart for finite knots, or whose system has no
solution, is refused. Each curve type has a header member `CurveDataHeader_<codec>` of a
`Format` and a `Degree` byte. `DaIdentity`, `D3Constant32f`, `D4Constant32f` and
`DaConstant32f` have formats 2, 4, 5 and 3 with degree 0, and `DaK32fC32f` has
format 1. A clip has only sections 0 and 6, like the game's own clips. The curve
objects hold bytes of mixed widths, so they sit at the end of section 0, after its
8 bit zone, with one marshalling fixup each that names the object's type. The
other objects, with the `Knots` and `Controls` arrays, are in the 32 bit zone of
section 0. The model's type section does not hold the curve types, and a model
has no marshalling fixup in section 0.

The manifest is CRLF text with an `Asset` root, one `Model`, an `Animation` row
for each animation of the description with its `file`, `name`, `ec` and optional
`layer` in that order, and one `Texture` row for each distinct texture name the
model uses. The archive entries are the model, the manifest, the clips in
description order and the converted textures, with lower case names, in that
order. The clips may hold 64 MiB in all. A PNG becomes a linear
little-endian DXT file, DXT1 without an alpha channel and DXT5 with one. A
normal or sref texture of power of two sides gets a full chain of mip levels,
and any other texture has one level. A `.dds` name in the description is the
bare name of a file the game supplies, so it is written into the model and the
manifest and no file is made for it.

Tests build their glTF binaries from numbers and read the written files back
with the library's own GR2, manifest and FPK readers. A clip is also posed on
the written model and compared with the glTF samples at every sample. No retail file is
included, and a model that loads in this reader is not a model proved to load in
the game.

## Civilization package

A civilization package is a folder in the format that ReRevved's custom
civilization loader reads. Its name is the package id. It holds:

- `mod.toml`, with `manifest_version = 2`, a `[mod]` table giving the `id`,
  `name` and a `version` of two numbers, and a `[content]` table whose `kind` is
  `civilization` and whose `definition` names the definition file.
- The definition file, TOML with the keys `civilization`, `leader`, `colour` as
  `"#RRGGBB"`, `cities`, the optional lines `starting_bonus` and
  `special_units`, and an `[era_bonuses]` table with `ancient`, `medieval`,
  `industrial` and `modern`.
- `icon.dds`, `leader.dds` and `leader_large.dds`.
- Optionally `music.mp3` and `music_short.mp3`, the greeting music. The game
  ignores `music_short.mp3` without `music.mp3`, so `validate` refuses it.

`validate` reads only regular files directly in the folder and refuses a link in
place of one.

Each image is an uncompressed 32 bit DDS file: a 124 byte header after the
signature, a 32 byte pixel format with the RGB and alpha flags, the masks
`0x00FF0000`, `0x0000FF00`, `0x000000FF` and `0xFF000000`, and exactly
`width * height * 4` bytes of pixels after the 128 byte header, stored blue,
green, red, alpha. The writer sets the linear size flag and field.

Each music file is bare MPEG audio Layer 3 frames and nothing else: MPEG-1,
MPEG-2 or MPEG-2.5, at least one frame, and no ID3 tag before or after them. A
frame is 144 (MPEG-1) or 72 (MPEG-2 and MPEG-2.5) times its bitrate in bits per
second, divided by its sample rate in hertz, plus one byte when its padding bit
is set. A frame that is not Layer 3, or has a free format bitrate or a reserved
version, bitrate index or sample rate index, is refused, and so is any byte
after the last whole frame. A Xing or Info frame counts as a frame, so a file
that begins with one is accepted. The game's own greeting music is 22050 Hz
stereo at 64 kbit/s. `audio` accepts other formats and adds a note to its
result, and `validate` reports frames that differ in sample rate or channel mode
as `mixed`. `audio` cuts a leading ID3v2 tag, with its footer when the tag has a
real one, and a trailing ID3v1 tag from an MP3 file and copies the frames
without encoding them again. The ID3v1 tag is the 128 bytes that start with
`TAG` where the whole frames end, so the same bytes inside a frame are audio.

The limits come from a table,
[civilization_limits.toml](../res/civilization_limits.toml), compiled into the
build: text is printable ASCII without `@` or `%`, names hold up to 63
characters, the two optional lines 120 and an era bonus 80, there are exactly 16
cities, no file passes 1 MiB, the icon and small portrait are 128 by 128, the
large portrait is 348 high and at most 512 wide, and a music file is at most
71136 bytes, or the file limit when that is smaller. ReRevved publishes the same
table, and a build of the game with other limits is checked by passing its table
with `--limits`. A table that lacks a limit is refused with the name of the
first one missing. Each file the table names is a plain file name, never a path,
so a table cannot reach outside the package folder. Validation reports one that
is not.

The manifest checks cover what a civilization package needs. The game applies
its whole manifest grammar when it loads the package, and that decides whether a
package loads.

## FPK v6 archive writing

`EncodeFpkArchive` accepts an owning `FpkArchive` of explicit names and opaque
payload bytes. Empty archives
and empty payloads are allowed. Names contain 1 to `0x7FFFFFFC` bytes, each in
`0x01` through `0x7F` except slash and backslash. This admits ASCII controls.
Names are not filesystem paths. NUL and non-ASCII bytes are rejected. Names must
be unique after ASCII case folding, and distinct folded names with the same
registered lookup CRC are rejected. That CRC uses reflected polynomial
`0xEDB88320`, initial value `0xFFFFFFFF`, and no final XOR.

Encoding preserves caller record and payload order. It emits little-endian
version 6, `FPK_`, two zero header bytes, and a 32 bit entry count. Each record
contains the counted, nonterminated name, zero padding to `align4(nameLength)`,
two zero metadata words, a 32 bit payload size, and a 32 bit absolute offset.
Record size is `20 + align4(nameLength)`. Payloads follow the table
contiguously without alignment, gaps, trailing bytes, compression, or a footer.
The same model produces identical bytes.

`CalculateFpkArchiveLayout` checks sizes without requiring payload allocation.
Encoding additionally validates name bytes and uniqueness. Entry count, table
end, each payload size and offset, and total archive size must fit unsigned 32
bit values. Vector capacity and stream length limits also apply. These are tool
limits, not established practical guest allocation limits.

The
[FPK authoring evidence](https://github.com/ReRevvedRecomp/rerevved-research/blob/99d0b9f52ed5fd83759c617ca59a7fee7ee99e10/manifests/fpk-v6-authoring-boundary.json)
(RVA-F-0074, `grammar`, `nameLookup`, `payloadRules`, and `writerBoundary`)
supports this new archive subset. Imported archive mutation, donor repacking,
and nonzero metadata authoring are outside this API. It produces intermediate
offline artifacts and establishes no payload validity, runtime acceptance, or
playability.

## DDS

The core parser accepts an explicit range of bytes and returns a metadata
record. It supports the standard 128 byte DDS description and the 148 byte form
with a `DDS_HEADER_DXT10` extension. All fields are 32 bit values in
little-endian byte order. The base layout is the `DDS ` signature, a 124 byte
`DDS_HEADER`, and its embedded 32 byte `DDS_PIXELFORMAT`. The parser reads the
DX10 extension only when the pixel format flags include `DDPF_FOURCC` and the
FourCC is `DX10`.

The parser rejects truncated metadata, an invalid signature, and incorrect
header or pixel format structure sizes. It preserves header values, FourCC
bytes, masks, reserved bytes, capabilities, and raw DX10 fields without guessing
their meaning.

The GPU free DDS document decoder previews legacy 2D textures as RGBA8. It
accepts 32 bit `DDPF_RGB` data with optional `DDPF_ALPHAPIXELS`, nonoverlapping
contiguous eight bit RGB masks, and a matching alpha mask when alpha is
declared. RGB data without declared alpha becomes opaque. It also decodes FourCC
`DXT1`, `DXT3`, and `DXT5` through the role neutral Xbox block codec.

The document retains complete mip levels' dimensions, absolute source byte
ranges, and RGBA8 pixels. Its `rgba8` member retains the top level pixels for
existing callers. Additional levels are read only when `DDSD_MIPMAPCOUNT`
(`0x20000`) is set. A zero mip count still means one level. Dimensions halve
with a minimum of one. A count beyond the chain ending at 1x1, a truncated later
level, or an unsupported later packed tail leaves the complete levels available
and records a typed, nonfatal `mipIssue`. Truncated top level data still fails
decoding. Every source range is checked before pixel decoding. The sum of
complete levels' pixel counts must fit 67,108,864 pixels (64 Mpx). An allocation
free check of header dimensions and source ranges returns `PixelLimitExceeded`
before allocating descriptors or pixels.

Linear rows and block rows are tightly packed regardless of the header pitch
hint. Payload layout is never detected. The default is linear little-endian. An
Xbox tiled file read as linear decodes to scrambled pixels. Callers select the
layout explicitly as described in
[Xbox DDS layouts and writing](#xbox-dds-layouts-and-writing).

DX10 formats, other FourCC encodings, other bit counts or masks, cubemaps,
and volume textures remain unsupported for preview. The application viewer
owns OpenGL upload, presentation, and texture lifetime. Preview never modifies
or writes a source file.

The layout and minimum validation follow Microsoft's DDS documentation:

- [DDS programming guide](https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dx-graphics-dds-pguide)
- [DDS pixel-format reference](https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dds-pixelformat)
- [DX10 extension reference](https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dds-header-dxt10)

## Texture import

The UI free core imports an explicit byte range as PNG. PNG import accepts 8 bit truecolor and truecolor with alpha, and 1, 2,
4, or 8 bit palette images expanded to RGBA8. Palette and truecolor transparency
chunks retain source alpha availability. RGB input without alpha imports with
opaque pixels. 16 bit and
grayscale PNGs have distinct rejection reasons. Invalid chunk ranges, CRCs, zlib
checksums, truncated data, unsupported color layouts, and trailing bytes are
rejected. Encoded input and inflated PNG scanlines must each fit a signed 32 bit
decoder length. PNG dimensions are limited to 67,108,864 pixels (64 Mpx),
checked from IHDR before decoding. Larger images return `PngPixelLimitExceeded`
with the exact pixel limit in the message. Before allocating scanlines, import
rejects an expected inflated size greater than
`1032 * compressed IDAT bytes + 1024` as `InvalidPng`. Allocation failures at the
PNG import boundary return `AllocationFailed` with an insufficient memory
message.

PNG decoding uses
[stb_image v2.30](https://github.com/nothings/stb/tree/013ac3beddff3dbffafd5177e7972067cd2b5083),
compiled for in memory PNG decoding only, under its
[MIT or public domain terms](../licenses/stb-LICENSE.txt). DXT encoding uses
stb_dxt from the same revision and terms, except that a DXT1 block with
transparent texels uses a simple bounding box fit.

## Xbox DDS layouts and writing

The UI free `EncodeXboxDds` API accepts explicit RGBA8 mip
levels and an `XboxDdsSpec` naming A8R8G8B8, DXT1, DXT3, or DXT5 and a payload
layout. Level zero comes first. Subsequent dimensions are the exact halving of
the previous level with a minimum of one. The writer requires the exact pixel
byte count and never resamples. `GenerateXboxMipLevels` is an explicit opt-in
helper for power of two images. Its count includes the source level. Each
additional level uses a 2x2 box average independently per RGBA channel, with
round half up. A one pixel axis replicates its edge. Channels are averaged
without color space conversion or alpha weighting.

`LinearLittleEndian` is the parser and writer default. Levels follow one another
without padding after the 128 byte header. A8R8G8B8 uses B,G,R,A bytes. DXT uses
little-endian BC blocks, including complete blocks for partial edges. This
layout supports nonsquare levels, levels whose dimensions are not powers of two,
and 1x1 levels.

`XboxTiledBigEndian` requires power of two dimensions. For each declared level
before the packed tail, storage begins at `128 + regionOffset` and occupies
`tiledSize` bytes from the codec's `XboxMipChain`. Only declared regions are
emitted. Padding is zero. Writing encodes blocks, calls `TileSurface`, then
`SwapEndian`. Reading swaps each padded region before `UntileSurface` and pixel
decoding. ARGB swaps bytes within 32 bit words. DXT swaps bytes within 16 bit
units. The header stays little-endian. The DDS header does not identify this
payload layout, so the caller must select it. The parser never detects or
guesses it from bytes.

Writing any declared level at or beyond `packedTailBaseLevel` returns
`PackedMipTailUnsupported`. Reading rejects a base level already in the tail. A
later tail sets `mipIssue` and preserves the complete preceding levels. Those
levels share a region and require the tail base pitch and packed block origins
rather than separately tiled surfaces. Their container placement is unresolved
in this API. This restriction keeps the standalone level placement consistent
with the codec without guessing a packed tail representation. Unsupported
formats and layouts, invalid level dimensions or storage, size overflow, and
tiled inputs whose dimensions are not powers of two also have typed errors.

Output uses a standard 128 byte DDS description: signature `DDS `, header size
124, pixel format size 32, zero depth, secondary caps, and reserved fields.
A8R8G8B8 uses flags `0x100f`, row pitch `width * 4`, pixel format flags `0x41`,
32 bits per pixel, zero FourCC, and R/G/B/A masks `0x00ff0000`, `0x0000ff00`,
`0x000000ff`, and `0xff000000`. DXT uses flags `0x81007`, top level linear
block size, pixel format flags `0x4`, the selected FourCC, and zero bit count
and masks. Multiple levels add `DDSD_MIPMAPCOUNT` (`0x20000`), the level count,
and `DDSCAPS_MIPMAP | DDSCAPS_COMPLEX` (`0x400008`) to `DDSCAPS_TEXTURE`
(`0x1000`). A single level has zero mip count and neither added capability.

These APIs are role neutral. They establish no CivRev role's dimensions, format,
mip policy, byte order, tiling, channel meaning, or runtime acceptance.

## Named map heights DDS

`EncodeHeightsDds` and `ParseHeightsDds` handle the
`Map%s_Heights.dds` role in one fixed layout: the layout shared by every shipped
numbered map heights file (`Map%d_Heights.dds`). The input is exactly 512 x 512
unsigned 16 bit samples, row major in file row order. Output is 524,416 bytes: a
fixed 128 byte header followed by one tight level of little-endian 16 bit
samples.

The header has signature `DDS `, header size 124, flags `0x1007`, height and
width 512, zero pitch, depth, and mip count, pixel format size 32, pixel format
flags `0x20000` (luminance), zero FourCC, 16 bits per sample, R mask `0xffff`,
zero G/B/A masks, caps `0x1000`, and zero for every other field. The parser
accepts only those exact 128 header bytes and the exact total length, so the
writer and parser fail closed for any other size, format, or mip declaration.

This layout matches every shipped file. It is not a proved loader requirement.
The title's sample byte order transfer, the mapping from samples to map tiles
and world positions, the vertical scale, and runtime acceptance remain unproved.
A [map pack](#map-pack-output) carrying this layout loaded and played in game.

## Named map blends and lightmap DDS

`EncodeTerrainDds` and `ParseTerrainDds` handle the
`Map%s_MountainHill_Blends.dds` and `Map%s_Lightmap.dds` roles. Every shipped
numbered map file of each role is one linear DXT1 level: blends are 2048 x 2048
(2,097,280 bytes) and lightmaps 4096 x 4096 (8,388,736 bytes), each a 128 byte
header followed by little-endian DXT1 blocks.

The header has signature `DDS `, header size 124, flags `0x1007`, height and
width equal to the side, zero pitch, depth, and mip count, pixel format size 32,
pixel format flags `0x4` (FourCC), FourCC `DXT1`, caps `0x1000`, and zero for
every other field. Every shipped blends file uses this header, as do most
shipped lightmaps. A few lightmaps also declare the linear size (flags
`0x81007`, pitch `0x800000`), which the writer does not produce. The parser
accepts only the writer's exact 128 header bytes and the role's exact length.

The encoder takes an RGBA image of the role's exact side, forces every alpha to
255 so no block uses DXT1 punch through, and encodes with the shared role
neutral DXT1 encoder.

The Map page encodes the generated blends and lightmap this way (see
[Generated named map terrain](#generated-named-map-terrain)). A
[map pack](#map-pack-output) carrying both roles loaded and played in game.

## Generated named map terrain

`GenerateTerrainFromTiles` builds the heights samples and the blends and
lightmap images from a 1024 byte tile core. Image tile (row i, column j) covers
file tile (row j, column i), the transpose observed in the game's DLC maps. Each
tile's low nibble selects its kind: 0 sea, 4 hill, 6 mountain, 7 the polar code,
and every other value flat land.

| Kind | Height | Blends | Lightmap level |
|---|---|---|---|
| Sea | 20500 next to land, 11000 two tiles out, 1200 beyond | black | 175 / 174 / 188 |
| Flat land | 29200 | black | 207 / 206 / 217 |
| Hill | 33000 plus a peak of about 5000 | red disc | 148 / 148 / 165 |
| Mountain | 39500 plus a ridge that rises with depth into the range | green rim, blue deep inside a range | 92 / 92 / 120 |
| Polar | 30000 | black | 133 / 132 / 151 |

Sea distance is the Chebyshev distance to the nearest land tile. Per tile levels
are smoothed across tile borders. Each hill tile places its peak and its red
disc at one centre jittered within the tile. Mountain tiles merge into ranges
with a ragged edge. Their height rises with the distance inside the range, so
each range has a ridge along its middle, and ridged noise adds crags. Value
noise scaled by kind roughens all heights, and heights above 54000 are
compressed smoothly toward 65000. Blends are drawn at full size with hard, noisy
mask edges, and blue replaces green only deep inside a range, so channels never
mix in one pixel, as in the shipped numbered maps. The lightmap multiplies its
levels by relief shading lit from the image's top left, computed on the 512 grid
and bilinearly upscaled. Noise is seeded from the core bytes, so the same grid
always produces the same images. Levels follow the per kind averages of the
shipped DLC maps, and mountain and hill mask coverage and relief follow the
shipped numbered maps. They are not the game's own terrain construction.

## Asset pack output

The UI free core `WriteAssetPack` API writes a complete override pack under an
existing caller selected destination root:

```text
<destination>/<id>/
  asset-pack.toml
  assets/<key path>
```

The manifest contains integer `manifest_version = 1` and an `[asset_pack]` table
with `id`, `name`, and `version`. Optional `author` and `description` values
are strings. IDs contain lowercase ASCII letters and digits separated by single
hyphens, with no leading or trailing hyphen and a maximum of 63 characters. The
ID matches the output directory. Names contain at least one nonwhitespace
character. Versions contain exactly two nonempty ASCII decimal components,
`major.minor`. Leading zeros are allowed. There is no format level payload size
or name length limit.

A map pack's manifest adds display metadata that names its scenario file slot
and each scenario's ID and name. The pack's `dlc.fpk` stays authoritative:

```toml
[map_pack]
slot = 7

[[map_pack.scenarios]]
id = 105
name = "Island Duel"
```

`slot` and each `id` are decimal integers and each `name` is a string.

Keys are relative forward slash paths inside `assets/`. Absolute paths,
traversal, backslashes, empty or dot segments, embedded NUL, and drive like
roots are refused. On every platform the writer also refuses colons, components
ending in a dot or space, reserved Windows device names such as `CON`, `COM0`,
`CONIN$` or `NUL .txt`, the characters `< > " | ? *`, and control characters.
Keys and metadata use UTF-8. The writer emits deterministic ASCII TOML using
escaped Unicode scalars. At least one asset file is required. Zero byte assets
are allowed. Duplicate keys compare exact case. Case distinct names can fail
creation on a case insensitive filesystem.

The writer validates the description before writing and refuses an existing
`<destination>/<id>`. It writes assets into a unique staging holder inside the
destination root, writes the manifest last, validates the staged pack, and reads
every asset back for exact byte comparison. A no replace rename publishes the
completed pack. Failure cleanup targets only the newly created staging holder.
An OS cleanup failure is reported explicitly and can leave that holder. A
published pack is never removed during cleanup.

`ValidateAssetPack` returns all discovered violations and warnings with paths
and field names. It checks manifest fields, directory identity, regular files,
links/reparse points, allowed runtime paths, and nonempty assets. The only files
allowed outside `assets/` are `asset-pack.toml`, `icon.png`, `README.md`, and
root filenames beginning with `LICENSE`. Unknown manifest fields are warnings.
The standalone reader supports single line basic/literal strings, bare keys,
simple tables, the `[[map_pack.scenarios]]` array of tables, comments, and
scalar schema values. Other TOML forms report unsupported syntax. It is not a
general TOML validator. It does not read or write ZIP archives.

Pack validation establishes filesystem and manifest structure. Asset bytes are
opaque: it does not prove that the title consumes a key or accepts an asset's
encoding. Installation, selection, activation, and runtime acceptance remain
outside this API.

## Map pack output

A map pack is an [asset pack](#asset-pack-output) whose only asset is
`assets/map-pack/dlc.fpk`. `AssembleMapPack` builds that FPK v6 archive from
one or more map drafts with these entries, in order:

| Entry | Content |
|---|---|
| `DLCScenarioData<slot>.xml` | Canonical scenario XML with every map's entries. Slot 5 to 31 |
| `<MAP>.map` | The 1024 byte grid followed by 64 bytes of 0xFF |
| `Map<MAP>_Heights.dds` | Heights DDS |
| `Map<MAP>_MountainHill_Blends.dds` | Blends DXT1 DDS |
| `Map<MAP>_Lightmap.dds` | Lightmap DXT1 DDS |

The four map entries repeat for each map. Each map has its own `MAP` name, and
every scenario entry uses an ID of 100 or more that no other entry in the pack
uses. The game's own scenario files use slots 0 to 4 and lower IDs. Assembly
refuses an archive over ReRevved's 256 MiB limit. The pack ID is at most
39 characters. Each payload is parsed back before packing, and the archive is
parsed back entry by entry. `ExportMapPack` writes the pack without replacement,
validates it and compares `dlc.fpk` byte for byte. The receipt records its size
and SHA-256.

ReRevved registers each enabled map pack before the game starts and refuses
one whose archive entry names, `MAP` names or scenario IDs repeat, within the
pack or against an earlier enabled pack. A single map pack with a one letter
name loaded, listed in Choose Scenario and played several turns in game.

## Xbox DLC map envelope

The ReRevved Tools parser accepts exactly 1088 bytes and preserves them as two
separate ranges: a 1024 byte map core and a 64 byte footer. Shorter inputs
report a truncated record. Longer inputs report an unsupported length. The
parser does not modify the source or assign a semantic purpose to the footer. A
non-`0xFF` footer remains structurally inspectable. See the
[User guide](user-guide.md#xbox-dlc-map) for grid and hover behavior.

The UI free edit model exposes static version 1.3 facts from the
[tile-semantics evidence](https://github.com/ReRevvedRecomp/rerevved-research/blob/76ba2694527a5df65cc7b8065d8af9c99b6d4464/manifests/xbox-map-tile-semantics-boundary.json).
`MapNativeCell` converts zero based file tile `(row, column)` at byte offset
`32 * row + column` to native `(x, y) = (row, 31 - column)` and native cell
index `i = 40 * x + y`. Both file coordinates must be in 0 through 31. This
fixes the native stride 40 mapping. An in game run of an asymmetric probe map
showed the game drawing file rows left to right and file columns top to bottom,
so north is file column 0 (native `y = 31`). The editor grid, minimap and
preview use that transposed view and `MapTileAtPoint` maps screen x to file row.

`MapTerrainName` returns only the six canonical names in the
[Research terrain discriminator](https://github.com/ReRevvedRecomp/rerevved-research/blob/76ba2694527a5df65cc7b8065d8af9c99b6d4464/manifests/unique-era-ability-effect-ownership.json):
0 sea, 2 plains, 3 forest, 4 hill, 5 desert and 6 mountain
(`/terrainYieldBoundary/terrainDiscriminator`). Values 1 and 7 through 15 have
no Research name here. `MapTerrainInferredName` labels code 1 grassland and code
7 polar ice from retail DLC map usage: across 30 retail map sets only codes 0-7
occur, 122 of 150 start markers sit on code 1, and code 7 fills file columns 0-1
and 30-31 next to sea only. These labels are inferred, not Research names. The
editor does not warn on them. The loader stores all low nibble values without a
local range check or clamp. That admission does not prove authoring validity,
safe table membership or final retained terrain.

`DescribeMapTileBits` exposes all four high bit descriptions and their set/clear
states. The writes below apply when the corresponding file bit is set. The
[corrected loader encoding](https://github.com/ReRevvedRecomp/rerevved-research/blob/76ba2694527a5df65cc7b8065d8af9c99b6d4464/manifests/map-authoring-loader-boundary.json)
and tile semantics evidence distinguish the native halfword flag plane, byte
edge plane and coordinate arrays:

- `0x10` sets halfword flag `0x400` and clears halfword flag `0x80` on this
  cell. Nonzero terrain also sets halfword flag `0x10`, increments a loader
  counter and advances linear congruential state. Terrain 0 skips that
  additional write. A selected artifact presence consumer tests `0x400`, and
  selected consumption conditionally clears it. A selected resource callback's
  negative resource arm requires halfword `0x10` set and `0x400` clear. The
  loader's nonzero terrain `0x10` write coexists with `0x400`, which suppresses
  that arm. The loader written state alone does not trigger it
  (`/highBits/halfwordFlags/0/qualification`). The counter and state effects and
  complete consumers remain unresolved. This gives no universal meaning to file
  bit `0x10` (`/highBits/halfwordFlags/0`, `/dependencies/4/use`).
- `0x20` appends `(31 - column, row)` to two eight entry coordinate arrays for
  the first eight markers in file order, without deduplication or a terrain
  predicate. Later markers are ignored. This establishes a starting coordinate
  storage seam, with player assignment, successful placement and unmarked
  entries unresolved. It is not halfword flag `0x20`
  (`/highBits/coordinateMarkers`).
- `0x40` ORs byte edge flag `0x2` on cell `i` and `0x8` on cell `i + 40`,
  corresponding to file tile `(row + 1, column)`.
- `0x80` ORs byte edge flag `0x4` on cell `i` and `0x1` on cell `i - 1`,
  corresponding to file tile `(row, column + 1)`. Both directional pairs have
  no local clipping or wrapping. Edge geometry and safe combinations remain
  unresolved (`/highBits/edgePairs`).

`MapDraftWarnings` returns advisory warnings with typed kinds and tile offsets:
`0x40` on file row 31 writes into native padding row 32. `0x80` on file column
31 crosses the native row boundary at `y = 0`, including `E[-1]` at native
`x = 0`. Each marker after the first eight in file order receives an ignored
marker warning. Terrain 0 with file `0x10` receives the distinct handling
warning, and every terrain code with neither a Research nor an inferred name
receives a missing name warning. `MapStartMarkerAdvice` separately reports a
draft with fewer than five `0x20` markers, the count in every retail map set.
Warnings neither block edits nor alter bytes, and their absence does not prove
safe or successful authored map loading.

The loader requests 1024 bytes without a returned count equality check and has
no direct footer read or rejection in this owner. Conditional stack buffer
lookahead can reach index 1056. This is not delivery of footer bytes
(`/lengthBoundary`). Footer meaning, required footer presence, validity of a
bare core, safe acceptance of trailing bytes and deterministic short file
behavior remain unproved. These static facts do not establish runtime loading or
a safe general writer contract. Tests use generated synthetic records and
contain no retail bytes.

## Scenario XML writing

`EncodeScenarioXml` accepts a `ScenarioDocument` of ordered entries. Each entry
contains `MAP` (default `NONE`), boolean `bMultiplayer` (default false), signed
32 bit `ID` (default -1), `TITLE` and `DESCRIPTION` literals in ENG/FRA/ITA/DEU/ESP
order, and 64 signed 16 bit variator slots. The 35 case exact names and defaults are
returned by `ScenarioVariators`. `DefaultScenarioVariators` initializes all
slots. Unnamed slots must remain zero. Duplicate IDs, including repeated -1, are
rejected. An empty document and one default entry are allowed. Signed storage
ranges do not establish safe gameplay ranges.

`MAP` is `NONE` or a name of up to 20 ASCII letters, digits and underscores
that starts with a letter, preserving case. Retail packs use names this long,
such as `Mountains_of_Madness`. `NONE` produces no named map handoff, and no
other casing of it is a name. A name derives `<MAP>.map`, `Map<MAP>_Heights.dds`,
`Map<MAP>_MountainHill_Blends.dds`, and `Map<MAP>_Lightmap.dds`. Nonempty literals
use printable ASCII `0x20` through `0x7E`, excluding `&`, `<`, `>`, leading
or trailing spaces, and repeated spaces. Empty strings omit their locale
children. An entirely empty literal group is omitted.

Encoding preserves entry order and deterministically emits root `S`, explicit
`MAP`, `bMultiplayer`, and `ID`, then literal groups in the order above and
nondefault named variators in slot order. Output uses LF newlines and canonical
signed decimals. Multiplayer is `0` or `1`.

`ParseScenarioDocument` is a strict subset reader, not a general retail XML
reader. It accepts an arbitrary bare ASCII XML root with direct `EntryInfo`
children and supplies defaults for omitted fields. The first scalar, literal
group, locale child, and `specs` child is retained. Later duplicates must still
validate. Repeated `VARIATOR` elements apply in order. Each requires a `specs`
child with `text` and `level` attributes. Unknown fields, locales, attributes,
and variator names are rejected. `EntryType`, `EntryTag`, and sibling
`MAPNUMBER`, `STARTLOCME`, and `STARTLOC0` through `STARTLOC4` are excluded.
`MAPNUMBER`, `STARTLOCME`, and `STARTLOC0` through `STARTLOC4` remain valid
variator names. Empty present scalars and out of range integers are rejected, as
are plus signs, leading zeros, negative zero, and trailing text in decimals.
Entities, declarations, comments, DTD, CDATA, namespaces, mixed content, and
non-ASCII XML are rejected.

Tool limits are 1 MiB XML, 4096 entries, and 4096 bytes per locale literal. The
reader also limits depth to four, elements to 65,536, and attributes per element
to two. These are independent of game limits.

The
[scenario schema evidence](https://github.com/ReRevvedRecomp/rerevved-research/blob/99d0b9f52ed5fd83759c617ca59a7fee7ee99e10/manifests/scenario-schema-boundary.json)
(RVA-F-0075, `record`, `variators`, `localization`, and `mapName`) supports
this closed representation. This writer produces intermediate offline artifacts
and establishes no runtime acceptance or playability.

## GFX

The core parser accepts an explicit range of bytes containing an uncompressed
`GFX` movie. It requires the 32 bit declared file length to match the supplied
range exactly. The parser preserves the file version, signed frame rectangle
coordinates in twips, raw 8.8 frame rate, and frame count. The application shows
both the encoded rectangle and its derived pixel dimensions.

The first tag must be Scaleform ExporterInfo tag 1000 with an exporter version
whose major byte is 2. The parser preserves the raw exporter version, flags,
bitmap format, prefix bytes, and SWF name bytes. It then walks standard short
and long SWF tag records, checks every payload against the declared file
boundary, and skips tag codes it does not inspect. A zero length End tag must
finish exactly at the file boundary.

Scaleform DefineExternalImage tag 1001 records preserve the character ID, raw
bitmap format, target dimensions, export name bytes, and filename bytes. The
records remain in source order, including duplicates. Length prefixed names
remain byte strings because the available layout evidence does not establish a
text encoding or runtime path resolution rule. Presentation escapes bytes that
cannot be shown safely.

`CFX` compression, other signatures, non-v2 exporter records, truncated fields,
inconsistent lengths, malformed tag streams, and data after the End tag report
clean failures. Decompression, execution, rendering, export, and writing are
outside the GFX document contract. Inspection behavior is documented in the
[User guide](user-guide.md#gfx).

The public format references are:

- [Adobe SWF file format specification](https://open-flash.github.io/mirrors/swf-spec-19.pdf)
  for the movie header, bit packed rectangle, frame fields, and tag framing.
- [GFxExport documentation](https://help.autodesk.com/cloudhelp/ENU/Scaleform-Help/scaleform_help/gfxexport_reference/usage.html)
  for external image export behavior.

The proprietary tag numbers, field layouts, and exporter major version
requirement come from these pinned Scaleform GFx v2 sources:

- [ExporterInfo](https://github.com/sigmaco/scaleform-gfx-v2/blob/ac3bd279ad368be80133c858ae8b34355c86839d/Src/GFxPlayer/GFxLoaderImpl.cpp)
- [Tag identifiers](https://github.com/sigmaco/scaleform-gfx-v2/blob/ac3bd279ad368be80133c858ae8b34355c86839d/Src/GFxPlayer/GFxTags.h)
- [DefineExternalImage](https://github.com/sigmaco/scaleform-gfx-v2/blob/ac3bd279ad368be80133c858ae8b34355c86839d/Src/GFxPlayer/GFxTagLoaders.cpp)

Only those narrow format facts were used. No Scaleform source code, dependency,
or asset was copied into ReRevved Tools.

## MP3

The core passes an explicit byte range to
[dr_mp3 0.7.3](https://github.com/mackron/dr_libs/tree/5690d4671d7ad07ae6021756d7222eb159745f06)
and returns the decoded sample rate, channel count, and a waveform window. The
core first validates that the complete audio region is a sequence of
structurally valid MP3 frames. It then decodes PCM only for at most the first
ten seconds, retaining 100 signed peak points per second. This bounds PCM
decoding and retained waveform data while leaving the source bytes unchanged.

The document API produces the waveform without an audio device or GPU resource.
Invalid, truncated, or unsupported streams report a clean decode failure.
Playback, transcoding, export, and writing are outside the MP3 contract.
Presentation is documented in the [User guide](user-guide.md#mp3). Tests use
only an embedded stream generated from a synthetic sine source. No retail audio,
capture, or decoder output is included.

The decoder is fetched at the exact pinned revision above under its
[public domain or MIT-0 terms](../licenses/dr_libs-LICENSE.txt). ReRevved Tools
uses the dependency through its public API and does not copy codec
implementation into the document layer.

## NIF

### Container

The core accepts an explicit byte range containing the supported Gamebryo NIF
variant. It requires matching textual and binary version 20.3.0.9, big-endian
type 0, and user version 0. The binary version, user version, and block count
are stored little-endian. Subsequent standard numeric header and footer fields
follow the declared big-endian byte order.

The parser preserves exact block type and string bytes, block type indices and
sizes, group values, and footer root references. It derives each block offset
from the validated header boundary and preceding block sizes. Every count,
length prefixed byte string, type index, block range, and root reference is
checked against the supplied range, and the footer must end exactly at the file
boundary. Unsafe bytes are escaped only for application display.

The standard field order and mixed-endian types follow these sources from the
pinned NifTools revision:

- [Header schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1963-L1982)
- [Footer schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1732-L1736)
- [20.3.0.9 user-version profile](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L220)
- [Endian values](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1228-L1231)

This support is limited to the documented Gamebryo 20.3.0.9 variant. Other title
NIF variants are outside the documented contract.

### Scene objects

For exact `NiNode` and `NiTriShape` block types, the core also reads the
standard 20.3.0.9 `NiObjectNET` and `NiAVObject` fields: string table name
index, extra data and controller references, flags, translation, rotation,
scale, property references, and collision object reference. Nodes preserve
ordered child and effect references. Triangle shapes preserve their geometry
data and skin instance references and the complete standard material name,
material extra data, active material, and update fields. Reference and string
indices must be null or remain inside the corresponding table, array counts must
fit inside the declared block, and each selected block layout must consume its
declared size exactly. Float values remain observable without geometry validity
rules.

### Material property

For exact `NiMaterialProperty` blocks, the core first validates the inherited
`NiObjectNET` name, extra data references, and controller reference. It then
retains the unconditional 56 byte derived payload as ambient, diffuse, specular,
and emissive colors of three ordered f32 components each, followed by one
glossiness f32 and one alpha f32. Inventories preserve source block index and
block order. The selected layout has no obsolete Flags, Emissive Mult, presence
value, or version branch, and must consume its declared block exactly. The
parser preserves each decoded f32 bit pattern without arithmetic, clamping,
normalization, replacement, color conversion, finite value policy, or range
policy. Research manifest `RVA-F-0129` documents this title specific retention
contract. It does not establish color space, lighting, blending, shading,
texture interaction, or visual equivalence.

The standard type and profile conditions are corroborated by:

- [NiMaterialProperty schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3978-L3988)
- [Color3 definition](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1583-L1588)

### Texturing property and source texture

For exact `NiTexturingProperty` blocks, the core validates the inherited
`NiObjectNET` payload before retaining the raw u16 Flags and requiring the
supported Texture Count of nine. The nine standard slots remain in the fixed
Base, Dark, Detail, Gloss, Glow, Bump, Normal, Parallax, and Decal 0 order.
Every raw presence byte is retained. A descriptor body follows only when that
byte equals one. Each retained descriptor contains its validated null or in
range Source block reference, raw u16 Flags, raw Has Texture Transform byte, and
the optional transform selected only when that byte equals one. A transform
retains two translation f32 values, two scale f32 values, rotation f32, raw u32
Transform Method, and two center f32 values in serialized order. Present Bump
and Parallax slots additionally retain their unconditional six f32 and one f32
tails. The raw shader count controls an ordered shader record sequence. Each
record retains its raw Has Map byte and includes a descriptor plus raw u32 Map
ID only when that byte equals one.

For exact `NiSourceTexture` blocks, the same inherited validation precedes one
packed 24 byte derived payload: raw Use External byte, validated File Name
string index, validated Pixel Data block reference, raw Pixel Layout, Use
Mipmaps, and Alpha Format u32 values, then raw Is Static, Direct Render, and
Persist Render Data bytes. Both source carriers occupy those positions for
either Use External value. A retained source is classified as the supported
external relationship only when Use External equals one, File Name is valid and
nonnull, and Pixel Data is the standard null reference. Other structurally valid
combinations remain retained but unsupported. A nonnull Pixel Data target stays
opaque.

Both inventories preserve source block order, raw bytes, component order, and
f32 bit patterns without the title's Flags mask, regenerated presence values,
discarded Map ID, normalization, clamping, enum policy, or finite value policy.
Counts must fit the remaining declared block before allocation, every reference
and string index must be null or in range, and each selected block must be
consumed exactly.

Research manifests `RVA-F-0130` and `RVA-F-0131` document these title specific
retention contracts. They do not establish external path lookup, embedded pixel
decoding, DDS encoding, UV behavior, sampling, filtering, wrapping, color space,
shader or material behavior, rendering, editing, conversion, export, or writing.

These inherited layouts follow the pinned NifTools revision:

- [NiFixedString definition](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L352-L354)
- [NiObjectNET schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3359-L3367)
- [NiAVObject schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3440-L3494)
- [NiNode schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L4384-L4389)
- [MaterialData and NiGeometry schemas](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3840-L3869)
- [NiTriBasedGeom schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3872-L3874)
- [NiTriShape schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L5278-L5280)

### Geometry data

For exact `NiTriShapeData` blocks, the core preserves the existing scalar
geometry inventory: group ID, vertex count, raw keep, compression, data,
consistency, and presence flags, bounding sphere, additional data reference,
triangle and triangle point counts, and match group count. It also retains
ordered three float vertex positions, ordered three float normal vectors,
ordered three u16 triangle selectors, and every nested raw u16 normal sharing
group. Absent conditional arrays produce empty containers.

The low six data flag bits derive the UV set count, while bit `0x1000` and the
raw normals flag determine whether tangent and bitangent arrays are present.
Those two arrays, vertex colors, and UV coordinates remain bounds checked skips
outside the retained API. One byte presence fields retain their raw values and
use nonzero truthiness. Every retained or skipped array and nested group must
fit inside the declared block before allocation or reading, and the selected
layout must consume the block exactly.

The parser does not impose rules on group IDs, float values, bounds, flag
values, triangle point arithmetic, topology, selectors, winding, or UV ranges.
In particular, triangle and normal sharing selectors retain their source order
and raw values without a vertex count range check. Safe selector use remains a
later model renderability boundary. ReRevved Tools does not generate, normalize,
repair, deduplicate, reorder, or reinterpret the retained geometry.

The inherited layout, flag widths, fixed element widths, and conditional arrays
follow these sources from the pinned NifTools revision:

- [NiGeometryData and NiTriBasedGeomData schemas](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3876-L3925)
- [NiTriShapeData schema](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L5282-L5289)
- [Data-flag layout](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1629-L1633)
- [One-byte boolean rule](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L296-L298)
- [Divinity-II user-version condition](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L30-L32)
- [Extra geometry fields](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L3897-L3898)

The accepted user version is zero, so the extra geometry fields do not apply.

The pinned schema describes
[MatchGroup values as vertex indices](https://github.com/niftools/nifxml/blob/970a6238218a106daaeb89a61bcda0eeaf9d08c4/nif.xml#L1745-L1749),
but title consumer evidence
([RVA-F-0122](https://github.com/ReRevvedRecomp/rerevved-research/blob/76ba2694527a5df65cc7b8065d8af9c99b6d4464/manifests/nif-trishapedata.json))
establishes that each nested list selects normal records that receive a shared
normalized contribution. It does not establish that group members finish with
equal normals. ReRevved Tools retains these ordered normal sharing groups
without applying a vertex count range rule. Model assembly does not consume or
range check their selectors. The parser still imposes no float, bounding sphere,
topology, winding, duplicate selector, color, normal, or UV validity rules.

### Model assembly and presentation

Block payloads not covered above are skipped without interpreting animation,
skinning, or unsupported scene semantics. Model assembly walks validated footer
roots and ordered, nested `NiNode` children. Exact `NiTriShape` blocks become
mesh descriptors only when their data reference resolves to parsed
`NiTriShapeData`, positions and triangles are present and nonempty, every
triangle selector addresses a retained position, and any present normal array
has the position count. Null references and valid unsupported child types are
skipped. Active path node cycles, wrong type data references, inconsistent
retained geometry, out of range triangle selectors, and scenes with no supported
meshes are explicit assembly errors. They do not make structural parsing reject
the document.

Each assembled mesh records its footer root index, ordered node path, parsed
shape and data indices, and directly referenced `NiMaterialProperty` block
indices in source order. It also records one double precision world transform
composed from the shape local followed by its node path from immediate parent to
root. The retained f32 translation, column major 3 by 3 rotation, and uniform
scale remain unchanged in `NifDocument`. Composition follows
`s_world = s_parent * s_local`, `R_world = R_parent * R_local`, and
`t_world = t_parent + s_parent * (R_parent * t_local)`. Applying a transform is
`translation + scale * (rotation * position)`. Research manifest `RVA-F-0125`
documents this title specific contract. The descriptor contains no geometry
arrays, transformed vertex copies, or GPU state.

Direct and explicitly opened archive NIFs use the same wireframe and Inspector
behavior. The application draws transformed positions as wireframe edges and
presents retained material, texturing, and source inventories as read only text.
Presentation does not alter the format contract, copy geometry arrays, transform
normals, evaluate materials, resolve source names, load textures, decode pixel
data, or create GPU model resources. Current controls, deterministic fitting,
numeric formatting, byte escaping, and empty state behavior are documented in
the [User guide](user-guide.md#direct-and-embedded-nif-wireframes).

ReRevved Tools makes no winding, front face, handedness, up axis, or coordinate
space claim and does not convert, export, or write NIF content. Tests construct
wholly synthetic containers, including one complete material positive untextured
model. No retail assets or captures are included.
