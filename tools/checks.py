"""Run tests away from the user's saved scene and imported models."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(editor, tests, blender, import_test, gpu):
    editor = editor.resolve()
    with tempfile.TemporaryDirectory(dir=editor.parent) as tmp:
        def run(*cmd, cwd=tmp, **kwargs):
            print("TEST", Path(cmd[0]).name, *cmd[1:3], flush=True)
            return subprocess.run(cmd, cwd=cwd, timeout=60, **kwargs)

        for test in tests:
            run(test.resolve(), check=True)
        invalid = run(editor, "--headless", "--width", "0", capture_output=True, text=True)
        if invalid.returncode != 1 or "Invalid dimensions" not in invalid.stderr:
            sys.exit(f"Unexpected --width 0 result: {invalid}")
        if blender:
            env = dict(os.environ, VKENGINE_BLENDER=str(Path(blender).resolve()), ALSOFT_DRIVERS="null",
                       XDG_CACHE_HOME=str(Path(tmp).resolve()))
            run(env["VKENGINE_BLENDER"], "--background", "--factory-startup", "--offline-mode",
                "--disable-autoexec", "-noaudio", "--python-exit-code", "1", "--python-expr",
                "import bpy, os; bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath('test cube.blend'))",
                check=True, env=env)
            run(import_test.resolve(), "test cube.blend", check=True, env=env)
        else:
            print("SKIP Blender fixture and import (Blender unavailable)")
        if gpu:
            run(editor, "--editor-check", "--out", editor.parent / "editor.png", check=True)
            run(editor, "--headless", "--frames", "4", "--animate", "20", "--width", "800",
                "--height", "450", "--out", editor.parent / "orbit.png", check=True)
    print("All requested checks passed.")


if __name__ == "__main__":
    import shutil

    folder = Path(sys.argv[1])
    suffix = ".exe" if os.name == "nt" else ""
    binaries = [folder / (name + suffix) for name in ("world_tests", "scene_tests", "audio_tests")]
    blender = shutil.which(os.getenv("VKENGINE_BLENDER") or "blender")
    check(folder / ("vkengine_demo" + suffix), binaries, blender,
          folder / ("import_tests" + suffix), sys.argv[2] == "gpu")
