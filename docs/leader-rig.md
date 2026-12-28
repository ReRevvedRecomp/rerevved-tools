# Check an animated sleeve in Blender

Use [the rig check](../scripts/leader_rig_check.py) from a source checkout
with your own trusted Blender file. It measures how a sleeve changes shape as
the arm moves. It can also catch a bone list that leaves out a weighted helper.
The script runs inside Blender and needs no game data. The desktop app and
`rerevved-asset-cli` do not run it.

## Prepare the comparison

1. Keep a copy of your model and its external maps. Save the action you want
   to test as the active animation. Open the file in Object Mode with the mesh
   and rig available in the current view layer. Use one enabled Armature
   modifier, vertex groups and no bone envelopes. Set the armature to Pose
   Position. The command below disables automatic script execution. Bake
   corrections that rely on Python drivers to keyframes in the working copy
   and check a known pose before interpreting the results.
2. Choose closed edge loops around the shoulder cap, upper arm, elbow,
   forearm and cuff. In Edit Mode assign each loop to its own vertex group
   with positive weights. Use a distinct name that matches no bone. The
   script follows the mesh edges and reports the ordered indices. Branches,
   chords and disconnected loops in one group fail this check. Alternatively,
   supply indices **in perimeter order**, listing the first vertex only once.
   Recheck the lists after any topology edit.
3. Record frames for rest, a partial bend, a tight bend, an outward reach
   and the release. Include the pose that looked wrong, both arms and
   intermediate samples on either side of fast changes. Use Blender frame
   numbers, including any action offset. For two different rigs match the
   bend and viewing direction before comparing silhouettes.
4. Create a UTF-8 JSON file. Replace the example names and indices with
   those in your scene. Each arm lists the bones whose **heads** are the
   shoulder, elbow and wrist, in that order. Use an empty object for
   `arms` if only the sections matter.

```json
{
  "mesh": "Jacket",
  "arms": {"right": ["upper_arm.R", "forearm.R", "hand.R"]},
  "sections": {"cap": "check_cap_R", "elbow": [16, 17, 18, 19]},
  "frames": [1, 12, 12.5, 13, 37, 55, 90]
}
```

## Run the check

Run from the repository root with Blender on your path. The example limits
Blender to two threads and renders no images.

```powershell
blender -b --factory-startup --disable-autoexec leader.blend -t 2 --python-exit-code 1 -P scripts/leader_rig_check.py -- sections.json report.json
```

To check a candidate export, append `--export-bones bones.json`. Supply the
bone names actually retained in the destination as a JSON array of unique
strings, for example `["upper_arm.R", "forearm.R", "hand.R"]`. Compare in the
same naming convention. A planned list only tests the plan.

For a model in an existing pack, substitute your pack path and exact model
entry name below. This example uses the Windows Debug build. When a file
contains several skeletons, identify the one bound to your mesh first.

```powershell
$raw = & .\out\build\win-amd64-debug\rerevved-asset-cli.exe skeleton .\my.fpk leader_model.gr2
if ($LASTEXITCODE) { throw "Skeleton read failed" }
$model = $raw | ConvertFrom-Json
if ($model.skeletons.Count -ne 1) { throw "Choose one skeleton explicitly" }
$names = @($model.skeletons[0].bones.name)
ConvertTo-Json -InputObject $names | Out-File -LiteralPath bones.json -NoClobber -Encoding utf8
```

The script restores the scene time, leaves the blend unsaved and writes a
new report. An existing destination or an invalid loop fails the command.
A missing weighted bone writes the report **and then fails**. Check the exit
status even when the file exists.

## Read the result

- `base_area` uses the mesh's undeformed vertex coordinates in object space.
  Active shape keys contribute to the evaluated samples. If they reshape the
  sleeve, also compare a posed frame with a neutral sample using the same keys.
- `samples[].area_ratio` divides the magnitude of the loop's oriented area
  vector by its base value. A rigid tilt preserves 1.0. A ratio of 0.6 means
  60 percent remains. Folds can cancel area, and a flattened oval can retain
  area by widening. Inspect the silhouette and shading before choosing a fix.
- `samples[].arms` reports the upper segment's share of total arm length and
  bend in degrees in armature space. A straight arm measures zero degrees.
  Compare like poses. A misplaced pivot can look like a weight problem.
- `weighted_bones` lists deform bones with positive matching vertex weights
  anywhere on the mesh. `missing_weighted_bones` is null without an export
  list. An empty list means all those names were present. Check unweighted
  parents, hierarchy, bind matrices, animation tracks, weight limits and
  playback separately.

If one section collapses during a reach, inspect its influences and twist
before adding geometry. If the inside elbow folds at only one angle, inspect
the neighboring loops at partial and full flexion. Compare a clay view with a
textured view to isolate normal, seam and texture faults. Check the cuff
from underneath and the back of the shoulder when the arm returns. Rerun the
same samples after each change. The report does not test surface collisions
or certify playback.

## Reproduce the synthetic check

Run the [optional Blender tests](../tests/leader_rig_check.py) from the
repository root. They create a tilted section in memory, halve its area,
exercise a missing helper and an invalid loop, and check frame restoration
and refusal to overwrite a report.

```powershell
blender -b --factory-startup --disable-autoexec -t 2 --python-exit-code 1 -P tests/leader_rig_check.py
```
