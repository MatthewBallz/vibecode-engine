"""Export the visible static geometry of the active Blender scene."""
import sys
from pathlib import Path

import bpy

dest = Path(sys.argv[sys.argv.index("--") + 1])
if dest.suffix.lower() != ".glb" or dest.exists():
    raise ValueError("Expected an unused .glb output path")
# Some source scenes display both levels of detail at exactly the same origin.
# Prefer the detailed mesh only for a named pair with matching bounds.
for high in list(bpy.context.visible_objects):
    if high.type != "MESH" or not high.name.endswith("_HighPoly"):
        continue
    base = bpy.context.scene.objects.get(high.name.removesuffix("_HighPoly"))
    if not base or base.type != "MESH" or not base.visible_get():
        continue
    if base.matrix_world != high.matrix_world:
        continue
    if (high.dimensions - base.dimensions).length <= high.dimensions.length * 0.001:
        print(f"vkengine: using {high.name} instead of overlapping {base.name}")
        base.hide_set(True)

result = bpy.ops.export_scene.gltf(
    filepath=str(dest),
    export_format="GLB",
    use_active_scene=True,
    use_visible=True,
    export_apply=True,
    export_animations=False,
    export_skins=False,
    export_morph=False,
    export_cameras=False,
    export_lights=False,
    export_yup=True,
)
if "FINISHED" not in result or not dest.is_file():
    raise RuntimeError("Blender glTF export failed")
