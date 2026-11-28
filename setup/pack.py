#!/usr/bin/env python3
"""Genera setup/blob.bin: los archivos de LauncherMount con su ruta en la consola.
Uso: pack.py <version> <launchermount.elf> <lm-agent.elf> <salida>"""
import os, struct, sys
ver, ui_elf, agent_elf, out = sys.argv[1:5]
root = os.path.dirname(os.path.abspath(__file__)) + "/.."
A = "/data/homebrew/LauncherMount"
entries = []                       # (tipo, ruta, datos)
def d(p): entries.append((1, p, b""))
def f(p, data): entries.append((0, p, data))
d(A)
f(A + "/launchermount.elf", open(ui_elf, "rb").read())
f(A + "/homebrew.js", open(root + "/homebrew/LauncherMount/homebrew.js", "rb").read())
f(A + "/theme.ini", open(root + "/build/LauncherMount/theme.ini", "rb").read())
for base, sub in ((root + "/build/LauncherMount/assets", "/assets"), (root + "/build/LauncherMount/sce_sys", "/sce_sys")):
    for dp, dn, fn in sorted(os.walk(base)):
        rel = os.path.relpath(dp, base)
        tgt = A + sub + ("" if rel == "." else "/" + rel)
        d(tgt)
        for n in sorted(fn):
            f(tgt + "/" + n, open(os.path.join(dp, n), "rb").read())
d(A + "/tile")
f(A + "/tile/param.json", (open(root + "/setup/tile-param.json").read()).encode())
f(A + "/tile/icon0.png", open(root + "/setup/tile-icon0.png", "rb").read())
f(A + "/tile/pic0.png", open(root + "/setup/pic0-4k.png", "rb").read())   # fondo del inicio (3840x2160)
f(A + "/tile/pic1.png", open(root + "/setup/pic1.png", "rb").read())      # fondo 1920x1080
f(A + "/tile/pic0.dds", open(root + "/setup/pic0.dds", "rb").read())      # el que usa el inicio (BC7)
f(A + "/VERSION", ver.encode())
d("/data/pldmgr/payloads/local/launchermount-agent")
f("/data/homebrew/LauncherMount/fake-icon0.png", open(root + "/setup/fake-icon0.png", "rb").read())
f("/data/pldmgr/payloads/local/launchermount-agent/lm-agent.elf", open(agent_elf, "rb").read())
# ficha para Payload Manager (como las de sus payloads "local")
f("/data/pldmgr/payloads/local/launchermount-agent/meta.json", (
    '{\n  "schema": 2,\n  "kind": "local",\n  "filename": "lm-agent.elf",\n'
    '  "installed_at": "2026-11-28T00:00:00+0100",\n  "origin": "usb",\n'
    '  "origin_detail": "LauncherMount"\n}\n').encode())
with open(out, "wb") as o:
    o.write(b"LMB1")
    for t, p, data in entries:
        pb = p.encode()
        o.write(struct.pack("<BHI", t, len(pb), len(data)) + pb + data)
print(f"{out}: {len(entries)} entradas, {os.path.getsize(out)//1024} KB")
