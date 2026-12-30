"""Build, test and pack Habitat Alerts with the Zig compiler.

    python build.py              build build/mod.dll, run tests/test_host.exe, pack build/<id>-<version>.pkmod
    python build.py --install    also copy the package into Recompia's mods folder, allow it and add it to the load order
    python build.py --zig PATH   use another Zig executable (default: Recompia's bundled one, or zig on PATH)

Python 3.11+ and Zig 0.13+ (0.17 tested). On Recompia the compiler is at <Recompia>/tools/build/zig/zig.exe.
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import tomllib
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE / "build"
INCLUDE = HERE / "sdk" / "include"
DEFAULT_GAME = pathlib.Path(r"M:/Downloads/Recompia-0.24.1-windows-x64/Recompia-0.24.1")


def find_zig(explicit):
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("ZIG")
    if env:
        return pathlib.Path(env)
    bundled = DEFAULT_GAME / "tools" / "build" / "zig" / "zig.exe"
    if bundled.is_file():
        return bundled
    found = shutil.which("zig")
    if found:
        return pathlib.Path(found)
    sys.exit("Zig was not found: pass --zig PATH or set ZIG.")


def run(args, **kw):
    env = dict(os.environ)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(OUT / "zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(OUT / "zig-local")
    print("+", " ".join(str(a) for a in args))
    subprocess.run([str(a) for a in args], cwd=HERE, env=env, check=True, **kw)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--zig", type=pathlib.Path)
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--game", type=pathlib.Path, default=DEFAULT_GAME, help="Recompia install folder (for --install)")
    ap.add_argument("--no-test", action="store_true")
    args = ap.parse_args()
    zig = find_zig(args.zig).resolve()
    OUT.mkdir(exist_ok=True)

    # 1. regenerate the tables header when data/ is newer than src/tables.h
    tables = HERE / "src" / "tables.h"
    newest_data = max((HERE / "data").iterdir(), key=lambda p: p.stat().st_mtime).stat().st_mtime
    if not tables.exists() or tables.stat().st_mtime < newest_data:
        run([sys.executable, HERE / "tools" / "gen_tables.py"])

    # 2. compile the mod for Windows x64
    cflags = ["-target", "x86_64-windows-gnu", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
              "-I", INCLUDE]
    dll = OUT / "mod.dll"
    run([zig, "cc", *cflags, "-shared", HERE / "src" / "mod.c", "-o", dll])

    # 3. native ABI tests against the real DLL
    if not args.no_test:
        tester = OUT / "test_host.exe"
        run([zig, "cc", *cflags, HERE / "tests" / "test_host.c", "-o", tester])
        run([tester, dll])

    # 4. pack the .pkmod
    meta = tomllib.loads((HERE / "mod.toml").read_text(encoding="utf8"))
    package = OUT / f"{meta['id']}-{meta['version']}.pkmod"
    with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_DEFLATED) as z:
        z.write(HERE / "mod.toml", "mod.toml")
        z.write(dll, "bin/windows-x64/mod.dll")
        for name in ("README.md", "LICENSE"):
            if (HERE / name).exists():
                z.write(HERE / name, name)
        z.write(HERE / "sdk" / "include" / "modtopia" / "LICENSE", "licenses/Modtopia-LICENSE")
    digest = hashlib.sha256(package.read_bytes()).hexdigest()
    (OUT / "SHA256.txt").write_text(f"{digest}  {package.name}\n", encoding="utf8")
    print(f"Built {package}\nSHA256 {digest}")

    if args.install:
        game = args.game
        mods = game / "mods"
        if not mods.is_dir():
            sys.exit(f"{mods} not found: pass --game with the Recompia folder")
        dest = mods / package.name
        for old in mods.glob(f"{meta['id']}-*.pkmod"):  # one package per mod id
            if old.name != package.name:
                old.unlink()
        shutil.copy2(package, dest)
        # allow this exact package (Modtopia stores the package checksum in known-code.toml)
        kc = mods / ".modtopia" / "known-code.toml"
        kc.parent.mkdir(parents=True, exist_ok=True)
        lines = kc.read_text(encoding="utf8").splitlines() if kc.exists() else ["# Code mods the player has allowed, by their checksum: a new or changed one is pointed out before it runs.", "[code]"]
        mid = meta["id"]
        lines = [l for l in lines if not l.startswith(f'"{mid}" =')]
        lines.append(f'"{mid}" = "{digest}"')
        kc.write_text("\n".join(lines) + "\n", encoding="utf8")
        # add to the load order once
        mt = mods / "modtopia.toml"
        if mt.exists():
            text = mt.read_text(encoding="utf8")
            if f'"{mid}"' not in text:
                head, sep, tail = text.partition("order = [")
                body, sep2, rest = tail.partition("]")
                mt.write_text(head + sep + body + f', "{mid}"' + sep2 + rest, encoding="utf8")
        print(f"Installed {dest} and allowed it (checksum {digest[:12]}…)")


if __name__ == "__main__":
    main()
