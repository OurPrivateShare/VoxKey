"""Create a disposable, movable portable install around explicitly named test assets."""
from pathlib import Path
import atexit
import os
import shutil
import tempfile


def isolated(exe, sources, work):
    temp = tempfile.TemporaryDirectory(dir=work, prefix="Vox portable \u79fb\u52a8 ")
    atexit.register(temp.cleanup)
    app = Path(temp.name)
    local = app / exe.name
    shutil.copy2(exe, local)
    if os.name == "nt":
        for pattern in ("libwinpthread-1.dll","libstdc++-6.dll","libgcc_s_seh-1.dll",
                        "ucrtbase.dll","api-ms-win-crt-*.dll","vcruntime140*.dll","msvcp140*.dll"):
            for runtime in exe.parent.glob(pattern):
                if runtime.is_file(): shutil.copy2(runtime, app / runtime.name)
    models=app/"Data"/"models"
    models.mkdir(parents=True)
    files=[]
    for src in sources:
        dest=models/src.name
        shutil.copy2(src, dest)  # never hard-link or symlink model data
        files.append(dest)
    return local,files
