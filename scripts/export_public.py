"""Copies what may be public into a clean folder (a clone of the GitHub repository), and refuses if anything that may not be is in it.

    py -3.12 scripts/export_public.py OUT

An allow-list: only what is named here goes. Never: the disc, game-data, decomp/image.bin, translated C, the game's shaders, sound recordings,
saves, logs, other people's programs (Ghidra, Xenia, XexTool, the DLSS SDK), keys and this machine's config.
The check looks in every file for the Xbox 360 console key and this game's key (raw or as text; it prints which, never the value), private
addresses and user folders. Nearest existing: the project's .gitignore - an allow-list too, but it cannot cover DecompPipeline, a repository of
its own here, and it looks at names, not contents."""
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
PIPE = ROOT / "DecompPipeline"
TREES = {"port/src": "*", "port/checks": "*.py *.cmd .gitignore refs/*.png", "port/xma_decoder": "*.c *.h *.py *.md", "port": "*.md *.json", "port/pictures": "*.png",
         "scripts": "*.py", "scripts/release": "*.txt *.json *.md", "scripts/release/linux": "*", "decomp": "project.json", "decomp/oracle": "*.java", ".": "Start Game.bat|icon.png"}
TEXT_BAD = {"an email address": rb"[\w.+-]+@(gmail|outlook|hotmail|yahoo|icloud|proton\w*)\.\w+", "a user folder": rb"(?i)[A-Z]:[\\/]+Users[\\/]+(?!Public|<|user\b|you\b|name\b)\w+",
            "a token": rb"gh[pousr]_[A-Za-z0-9]{30}|github_pat_\w{30}|sk-ant-\w{10}", "this machine's project folder": rb"(?i)G:[\\/]+AI[\\/]+Claude"}


def files():
    for d, pats in TREES.items():
        for pat in pats.split("|") if "|" in pats else pats.split():
            for p in sorted((ROOT / d).rglob("*") if pat == "*" else (ROOT / d).glob(pat)):
                if p.is_file() and "__pycache__" not in p.parts:
                    yield p.relative_to(ROOT)
    out = subprocess.run(["git", "ls-files", "-co", "-z", "--exclude-standard"], cwd=PIPE, capture_output=True, check=True).stdout
    for n in filter(None, out.decode("utf-8").split("\0")):
        if (PIPE / n).is_file() and "perf-bench-1128" not in n:   # benchmark results named after another person's computer
            yield pathlib.Path("DecompPipeline") / n
    for p in sorted((ROOT / "scripts" / "public").rglob("*")):   # README.md, LICENSE...: the repository's own top files
        if p.is_file():
            yield p.relative_to(ROOT)


def keys():
    sys.path.insert(0, str(PIPE / "targets/xbox360_ppc/tools"))
    import xex
    master = xex.retail_key(PIPE)
    k = {}
    if master:
        k["the console key"] = master
        k["this game's key"] = xex.Xex((ROOT / "game-data/default.xex").read_bytes()).session_key(master)
    return k


def bad(b, ks, text=True):
    digits = b.lower().replace(b"0x", b"").translate(None, bytes(c for c in range(256) if c not in b"0123456789abcdef"))
    for n, v in ks.items():
        if v in b or v[::-1] in b or v.hex().encode() in digits:
            yield n
    if text and b"\0" not in b[:4096]:
        for n, rx in TEXT_BAD.items():
            if re.search(rx, b):
                yield n


def main():
    out = pathlib.Path(sys.argv[1]).resolve()
    ks = keys()
    if not ks:
        sys.exit("no key in config.local.json to look for: the check cannot run")
    picked, why, n = {}, [], 0
    for f in files():
        to = pathlib.Path(*f.parts[2:]) if f.parts[:2] == ("scripts", "public") else f
        picked[to] = ROOT / f
    for to, src in picked.items():
        why += [f"{to}: {w}" for w in bad(src.read_bytes(), ks) if not (to.name == "export_public.py" and w == "this machine's project folder")]
        if to.suffix.lower() in (".bin", ".xex", ".iso", ".wav", ".xma", ".exe", ".dll", ".lib", ".obj", ".sav", ".log", ".zip"):
            why.append(f"{to}: a kind of file never published")
    if why:
        sys.exit("not exported:\n  " + "\n  ".join(why))
    out.mkdir(parents=True, exist_ok=True)
    for p in out.iterdir():   # the last export's files, not the clone's .git
        if p.name != ".git":
            shutil.rmtree(p) if p.is_dir() else p.unlink()
    for to, src in picked.items():
        (out / to).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, out / to)
        n += src.stat().st_size
    print(f"exported {len(picked)} files, {n / 1e6:.1f} MB, to {out}; keys looked for: {', '.join(ks)}")


if __name__ == "__main__":
    main()
