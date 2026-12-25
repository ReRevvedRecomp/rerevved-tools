# Build and review a custom civilization with an animated leader

Use this guide when you own the source model, motion, audio or packaging.
The [creator guide](../custom-civilizations.md) owns the package commands,
image sizes, TOML examples and installation steps. The
[figure format](../file-formats.md#leader-figure-writing) owns exporter
limits. A creator can ship a still portrait without building a rig.

For a new leader, follow the stages below. For an existing leader, reproduce
the failure from the delivered archive before rebuilding anything.

| Starting point | First useful result |
|---|---|
| New civilization | [A working static package](#start-with-a-playable-definition) with a verified capital and selection art |
| New model | [A complete figure](#build-the-whole-visible-figure) that holds up from the side and below |
| Bent arm or bad shoulder | [The same reach](#solve-the-sleeve-from-shoulder-to-cuff) in a plain material on both versions |
| Stretched fabric or dark line | [A material comparison](#separate-surface-shape-from-fabric) on the same posed mesh |
| Twitch or misplaced gesture | [A transition trace](#build-the-motion-set) including the outgoing and incoming samples |
| Missing or late speech | [One traced cue](#time-the-voice-and-music) from the manifest through audible playback |
| Works only on the author's machine | [An inventory](#inspect-the-written-archive) and [clean install](#test-the-installed-package) |

## Start with a playable definition

1. Record the target title version, Tools revision, package id and intended
   distribution. Check `rerevved:docs/modding-api.md` at the revision
   you will test. A newer guide can describe support absent
   from an older executable.
2. [Create the folder](../custom-civilizations.md#make-a-first-package).
   Keep the id stable when changing display names. List the capital first.
   Keep a table mapping each promise on the selection screen to the rule,
   the earliest turn on which it can apply and a control that should be
   unaffected. Separate a unit rename from a change to its statistics.
3. Use simple original art at the final dimensions. Make the icon asymmetric
   enough to recognize a mirror or stale image. Give the two portrait sizes
   distinct crops. Validate, preview and try selection before spending time
   on a complete performance.
4. If the package includes [gameplay rules](#give-a-description-a-gameplay-effect),
   check one rule in a fresh game. For a promised Market, inspect the first
   city's buildings before construction. Found a second city and compare
   with a control civilization. For a terrain bonus compare like tiles in
   the same era with matching improvements and government. For a discount,
   compare the displayed cost and the actual production required. For a
   grant at an era boundary, inspect the turn on either side and reload.
5. Preserve that passing package. Add the figure, sound and optional
   features in separate steps so the first failure has a small search area.

### Give a description a gameplay effect

The starter package supplies content. For a gameplay bonus, keep the
`[content]` table and add a top-level `[payload]` table to `mod.toml`.
Check "Civilization bonus rules" in `rerevved:docs/modding-api.md`. For the
`northmen` example, a capital Market can be tested with a single rule.

```toml
[payload]
kind = "lua"
entry = "rules.lua"
api = "rerevved.rules"
api_version = 1
requires = ["civilization_starting_building"]
```

Put `rules.lua` beside `mod.toml`. Match both `provider_id` and
`civilization` to the package id. Use the building key accepted by the
target title.

```lua
return {
    provider_id = "northmen",
    rules = {
        {
            id = "starting-market",
            kind = "civilization_starting_building",
            civilization = "northmen",
            building = "market",
        },
    },
}
```

Declare every rule kind the script returns in `requires`. Compare
`mod.toml` and `rules.lua` in the [Canada example](#a-worked-example-from-canada)
for terrain yield, building cost, unit strength and technology rules.
Check the load log for the provider. Package validation alone cannot show
whether the script ran. If no rules are intended, omit the payload and
verify the art, names and capital without promising a gameplay change.

### Keep a recoverable source

Keep original or licensed source files, attribution and permission records
outside the distributable folder. For a historical subject, select an age
and a consistent set of views. Use references to judge proportion, timing
and readability. Create original geometry, maps, animation and sound.

Give the figure, motion set, voice bank and package separate revision ids.
Record the actual inputs for each export. A later figure may intentionally
use an earlier performance. Never pick the newest file by modification time.

- Save the bind pose, rig hierarchy, inverse binds, action ranges, frame
  offsets, constraints, helper tracks, map paths and exporter settings.
  Hash the source and every external map. Reopen the copy with the parent
  unavailable and check which images the material nodes resolve.
- Preserve hand edits before rerunning a generator. Compare the regenerated
  parent against the approved parent first. A difference here can invalidate
  every later comparison.
- Record what must stay fixed. A sleeve edit might allow new positions,
  weights and normals while protecting the finger paths, cuff contact,
  head, camera, speech and all animation tracks. Compare unchanged member
  digests where possible. Compare decoded values when packing changes order.
- Keep a local record of the failing view, the proposed cause, a test that
  could disprove it and the smallest accepted change. Keep work logs, large
  renders, extracted data and personal paths out of the public repository.

## Build the whole visible figure

Use [Workshop](../user-guide.md#workshop-page) to inspect available
references from your own installation. Pause, rotate and scrub. Compare
at game size and then at close range. A bearded reference can help with
sleeve motion while hiding the jaw. Use a clean jaw and a similar collar
for the neck study. Match camera elevation, lens, scale and head turn.

Block the entire visible bust before detailing it. Include the underside
of the jaw, ears, nape, back of the coat, shirt behind the lapels, inside
of each sleeve and enough torso to cover the lowest crop. Turn the bust
through both profiles and the rear. Raise both arms and tilt the head.
A convincing front still can conceal an open back or an empty mouth.

### Face, jaw and throat

1. Establish a relaxed expression. Check the nose in profile, cheek volume,
   lower lip, chin projection and hair mass at portrait size. A smile baked
   into rest adds to every smile key. Judge the strongest smile and the
   first frame of an angry idle before changing the neutral face.
2. Test jaw opening without speech. Place the hinge near the jaw joint.
   Keep upper teeth with the skull and lower teeth with the jaw. Provide
   an interior behind the lips. Check closed contact, small openings,
   rounded vowels and the largest opening from front and below. Look for
   teeth visible through a closed lip or an empty bright slit.
3. Rotate the jaw and then nod the head with the jaw fixed. If the throat
   pulls the collar in the first test, inspect jaw influence below the chin.
   If the second exposes the background, inspect the depth of the shirt and
   collar. Make a continuous transition under the jaw. Remove overlapping
   skin sheets before smoothing normals. Preserve the chin's rounded profile.
4. Isolate gaze, upper lids, lower lids, brows and cheeks. Inspect a blink
   at approach, closure and reopening. Look for exposed eye corners and
   brows that repeat the same accent throughout a silent hold.
5. Inspect the temples, sideburns, ears and nape against two contrasting
   backgrounds. Rotate past each tangent point. A tip visible in several
   views deserves a topology and weight check. A fringe visible only with
   colour suggests texture padding or transparency.

### Coat, collar and tie

Build the collar as a band with a return inside the shirt. Follow the
neck without parenting cloth to speech controls. Give the shirt enough
depth to cover the space behind the knot, including in profile. Check the
rim above the tie, both collar tips and the inside facing of each lapel.

On a bow, separate motion of the upper spine from motion of the shoulders.
Track the knot, first waistcoat button and two lapel notches in chest space.
If a button slides toward a lifted wrist, inspect arm weights on the chest.
If the whole torso rotates together in world space, preserve that acting.
Check the far shoulder during recoil and the underside of the raised arm
during farewell. A patch that seals the front can protrude in profile.

### Solve the sleeve from shoulder to cuff

Use the [Blender rig check](../leader-rig.md) on a copy. Mark closed
sections at the cap, upper arm, above and below the hinge, forearm and cuff.
Use groups with names distinct from bones. Regenerate ordered indices after
a topology edit. Supply the bone list read back from the written skeleton
with `--export-bones`. A report can exist even when the command fails.

**Fix the controls first.** Record shoulder, elbow and wrist joint centres
in one coordinate space. Measure the upper and lower lengths and the ratio
`upper / (upper + lower)`. Match the bend angle when comparing two rigs.
A nominal idle may already have a bent arm. Compare two different tests.

- Play each figure's own performance to judge acting and timing.
- Hold the target wrist position, palm orientation and elbow plane fixed
  across your working copies to judge skinning. With different proportions,
  match the reach relative to arm length. Applying identical joint angles
  alone can move the hand away from the tie.

Check the pole direction through near extension. If it flips, repair the
solve before editing cloth. Scrub the path between keys. Inspect both arms,
including the hand that only supports a gesture.

**Shape the cloth under load.** Use continuous sections with room for the
outside to lengthen and the inside to compress. Tune the inner and outer
parts of a loop separately. Compare area, width, depth, centre and surface
profile. Area can stay constant while a circle becomes a flattened oval.
A folded loop can also cancel part of its measured area.

| Symptom | Isolate | Repair and protect |
|---|---|---|
| Dip between shoulder and elbow during a tie adjustment | Draw a chord between the same two sleeve landmarks. Compare the largest inward distance divided by chord length in front and profile. | Adjust the cap and upper transition together. Protect fingertip contact, the relaxed slope and the opposite arm. |
| Upper sleeve bulges in Push | Compare the approach, full extension and withdrawal. Check whether the hinge sits above the elbow joint. | Move the weight transition along the upper arm. Preserve the bend needed on return. Avoid inflating the whole resting sleeve. |
| Inner elbow forms a triangular notch in Map Hold | Inspect the compressed sector from inside and below, with normals and textures disabled. | Give the inside enough clearance. Spread the bend over neighbouring sections. Keep the outside elbow round. |
| Point below the elbow in Delight | Follow the suspect vertex and its neighbours through the adjacent poses. | Check duplicate seam vertices, weights and winding before smoothing. Confirm that the same point stays inside the intended outline at rest. |
| Wrist triangle or floating cuff | Rotate the palm and view from inside the sleeve with backface culling. | Turn the cuff inward, check its inner rim and spread roll along the forearm. Preserve the wrist centre and finger motion. |
| Narrow, jagged armpit in Victory | Compare sleeve and coat separately, then together. Look for an extra sheet bridging the opening. | Restore the inner sleeve line and check the coat facing. Keep coverage when the arm rises for Farewell. |

If a helper is necessary, let it follow the bend or elevation smoothly.
For a rigid correction about centre `c`, changing rotation `A` to `B`
requires adding `(A - B)c` to translation in the same space. Verify that
the centre stays put. Convert back to the parent's space before baking.
Keep the correction inactive in protected poses. Check normalized weights
after export and verify that the helper actually moves the evaluated mesh.

### Separate surface shape from fabric

Render the same pose under fixed light in four passes. Use silhouette,
plain diffuse, base colour and then the final material. Stop at the first
pass that shows the defect.

1. A broken silhouette points to position, pose, visibility or topology.
   Inspect both sides of the boundary. A single screenshot cannot tell
   whether one vertex or a whole section is responsible.
2. A ridge in plain shading calls for face orientation, split normal and
   duplicate surface checks. Compare smooth and flat shading.
3. Replace the base colour temporarily with a numbered checker. Compare
   squares over the shoulder, underarm, inner elbow, collar, lapel and
   chin at rest and at maximum deformation. Look for flipped numbers,
   abrupt changes of scale, stretched diagonals and joins where the
   cloth grain changes direction. Check the underside and rear too.
4. If only the finished material fails, inspect the normal map, tangent
   directions, atlas padding and smaller mip levels. Verify that every
   material reads its intended maps after reopening and after export.

For a tailored coat, unwrap the sleeve along its length. Keep fabric scale
consistent with the torso and put the seam where the sleeve meets the coat.
Follow the cap around the shoulder. A heavy vertical line painted on the
chest will slide away from the moving seam. Compare the seam in idle and
Map Hold with the same lighting. Preserve the lapel edge and a subtle
change of cloth direction. Recheck in the small crop before darkening it.

### Distinguish holes, overlaps and shading

Freeze a suspect pose and change the background. If a spot follows the
background, trace a camera ray through the pixel against the evaluated
triangles. A miss confirms an opening along that ray. A hit on a hidden
or back-facing triangle calls for a visibility check. With a hit on visible
cloth, disable textures and inspect the material. Compare a neighbouring
frame to distinguish a persistent defect from edge sampling.

Check for nonadjacent triangle intersections separately. Review connected
components, loose points, zero-area faces, unexpected boundary loops,
inverted triangles and coincident vertices that separate under animation.
Inspect hair, ears, mouth corners, fingernails, buttons and the coat hem.
Label intentional contact by region and pose. Excluding the entire hand or
sleeve can hide a new collision. A clean intersection report cannot find
missing coverage. A positive clearance can still look like hovering.

## Build the motion set

Start with an idle, a contact gesture and a question with a hold and return.
Use the [figure example](../custom-civilizations.md#build-an-animated-leader)
to prove these survive export. Record the clip name, event code, layer,
first pose, accent, hand target, final pose and allowed next events. Decide
whether each clip speaks, waits, loops, reacts or moves the camera.

### A worked example from Canada

This inventory comes from the Canada package at `cf74aef` in
`rerevved-mods:civilizations/canada/`. Use the files from that revision
when reproducing the counts.
Read `can_macdonald.xml` with `leaders` and compare the `ec` values with
`[voice].entries` in `civilization.toml` and `can_macdonald.csv` in
`content/dlc.fpk`. Derive the expected events for your own target.

| Body events in the manifest | Voice entries | What to watch |
|---|---|---|
| 1 Greeting, 10 Yes, 20 No | 1, 10, 20 | Tie contact, agreement energy and refusal settling |
| 30 NeutralIdle, 40 HappyIdle, 50 MadIdle | None | Shoulder line, head travel, jaw rest and gaze |
| 100 PointMapRight, 110 PointMapRightIdle, 120 PointMapRightBack | 100, 120 | Reach, silent wait, return cue and cuff clearance |
| 500 PushLeader, 510 PushedByLeader, 600 Leave | 500, 510, 600 | Upper sleeve at reach, far shoulder in recoil, raised sleeve in farewell |
| 700 BigSmile, 710 BigSmileQues, 720 BigSmileQuesIdle | 700, 710 | Smile, cheek volume and elbow outline |
| 800 Condescend, 810 CondescendQues, 820 CondescendQuesIdle | 800, 810 | Chin, lifted palms and supporting arm |
| 900 Alarmed, 910 AlarmedQues, 920 AlarmedQuesIdle | 900, 910 | Eye closure, surprise and return to stillness |
| 1000 Threaten, 1010 ThreatenQues, 1020 ThreatenQuesIdle | 1000, 1010 | Fist formation and brow movement during the wait |
| 1100 Friendly, 1110 FriendlyQues, 1120 FriendlyQuesIdle | 1100, 1110 | Palm rotation and outer elbow contour |
| 1200 GibbonLose, 1220 GibbonVictory | 1200, 1220 | Final posture, raised hand and inner sleeve |

This gives 29 body clips, 20 spoken events and nine silent ones. Six
additional rows have `layer="camera"`. Check camera in, out, down and up
(2000 through 2030 in steps of ten) and postage camera down and up
(2100 and 2110). A correct count can hide a swapped file. Verify each
name, layer, code, file and intended action.

### Author the approach, contact and release

- **Greeting.** For a tie adjustment, lead with a glance or torso shift.
  Bring the supporting hand toward the fabric, let the other hand catch
  the knot, straighten it, release and lower both hands. Check thumb
  clearance and the distance from the lowest fingertips to the waistcoat
  throughout the return. A still of the contact hides the path to the knot.
- **Warning.** Scrub from an open palm to a fist. Curl the fingers through
  the knuckles, bring the thumb across the outside and carry the wrist
  with the forearm. Check the approach in profile and from the palm side.
  Let the brow and hand settle while the player reads the choices.
- **Push and recoil.** Mark approach, strongest bend, maximum reach and
  recovery by joint motion. Compare wrist trajectory and shoulder height.
  A single smooth frame can hide a pole flip on the way back.
  Turn the model far enough to see the opposite shoulder and collar.
- **Questions.** Review the question, two full hold cycles and the exit
  as one sequence. Wait on each response, including the advisors option.
  A twitch once per wrap suggests a loop join. A twitch only as focus
  changes calls for a transition or event restart check.

### Measure a loop

Read the exported time step and duration. Record where sample zero falls
in the editor and whether the last pose repeats the first. Keep that last
sample for comparison. Play a duplicated endpoint only once per cycle.
For example, 91 evenly spaced poses from 0 to 3 seconds at 30 Hz span
90 intervals. Use actual timestamps for irregular channels.

1. Track wrists, fingertips, head, pupils, brows and the lower lip in
   torso or head space as appropriate. Check the root separately.
2. Compare position and orientation across the wrap. For normalized
   quaternion samples use `2 * acos(min(1, abs(dot(q0, q1))))` in radians.
   Opposite quaternion signs can represent the same pose.
3. Compare the incoming and outgoing displacement per second at the join.
   Matching positions can hide a sudden reversal. Check the two samples
   on either side, including the first sample of the next event.
4. For restless idles compare total head travel per second, largest
   one-frame turn, gaze reversals and time spent looking away. Compare
   equivalent moods over equal playback time. Keep breathing and blinks
   independent of large glances. Avoid repeating a warning accent on
   every pass through the wait.
5. Repeat on the decoded clip. A clean authoring curve and a bad decoded
   pose point toward baking, parent transforms, track binding or sampling.
   A clean decoded loop and a bad in-game join warrant a capture of the
   actual event sequence.

## Time the voice and music

### Audition before recording a bank

Use original performances and music cleared for the package. Keep source
masters separate from game encodes. Start with Greeting, Agreement,
Refusal and Warning. Give each take the same emotional purpose and time
window. Listen blind at a matched level. Then compare raw levels and try
the same passage of music under each take.

For fictional speech, define a small set of recurring vowels, consonant
families and rhythms. Keep the speaker recognizable between events. Listen
for a repeated initial consonant, an accidental recognizable phrase,
an exaggerated accent or a chuckle that changes the meaning. Give an
enthusiastic agreement a quicker rise and firmer ending. Try a short pause
and falling pitch for a warning. Check both without picture before committing
to the full bank.

### Trace one event end to end

Use the [voice declaration](../custom-civilizations.md#match-the-voice-to-the-acting).
For Canada's greeting, the XML names `can_macdonald_Greeting.gr2`
and `ec="1"`. The marker CSV contains these two records.

```csv
SOUND_CMD,can_macdonald_Greeting,1,STOP_ALL_MARKERS,ENABLE_MARKERS
SOUND,can_macdonald_Greeting,6,AS3D_CAN92_VOX_1,
```

Column two matches the animation filename without its extension.
The sound marker value is 6. The event suffix is 1. The title resolves
`AS3D_CAN92_VOX_1` through `SND_CAN92_VOX_1` to `voice/can92vox1.mp3`.
Copying the marker number into the event suffix would request a different
sound. Measure a new marker against its own clip.

For each spoken event, record the marker, decoded leading silence, first
audible syllable, main accents, final audible sound, mouth opening and
closure, and earliest possible interruption. Work in seconds, then convert
to the destination time base. Confirm the marker origin with a known
cue. Account for encoder padding and any video start offset.

| Observed failure | First discriminating test |
|---|---|
| Mouth moves with no sound | Check the installed CSV and bank. A silent hold should lose the speech keys. |
| Every onset is equally late | Compare marker origin and playback offset against a capture with an identifiable transient. |
| One line starts late | Decode that MP3, measure its leading silence and compare its cue to neighbouring lines. |
| Sync drifts during a line | Compare exported duration and sample spacing with the audio clock. Moving the start alone cannot correct drift. |
| A response cuts off a line | Trigger the earliest allowed response. Check marker clearing and whether the phrase fits before the transition. |
| Sound repeats during a wait | Play two wraps with music muted. Check the hold's own markers and whether the question restarts. |

Animate the jaw for broad energy and the lips for closures, narrowing and
rounding. Inspect quiet gaps with the waveform visible. Avoid cycling
speech during breathing. After a timing edit check the outgoing transition
and every reuse of that clip.

### Measure the delivered mix

Compare voice with voice and first-contact music with first-contact music.
Keep later-contact tracks separate. With FFmpeg available, this read-only
example prints the loudness report for one file. Run it from the parent
of the Canada folder. FFmpeg is an optional external diagnostic.

```powershell
ffmpeg -hide_banner -nostats -i .\canada\voice\can92vox1.mp3 -af "ebur128=peak=true" -f null -
if ($LASTEXITCODE) { throw "Loudness analysis failed" }
```

Record integrated loudness in LUFS, true peak in dBTP, duration and silence
at both ends. Compare the median and spread for equivalent reactions.
Short sounds can fall below the loudness gate. Mark an unavailable reading
and listen to the clip. A quiet median can coexist with one warning near
the peak ceiling. Adjust outliers individually, re-encode and measure again.

Test dialogue alone, music alone and both together at unchanged game
settings. Listen to first contact and a repeat meeting, including the end
of Map Return. Check that the music clears the next line and returns to
the expected level after closing diplomacy. A mixed video cannot prove
which assets the game triggered.

## Inspect the written archive

Follow the [figure build](../custom-civilizations.md#build-an-animated-leader).
Export the bind skeleton and bake the evaluated actions on a working copy.
Check that the exporter retains the helper nodes and their animation.
Keep the mesh in bind pose when writing inverse binds. Check joint order,
parents, axis conversion, scale and material names. Convert unsupported
drivers and interpolation to sampled linear transforms. Compare a few
world poses after baking. A constraint visible only in the editor will
disappear when the exported clip plays.

The writer emits the figure archive. For dialogue, use a compatible FPK
version 6 writer to include the CSV beside the XML during final assembly.
Keep the declared MP3s outside the FPK in the package's `voice/` folder.
The `entries` and `leaders` commands inspect the result. They do not
insert the CSV. If the assembly step is unavailable, report the missing
step and retain the working figure and marker source separately.

### Reproduce the inventory

Use PowerShell with `$tool` from the creator guide. Set `$pkg` to the
assembled Canada folder containing `civilization.toml`. Substitute the
exact stem and clip names for another package. The commands read the
archive without extracting files.

```powershell
$pack = Join-Path $pkg 'content/dlc.fpk'
$raw = & $tool entries $pack
if ($LASTEXITCODE) { throw "Archive read failed" }
$files = ($raw | ConvertFrom-Json).entries
$raw = & $tool leaders $pack
if ($LASTEXITCODE) { throw "Manifest read failed" }
$xml = @(($raw | ConvertFrom-Json).manifests |
    Where-Object manifest -eq 'can_macdonald.xml')
if ($xml.Count -ne 1 -or $xml[0].PSObject.Properties['error']) { throw "Check the figure XML" }
$rows = @($xml[0].elements | Where-Object element -eq 'Animation')
$rows | Group-Object {
    if ($_.attributes.PSObject.Properties['layer'] -and $_.attributes.layer -eq 'camera') {
        'Camera'
    } else {
        'Body'
    }
}
$files | Group-Object name | Where-Object Count -gt 1
$xml[0].elements | Where-Object { $_.attributes.PSObject.Properties['file'] -and !$_.inArchive }
$files | Where-Object name -eq 'can_macdonald.csv'
```

Expect 43 archive entries for this example. Count the XML, model, five
textures, 35 animations and marker CSV. Inspect every absent reference.
A supplied external camera asset needs a verified source in the target.
Check duplicate names ignoring case because the reader reports the first
match. A manifest can have an error even if the command completes.

```powershell
$model = 'can_macdonald_model.gr2'
$clip = 'can_macdonald_Greeting.gr2'
& $tool skeleton $pack $model
if ($LASTEXITCODE) { throw "Skeleton read failed" }
& $tool mesh $pack $model --values
if ($LASTEXITCODE) { throw "Mesh read failed" }
& $tool clip $pack $clip --values
if ($LASTEXITCODE) { throw "Clip read failed" }
& $tool pose $pack $model $clip 1.5
if ($LASTEXITCODE) { throw "Pose read failed" }
```

- Compare the written hierarchy, weighted names and inverse binds with the
  source. Use a compatible inspector for any field the command omits.
  Count vertices after UV and normal splits. Check material ranges,
  texture references, indices and bounds. Inspect both sides of UV seams.
- Compare duration, time step and tracked bones. For the example greeting,
  `clip` reports 3 seconds and a step near 0.0333333 seconds. Inspect the
  start, 1.5 seconds, end and contact frames. `pose` uses the first skeleton,
  animation and track group. A request past the end returns the last pose.
- Compare world transforms by name, including fingers, twist helpers,
  jaw and eyelids. Check for missing tracks, unexpected static transforms
  and a bind offset that grows down a chain. A matching bone count can
  hide swapped parents or a helper with no influence.
- For a geometry-only revision compare all protected animation digests.
  If a digest changes, inspect the decoded channels and justify the change
  before accepting it. Keep a sorted inventory of the final archive and
  the files around it. Compare the unpacked release against that inventory.

## Review the exported performance

Render in a background process from a trusted copy. For a low impact
Blender pass use one CPU job, two threads and idle process priority.
Set the scene to Cycles CPU and check the device in the render log.
The Blender option `-t 2` controls render threads. It does not select
the device or lower process priority. Keep one job active at a time.
Record the renderer, resolution, camera, lighting, colour transform,
frame rate and evaluation method so a second person can repeat the view.

1. Start with matched frames from rest, contact, full bend, full reach and
   return. Label character side and screen side. Compare the full figure,
   the actual game crop, both profiles and an underside view of each cuff.
   Keep the camera fixed across versions. Avoid auto-fitting each frame.
2. Review at normal speed before slowing down. Use half speed for a gesture
   and frame stepping for a suspected defect. Include the previous and
   next frame. Mark any freeze frames in the review copy. Keep the timing
   reference unedited.
3. Evaluate all stored poses for changed surfaces. Sample between keys near
   fast turns, contact, release and joint extrema. Check both arms against
   the torso, fingers against the opposite sleeve and hands against each
   other, the face and the tie. Record the smallest clearance and the frame
   and regions involved. Discrete checks leave unsampled intervals.
4. After a shared mesh, weight or rig change, play the full event set.
   For Canada, review Push at the bend, full reach and withdrawal, then
   recheck Neutral Idle, Refusal, Victory, Map Hold and the tie adjustment.
   These controls expose fixes that trade a straight sleeve for a new
   elbow fold or displace a previously correct hand.
5. Decode the delivered comparison file. Check timestamps, panel order,
   first and last frames, clip boundaries and audio. Step through each
   chapter and compare both panels against their source frames. A repeated
   panel can make two different models look identical. Use one sound
   track for matched motion and sequential takes for voice comparisons.

## Finish the portraits

Render both stills again from the accepted model and its active maps.
Use the [image sizes and conversion steps](../custom-civilizations.md#add-original-images).
Inspect the alpha bounds as well as the canvas. A mathematically centred
canvas can leave the face far to one side.

- In the small image, keep the eyes readable with the surrounding leaders
  at native display size. Compare head turn, head height and shoulder width.
  Carry the coat to the lower corners. Leave space for badges and overlays.
- In the large image, compare the eye line, hair outline, tie, jaw and
  bottom edge against the first animated frame. Overlay at half opacity
  and toggle between the two. Check the transition with the actual mask.
- If only one screen is offset, compare its placement and crop before
  changing the DDS. Check the lobby beside the trigger prompts in both
  four-row and expanded layouts. An adjustment to shared pixels can break
  selection while concealing a lobby placement bug.

## Test the installed package

Use a fresh profile with only the intended package and its declared
dependencies. Follow the [installation steps](../custom-civilizations.md#try-the-finished-package).
Keep a separate test installation for instrumentation. Never distribute
a diagnostic reel that plays all reactions during civilization selection.

For repeatable diplomacy in a title supporting `custom_civilization_ai`,
record the current value and set it to `2` in the test configuration.
Enable only the target civilization package, choose a different civilization
for the human and start a new single-player game without a scenario. Leave
at least one AI slot available. The default value `1` enters the usual draw,
so the leader may be absent. Restore the prior value after the test.
See "Civilization bonus rules" and the adjacent civilization sections in
`rerevved:docs/modding-api.md` for the target build.

| Test | Procedure and evidence |
|---|---|
| Cold start | Confirm package id, version, enabled order, loaded figure and sound files. Check for a missing manifest, fallback leader or duplicate name. |
| Selection | Scroll from a stock neighbour through the custom entry to Random and back. Check both flags, team colour, names, small portrait, first animated frame and normal idle. Random keeps its question mark. |
| Return from play | Start a match, exit to the menu without restarting and begin a new game. Repeat the selection checks. A restart alone can hide stale resources. |
| Rules | Inspect the capital, era changes, unit and army names, costs and yields. Save and load. Check a different civilization for accidental changes. |
| Diplomacy | Play against the civilization. Check first and repeat contact, acceptance, refusal, a question held over two wraps, map return, warning and farewell. Record actual triggers and missing paths. |
| Multiplayer | Use two isolated profiles with matching builds and packages. Compare local and remote choices, Ready, entry into the game, first city and next turn. Trade host roles. Check both lobby layouts when supported. |
| Win portrait | Follow the [Canada achievement example](../custom-civilizations.md#canada-win-achievement). Verify the award and artwork on a local human victory. The Victory animation alone cannot demonstrate an unlock. |

For a missing flag, check the icon separately from the team colour.
For a wrong Random portrait, compare adjacent entries and the fallback
after a second game. For a silent leader, test the installed archive
without loose development files. If the log says a sound loaded, still
verify that the intended event played it exactly once.

## Hand off a reproducible review

Keep a short record outside the package. For each failure capture one
repeatable case and the smallest change that resolves it. For example,
a corrected elbow should retain the original hand path, pass the same
side view and leave the idle silhouette intact.

```text
Target title and Tools revisions, package id and version
Parent and candidate source hashes, maps, rig and motion set
Protected assets and permitted changes
Event, layer, time, camera, character side and reproduction steps
Observed defect, cause tested and correction
Commands, exit status and read-back differences
Full event coverage, skipped frames and untested routes
Offline comparison, installed game observations and outstanding risks
Accepted package inventory, rollback location and next check
```

Keep validation, decoded playback, visual review and live acceptance
separate. Report an untested route as untested. Before distribution,
verify the packaged files again, remove diagnostic content from the
release list and confirm that attribution covers every shipped asset.
