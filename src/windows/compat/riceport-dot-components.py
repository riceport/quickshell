import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "caelestia-cli" / "src"))

from caelestia.utils.dots import deployer as deployer_module
from caelestia.utils.dots.manifest import Manifest


def roaming(*parts: str) -> Path:
    return Path(os.environ.get("APPDATA", ""), *parts)


INSTALLED = {
    "spotify": lambda: roaming("spicetify").is_dir(),
    "vscode": lambda: roaming("Code", "User").is_dir(),
    "vscodium": lambda: roaming("VSCodium", "User").is_dir(),
    "zed": lambda: roaming("Zed").is_dir(),
}


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: riceport-dot-components <dots dir> [component...]", file=sys.stderr)
        return 2
    dots = Path(sys.argv[1]).resolve()
    manifest = Manifest.parse((dots / "manifest.toml").read_text())
    wanted = sys.argv[2:] or [name for name, installed in INSTALLED.items() if installed()]
    deployer_module.dots_dir = dots
    deployer = deployer_module.Deployer()
    env = {**os.environ, "CAELESTIA_DOTS": dots.as_posix()}
    status = 0
    for name in wanted:
        component = manifest.components.get(name)
        if component is None or name not in INSTALLED:
            print(f"skipping {name}: not a Windows program Riceport sets up", file=sys.stderr)
            continue
        for entry in component.entries:
            src = dots / entry.expanded_src()
            if not src.exists():
                print(f"missing in the dots, skipping: {entry.src}", file=sys.stderr)
                continue
            for dest in entry.expanded_dests():
                deployer.place(src, dest)
                print(f"{entry.src} -> {dest}")
        for hook in component.post_install:
            print(f"running: {hook}")
            if subprocess.run(["bash", "-c", hook], env=env).returncode != 0:
                print(f"hook failed: {hook}", file=sys.stderr)
                status = 1
    return status


if __name__ == "__main__":
    sys.exit(main())
