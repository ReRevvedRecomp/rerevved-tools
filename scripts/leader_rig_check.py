"""Inspect a trusted Blender scene without saving it. See docs/leader-rig.md."""

import argparse
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector


def require(condition, message):
    if not condition:
        raise ValueError(message)


def area(vertices, loop):
    # Sum oriented triangle areas. A tilted section should retain its area.
    first = vertices[loop[0]].co
    edges = [vertices[i].co - first for i in loop[1:]]
    normal = Vector()
    for a, b in zip(edges, edges[1:]):
        normal += a.cross(b)
    return normal.length / 2


def group_loop(obj, group_name, edges):
    group = obj.vertex_groups.get(group_name)
    require(group, f"Unknown section group {group_name}")
    neighbors = {v.index: [] for v in obj.data.vertices
                 if any(g.group == group.index and g.weight > 0 for g in v.groups)}
    for a, b in edges:
        if a in neighbors and b in neighbors:
            neighbors[a].append(b)
            neighbors[b].append(a)
    require(neighbors and all(len(adj) == 2 for adj in neighbors.values()),
            f"Expected one closed loop without branches in {group_name}")
    start = min(neighbors)
    loop = [start, min(neighbors[start])]
    while True:
        a, b = neighbors[loop[-1]]
        following = b if a == loop[-2] else a
        if following == start:
            break
        loop.append(following)
    require(len(loop) == len(neighbors), f"Multiple loops in {group_name}")
    return loop


def check_sections(obj, sections):
    require(isinstance(sections, dict) and sections, "Provide named sleeve sections")
    mesh = obj.data
    edges = {edge.key for edge in mesh.edges}
    loops = {}
    base = {}
    for name, loop in sections.items():
        if isinstance(loop, str):
            loop = group_loop(obj, loop, edges)
        require(name and isinstance(loop, list) and len(loop) >= 3 and
                all(type(i) is int and 0 <= i < len(mesh.vertices) for i in loop)
                and len(set(loop)) == len(loop), f"Invalid vertex list for {name}")
        for pair in zip(loop, loop[1:] + loop[:1]):
            require(tuple(sorted(pair)) in edges, f"Missing edge {pair} in {name}")
        loops[name] = loop
        base[name] = area(mesh.vertices, loop)
        require(base[name] > 0, f"Zero base area for {name}")
    return loops, base


def weighted_bones(obj, rig):
    indices = {link.group for v in obj.data.vertices for link in v.groups if link.weight > 0}
    names = {obj.vertex_groups[i].name for i in indices}
    return sorted(b.name for b in rig.data.bones if b.use_deform and b.name in names)


def arm_stats(points):
    shoulder, elbow, wrist = points
    upper, lower = elbow - shoulder, wrist - elbow
    require(upper.length and lower.length, "Coincident arm joints")
    return {"upper_share": upper.length / (upper.length + lower.length),
            "bend_degrees": math.degrees(upper.angle(lower))}


def inspect(config, exported):
    require(isinstance(config, dict) and set(config) == {"mesh", "frames", "sections", "arms"},
            "Expected mesh, frames, sections and arms")
    obj = bpy.context.view_layer.objects.get(config["mesh"])
    require(obj and obj.type == "MESH" and obj.mode == "OBJECT", "Expected a mesh in Object Mode")
    mods = [m for m in obj.modifiers if m.show_viewport]
    require(len(mods) == 1 and mods[0].type == "ARMATURE" and mods[0].object
            and mods[0].use_vertex_groups and not mods[0].use_bone_envelopes,
            "Expected one enabled armature modifier using vertex groups only")
    rig = mods[0].object
    require(rig.data.pose_position == "POSE", "Switch the armature to Pose Position")
    names = weighted_bones(obj, rig)
    require(names, "No weighted deform bones")
    arms = config["arms"]
    require(isinstance(arms, dict), "Expected named arm chains")
    for side, chain in arms.items():
        require(side and isinstance(chain, list) and len(chain) == 3
                and all(isinstance(n, str) and n in rig.data.bones for n in chain)
                and len(set(chain)) == 3, f"Invalid shoulder, elbow and wrist bones for {side}")
    frames = config["frames"]
    require(isinstance(frames, list) and frames and all(
        type(f) in (int, float) and -1048574 <= f <= 1048574 for f in frames),
        "Provide Blender frame numbers")
    sections, base = check_sections(obj, config["sections"])
    missing = None
    if exported is not None:
        require(isinstance(exported, list) and all(isinstance(n, str) for n in exported)
                and len(set(exported)) == len(exported), "Expected unique exported bone names")
        missing = sorted(set(names).difference(exported))

    scene = bpy.context.scene
    original = scene.frame_current, scene.frame_subframe
    samples = []
    try:
        for frame in frames:
            whole = math.floor(frame)
            scene.frame_set(whole, subframe=frame - whole)
            graph = bpy.context.evaluated_depsgraph_get()
            mesh = obj.evaluated_get(graph).data
            pose = rig.evaluated_get(graph).pose.bones
            require(len(mesh.vertices) == len(obj.data.vertices), "Vertex count changed")
            ratios = {name: area(mesh.vertices, loop) / base[name]
                      for name, loop in sections.items()}
            angles = {side: arm_stats([pose[n].head for n in chain])
                      for side, chain in arms.items()}
            samples.append({"frame": frame, "area_ratio": ratios, "arms": angles})
    finally:
        scene.frame_set(original[0], subframe=original[1])
    return {"mesh": obj.name, "weighted_bones": names, "missing_weighted_bones": missing,
            "sections": sections, "base_area": base, "samples": samples}


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--export-bones", type=Path)
    args = parser.parse_args(argv)
    exported = None
    if args.export_bones:
        exported = json.loads(args.export_bones.read_text(encoding="utf-8-sig"))
        require(exported is not None, "Expected a list of exported bone names")
    report = inspect(json.loads(args.config.read_text(encoding="utf-8-sig")), exported)
    text = json.dumps(report, indent=2, allow_nan=False) + "\n"
    with args.report.open("x", encoding="utf-8", newline="\n") as output:
        output.write(text)
    missing = report["missing_weighted_bones"]
    require(not missing, f"Export omits weighted bones {missing}")


if __name__ == "__main__":
    main(sys.argv[sys.argv.index("--") + 1:])
