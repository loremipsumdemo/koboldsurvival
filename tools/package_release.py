"""
Packages a release build into one zip on the Desktop, ready to send to players.

What goes in (at the top of KoboldSurvival.zip, so Windows' Extract All makes one KoboldSurvival folder):
  - koboldsurvival.exe, data.pak and every *.dll beside the exe (SDL3, glew, freetype ...)
  - BGM/, SFX/ and LANGUAGE/ from the build folder
  - MAP/BLUEPRINT/*.blueprint: the building plans NPC factions build from, only those committed to the repo.
    Nothing else of MAP/ ships: a clean build has no maps, worlds, map edits, levels, scenarios or nicknames (the game
    makes its MAP folders when it first writes one, and New Game offers to make a map when there is none). Saves and
    settings live in %APPDATA%/KoboldSurvival, never beside the exe, so they cannot ship either.
  - Before the zip is named, every file in it is checked against that list; a map, level, scenario, edits, save or
    nickname file anywhere stops the packing.
  - the Visual C++ runtime DLLs the exe needs (msvcp140, vcruntime140, vcruntime140_1), from the Visual Studio
    install, so the game starts on a PC without the Visual C++ Redistributable (Microsoft allows this app-local copy)

Before packing it checks that the build is not older than the sources (src/, data/, MAP/, CMakeLists.txt), so a zip
is never made from a stale build: build first (CLAUDE.md), or pass --stale-ok.

Usage (from anywhere):
  python tools/package_release.py                  the x64-Release build, zip on the Desktop
  python tools/package_release.py --source <dir>   another build folder
  python tools/package_release.py --out <dir>      the zip somewhere else
  python tools/package_release.py --no-runtime     leave out the Visual C++ runtime DLLs
  python tools/package_release.py --stale-ok       pack even if a source is newer than the build
The zip is KoboldSurvival.zip; an older one there is replaced. The commit it was built from is printed.
"""

import argparse
import ctypes
import glob
import os
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEFAULT_SOURCE = REPO / "out" / "build" / "x64-Release"
EXE = "koboldsurvival.exe"
SINGLE_FILES = [EXE, "data.pak"]
BUILD_FOLDERS = ["BGM", "SFX", "LANGUAGE"]
RUNTIME_DLLS = ["msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"]
TOP = "KoboldSurvival"
# Never in a clean build, wherever they turn up (made while playing or testing)
PLAYER_MADE = (".map", ".level", ".scenario", ".edits", ".sav", ".save")
PLAYER_MADE_NAMES = ("nicknames.txt", "settings.cfg", "logs.txt")


