#!/usr/bin/env python3
"""Firmware-Archiv für die Website: Jede Version liegt in firmware/v/<version>/ (die vier Teile und ein eigenes
manifest.json für ESP Web Tools), die letzten --keep bleiben. firmware/versions.json listet sie, dazu den Changelog
aus web/aenderungen.md – daraus bauen das Web-Tool (Versionsauswahl) und die Update-Seite des Geräts (Update übers
WLAN) ihre Listen.

Im Workflow nach dem Kompilieren und VOR dem Kopieren der neuen Firmware nach firmware/ aufrufen: Die bisher
veröffentlichte Version (laut manifest.json im letzten Commit) wird dann noch aus firmware/ ins Archiv übernommen,
falls sie dort fehlt.

  fw_archive.py --site micarray --bins <Ordner mit MicArray.ino*.bin> --boot-app0 <boot_app0.bin> --commit abc1234
  fw_archive.py --site micarray                 # nur versions.json neu schreiben
"""
import argparse, datetime, json, pathlib, re, shutil, struct, subprocess

root = pathlib.Path(__file__).resolve().parent.parent
PARTS = [("MicArray.ino.bootloader.bin", 0x0), ("MicArray.ino.partitions.bin", 0x8000),
         ("boot_app0.bin", 0xE000), ("MicArray.ino.bin", 0x10000)]


def vkey(v):
    return tuple(int(x) for x in re.findall(r"\d+", v)[:3])


def elf_of(bin_path):
    d = pathlib.Path(bin_path).read_bytes()
    if len(d) < 208 or struct.unpack_from("<I", d, 32)[0] != 0xABCD5432:
        return ""
    return d[32 + 144:32 + 176].hex()[:9]


def changelog():
    entries, cur = [], None
    for line in (root / "web/aenderungen.md").read_text(encoding="utf-8").splitlines():
        m = re.match(r"##\s+(\d+\.\d+(?:\.\d+)?)", line)
        if m:
            cur = {"version": m.group(1), "changes": []}; entries.append(cur)
        elif cur and line.startswith("- "):
            cur["changes"].append(line[2:].strip())
        elif cur and line.startswith("  ") and cur["changes"]:
            cur["changes"][-1] += " " + line.strip()
    return entries


def store(vdir, ver, build, date, src):
    """src: Name -> Pfad der vier Teile"""
    vdir.mkdir(parents=True, exist_ok=True)
    for n, _ in PARTS:
        shutil.copyfile(src[n], vdir / n)
    q = f"?v={build}" if build else ""
    man = {"name": "MicArray", "version": f"{ver} ({build})" if build else ver, "new_install_prompt_erase": True,
           "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": n + q, "offset": o} for n, o in PARTS]}],
           "micarray_elf": elf_of(vdir / "MicArray.ino.bin")}
    (vdir / "manifest.json").write_text(json.dumps(man, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    (vdir / "info.json").write_text(json.dumps({"version": ver, "build": build, "date": date}) + "\n", encoding="utf-8")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--site", required=True)
    ap.add_argument("--bins")
    ap.add_argument("--boot-app0")
    ap.add_argument("--commit", default="")
    ap.add_argument("--keep", type=int, default=5)
    a = ap.parse_args()
    site = pathlib.Path(a.site); fw = site / "firmware"; arch = fw / "v"
    ver = (root / "MicArray/config.h").read_text().split("#define FW_VERSION")[1].split('"')[1]
    today = datetime.date.today().isoformat()

    if a.bins:
        # 1. die bisher veröffentlichte Version ins Archiv, solange ihre Dateien noch in firmware/ liegen
        try:
            old = json.loads(subprocess.run(["git", "show", f"HEAD:{site.as_posix()}/manifest.json"], capture_output=True,
                                            text=True, check=True).stdout)
            m = re.match(r"(\S+)(?: \((\w+)\))?", old.get("version", ""))
            over, obuild = m.group(1), m.group(2) or ""
            have = all((fw / n).exists() for n, _ in PARTS)
            if over != ver and have and not (arch / over).exists():
                date = subprocess.run(["git", "log", "-1", "--format=%cs", "HEAD", "--", f"{site.as_posix()}/firmware/MicArray.ino.bin"],
                                      capture_output=True, text=True).stdout.strip() or today
                store(arch / over, over, obuild, date, {n: fw / n for n, _ in PARTS})
                print(f"Archiv: bisherige Version {over} ({obuild}) übernommen")
        except (subprocess.CalledProcessError, ValueError, AttributeError) as e:
            print(f"Archiv: keine bisherige Version gefunden ({e.__class__.__name__})")
        # 2. die neue Version
        b = pathlib.Path(a.bins)
        src = {n: b / n for n, _ in PARTS if n != "boot_app0.bin"}
        src["boot_app0.bin"] = pathlib.Path(a.boot_app0)
        store(arch / ver, ver, a.commit, today, src)
        print(f"Archiv: {ver} ({a.commit}) gespeichert")

    # 3. nur die neuesten behalten
    dirs = sorted([d for d in arch.iterdir() if d.is_dir() and (d / "manifest.json").exists()], key=lambda d: vkey(d.name),
                  reverse=True) if arch.exists() else []
    for d in dirs[a.keep:]:
        shutil.rmtree(d); print(f"Archiv: {d.name} entfernt (nur die letzten {a.keep} bleiben)")
    dirs = dirs[:a.keep]

    # 4. Liste mit Changelog
    vers = []
    for d in dirs:
        info = json.loads((d / "info.json").read_text()) if (d / "info.json").exists() else {}
        man = json.loads((d / "manifest.json").read_text())
        q = f"?v={info.get('build')}" if info.get("build") else ""
        vers.append({"version": d.name, "build": info.get("build", ""), "date": info.get("date", ""),
                     "elf": man.get("micarray_elf", ""), "size": (d / "MicArray.ino.bin").stat().st_size,
                     "manifest": f"firmware/v/{d.name}/manifest.json{q}", "bin": f"firmware/v/{d.name}/MicArray.ino.bin{q}"})
    out = {"latest": vers[0]["version"] if vers else ver, "versions": vers, "changelog": changelog()}
    fw.mkdir(parents=True, exist_ok=True)
    (fw / "versions.json").write_text(json.dumps(out, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print("versions.json: " + ", ".join(v["version"] for v in vers))


if __name__ == "__main__":
    main()
