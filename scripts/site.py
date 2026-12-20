#!/usr/bin/env python3
"""書き込みページ一式を作る。使い方: site.py OUT VERSION [BUILD] (先に firmware で idf.py build)

書く位置は idf.py が出した flasher_args.json から取る。
"""
import json
import shutil
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
out, version = Path(sys.argv[1]), sys.argv[2]
build = Path(sys.argv[3]) if len(sys.argv) > 3 else root / "firmware/build"

out.mkdir(parents=True, exist_ok=True)
shutil.copy(root / "docs/index.html", out)
parts = []
for offset, path in json.loads((build / "flasher_args.json").read_text())["flash_files"].items():
    shutil.copy(build / path, out)
    parts.append({"path": Path(path).name, "offset": int(offset, 16)})
manifest = {
    "name": "HFP Bridge",
    "version": version,
    "new_install_prompt_erase": True,
    "builds": [{"chipFamily": "ESP32", "parts": parts}],
}
(out / "manifest.json").write_text(json.dumps(manifest, indent=1))