def shipped_blueprints() -> list[Path]:
    """The building plans committed to the repo (git ls-files), so a plan made while testing and left untracked never ships."""
    for git in ("git", r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe"):
        try:
            out = subprocess.run([git, "-C", str(REPO), "ls-files", "--", "MAP/BLUEPRINT/*.blueprint"], capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.SubprocessError):
            continue
        if out.returncode == 0:
            return [REPO / line for line in out.stdout.splitlines() if line.strip() and (REPO / line).is_file()]
    return []


def desktop() -> Path:
    """The Desktop as Windows knows it (it may have been moved, e.g. into OneDrive)."""
    try:
        guid = ctypes.c_byte * 16
        # FOLDERID_Desktop {B4BFCC3A-DB2C-424C-B029-7FE99A87C641}
        fid = guid(*bytes.fromhex("3accbfb42cdb4c42b0297fe99a87c641"))
        out = ctypes.c_wchar_p()
        if ctypes.windll.shell32.SHGetKnownFolderPath(ctypes.byref(fid), 0, None, ctypes.byref(out)) == 0:
            path = Path(out.value)
            ctypes.windll.ole32.CoTaskMemFree(out)
            return path
    except Exception:
        pass
    return Path(os.path.expanduser("~")) / "Desktop"


def runtime_folder() -> Path | None:
    """The newest x64 C++ runtime folder of any Visual Studio install."""
    found = []
    for root in (r"C:\Program Files\Microsoft Visual Studio", r"C:\Program Files (x86)\Microsoft Visual Studio"):
        found += glob.glob(os.path.join(root, "*", "*", "VC", "Redist", "MSVC", "*", "x64", "Microsoft.VC*.CRT"))
    found = [Path(f) for f in found if all((Path(f) / d).is_file() for d in RUNTIME_DLLS)]
    if not found:
        return None
    return max(found, key=lambda p: [int(x) if x.isdigit() else 0 for x in p.parent.parent.name.split(".")])


def short_commit() -> str:
    for git in ("git", r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe"):
        try:
            out = subprocess.run([git, "-C", str(REPO), "rev-parse", "--short", "HEAD"], capture_output=True, text=True, timeout=10)
            if out.returncode == 0 and out.stdout.strip():
                return out.stdout.strip()
        except (OSError, subprocess.SubprocessError):
            continue
    return "nocommit"


def newest_source() -> tuple[float, Path]:
    newest, which = 0.0, REPO
    for part in ("src", "data", "MAP"):
        for p in (REPO / part).rglob("*"):
            if p.is_file() and p.stat().st_mtime > newest:
                newest, which = p.stat().st_mtime, p
    cm = REPO / "CMakeLists.txt"
    if cm.stat().st_mtime > newest:
        newest, which = cm.stat().st_mtime, cm
    return newest, which


def main() -> int:
    ap = argparse.ArgumentParser(description="Zip a Kobold Survival release build for players.")
    ap.add_argument("--source", type=Path, default=DEFAULT_SOURCE, help="the build folder (default: out/build/x64-Release)")
    ap.add_argument("--out", type=Path, default=None, help="where the zip goes (default: the Desktop)")
    ap.add_argument("--no-runtime", action="store_true", help="leave out the Visual C++ runtime DLLs")
    ap.add_argument("--stale-ok", action="store_true", help="pack even if a source file is newer than the build")
    args = ap.parse_args()

    source = args.source.resolve()
    out_dir = (args.out or desktop()).resolve()
    print(f"Build:  {source}\nZip to: {out_dir}\n")
    if not source.is_dir():
        print(f"ERROR: no build folder at {source}. Build the x64-Release configuration first (CLAUDE.md).")
        return 1

    missing = [n for n in SINGLE_FILES if not (source / n).is_file()] + [n + "/" for n in BUILD_FOLDERS if not (source / n).is_dir()]
    dlls = sorted(source.glob("*.dll"))
    if not dlls:
        missing.append("*.dll")
    blueprints = shipped_blueprints()
    if not blueprints:
        missing.append("MAP/BLUEPRINT/*.blueprint (committed in the repo)")
    if missing:
        print("ERROR: missing from the build: " + ", ".join(missing))
        return 1

    # A zip made from a build older than the code would not be what the repo says it is
    built = min((source / EXE).stat().st_mtime, (source / "data.pak").stat().st_mtime)
    newest, which = newest_source()
    if newest > built + 2.0 and not args.stale_ok:
        print(f"ERROR: the build is older than the sources: {which.relative_to(REPO)} changed "
              f"{time.strftime('%Y-%m-%d %H:%M', time.localtime(newest))}, the build is from "
              f"{time.strftime('%Y-%m-%d %H:%M', time.localtime(built))}.\nBuild again, or pass --stale-ok.")
        return 1
    if os.system(f'tasklist /FI "IMAGENAME eq {EXE}" 2>nul | find /I "{EXE}" >nul') == 0:
        print("Note: the game is running; the files are copied as they are on disk.")

    runtime = None
    if not args.no_runtime:
        runtime = runtime_folder()
        if runtime is None:
            print("ERROR: no Visual C++ runtime DLLs found in a Visual Studio install. Pass --no-runtime to pack without them\n"
                  "(players then need the Visual C++ Redistributable installed).")
            return 1

    with tempfile.TemporaryDirectory(prefix="kobold_pack_") as tmp:
        stage = Path(tmp) / TOP
        stage.mkdir()
        count = 0
        for f in dlls + [source / n for n in SINGLE_FILES]:
            shutil.copy2(f, stage / f.name)
            print(f"  copied  {f.name}")
            count += 1
        for name in BUILD_FOLDERS:
            shutil.copytree(source / name, stage / name)
            n = sum(1 for p in (stage / name).rglob("*") if p.is_file())
            print(f"  copied  {name}/ ({n} files)")
            count += n
        (stage / "MAP" / "BLUEPRINT").mkdir(parents=True)
        for b in blueprints:
            shutil.copy2(b, stage / "MAP" / "BLUEPRINT" / b.name)
        print(f"  copied  MAP/BLUEPRINT/ ({len(blueprints)} building plans: {', '.join(b.stem for b in blueprints)})")
        count += len(blueprints)

        # A clean build: nothing a player or a test made
        made = [p.relative_to(stage) for p in stage.rglob("*") if p.is_file()
                and (p.suffix.lower() in PLAYER_MADE or p.name.lower() in PLAYER_MADE_NAMES)]
        if made:
            print("ERROR: not a clean build, these would ship: " + ", ".join(str(m) for m in made))
            return 1
        if runtime is not None:
            for d in RUNTIME_DLLS:
                shutil.copy2(runtime / d, stage / d)
            print(f"  copied  {', '.join(RUNTIME_DLLS)} (from {runtime})")
            count += len(RUNTIME_DLLS)

        out_dir.mkdir(parents=True, exist_ok=True)
        zip_path = out_dir / f"{TOP}.zip"
        part = zip_path.with_suffix(".zip.part")
        with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
            for p in sorted(stage.rglob("*")):
                if p.is_file():
                    zf.write(p, p.relative_to(stage))
        # The zip is checked by reading it back before it takes the name
        with zipfile.ZipFile(part) as zf:
            bad = zf.testzip()
            names = zf.namelist()
        if bad is not None or len(names) != count:
            print(f"ERROR: the zip did not read back whole ({bad or str(len(names)) + ' of ' + str(count) + ' files'}).")
            part.unlink(missing_ok=True)
            return 1
        part.replace(zip_path)

    print(f"\nDone: {count} files in {zip_path} ({zip_path.stat().st_size / (1024 * 1024):.1f} MB)")
    print(f"Built from commit {short_commit()}. Extract it and run {TOP}\\{EXE}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
