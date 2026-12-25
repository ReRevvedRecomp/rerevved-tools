"""Run with Blender in background factory mode, as shown in docs/leader-rig.md."""

from pathlib import Path
import json
import math
import runpy
import tempfile
import unittest

import bpy


script = Path(__file__).resolve().parents[1] / "scripts" / "leader_rig_check.py"
check = runpy.run_path(str(script))


class SleeveTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scene = bpy.context.scene
        bpy.ops.object.armature_add(enter_editmode=True)
        rig = bpy.context.object
        bones = rig.data.edit_bones
        bones[0].name = "shoulder"
        for index, name in enumerate(["elbow", "wrist"], start=1):
            bone = bones.new(name)
            bone.head = (0, 0, index)
            bone.tail = (0, 0, index + 1)
        bpy.ops.object.mode_set(mode="OBJECT")
        mesh = bpy.data.meshes.new("section")
        mesh.from_pydata([(0, 0, 0), (2, 0, 0), (0, 1, 0), (2, 1, 0)], [], [(0, 1, 3, 2)])
        obj = bpy.data.objects.new("sleeve", mesh)
        scene.collection.objects.link(obj)
        obj.modifiers.new("skin", "ARMATURE").object = rig
        obj.vertex_groups.new(name="elbow").add([0, 1, 2, 3], 1, "REPLACE")
        obj.vertex_groups.new(name="ring marker").add([2, 0, 3, 1], 1, "REPLACE")
        obj.vertex_groups.new(name="open marker").add([0, 1, 2], 1, "REPLACE")
        bone = rig.pose.bones["elbow"]
        bone.keyframe_insert("scale", frame=1)
        bone.scale.x = 0.5
        bone.keyframe_insert("scale", frame=3)
        bone.rotation_mode = "XYZ"
        bone.rotation_euler.x = math.pi / 3
        cls.obj = obj
        cls.rig = rig
        scene.frame_set(2, subframe=0.25)
        cls.config = {"mesh": obj.name, "frames": [1, 3], "sections": {"ring": [0, 1, 3, 2]},
                      "arms": {"right": ["shoulder", "elbow", "wrist"]}}

    def test_area_and_frame_restore(self):
        mesh = self.obj.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
        self.assertGreater(abs(mesh.vertices[2].co.z - mesh.vertices[1].co.z), 0.8)
        report = check["inspect"](self.config, ["elbow"])
        self.assertEqual(report["missing_weighted_bones"], [])
        self.assertEqual(report["base_area"]["ring"], 2)
        first, last = report["samples"]
        self.assertAlmostEqual(first["area_ratio"]["ring"], 1, places=5)
        self.assertAlmostEqual(last["area_ratio"]["ring"], 0.5, places=5)
        self.assertAlmostEqual(first["arms"]["right"]["upper_share"], 0.5)
        self.assertAlmostEqual(first["arms"]["right"]["bend_degrees"], 0)
        self.assertEqual(bpy.context.scene.frame_current_final, 2.25)

    def test_rest_position(self):
        self.rig.data.pose_position = "REST"
        try:
            with self.assertRaisesRegex(ValueError, "Pose Position"):
                check["inspect"](self.config, None)
        finally:
            self.rig.data.pose_position = "POSE"

    def test_open_or_unordered_section(self):
        bad = dict(self.config, sections={"ring": [0, 2, 1, 3]})
        with self.assertRaisesRegex(ValueError, "Missing edge"):
            check["inspect"](bad, None)

    def test_walk_section_group(self):
        marked = dict(self.config, sections={"ring": "ring marker"})
        report = check["inspect"](marked, None)
        self.assertEqual(report["sections"]["ring"], [0, 1, 3, 2])
        self.assertEqual(report["weighted_bones"], ["elbow"])
        self.assertIsNone(report["missing_weighted_bones"])
        marked["sections"]["ring"] = "open marker"
        with self.assertRaisesRegex(ValueError, "closed loop"):
            check["inspect"](marked, None)

    def test_missing_helper_and_existing_file(self):
        with tempfile.TemporaryDirectory() as folder:
            config, report, bones = [Path(folder) / name for name in ("input", "out", "bones")]
            config.write_text(json.dumps(self.config))
            bones.write_text('["shoulder", "wrist"]')
            argv = [config, report, "--export-bones", bones]
            with self.assertRaisesRegex(ValueError, "omits weighted bones"):
                check["main"](list(map(str, argv)))
            original = report.read_bytes()
            self.assertEqual(json.loads(original)["missing_weighted_bones"], ["elbow"])
            with self.assertRaises(FileExistsError):
                check["main"](list(map(str, argv[:2])))
            self.assertEqual(report.read_bytes(), original)


suite = unittest.defaultTestLoader.loadTestsFromTestCase(SleeveTest)
if not unittest.TextTestRunner().run(suite).wasSuccessful():
    raise RuntimeError("Leader rig checks failed")
