"""Assemble a standalone Windows v3 authoring kit and two ready-to-import examples."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]


def build_sdk(build, output):
    if output.exists():
        raise FileExistsError(f"Choose a new output folder: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as directory:
        stage = Path(directory)
        kit = stage / "SDK"
        kit.mkdir()
        for file in ("zbox.py", "manifest-v3.schema.json", "toolbox.d.ts", "README.md"):
            shutil.copyfile(ROOT / "SDK" / file, kit / file)
        shutil.copytree(ROOT / "SDK" / "Examples", kit / "Examples")
        shutil.copyfile(build / "zbox-web-check.exe", kit / "zbox-web-check.exe")
        shutil.copyfile(ROOT / "LICENSE", kit / "LICENSE.txt")
        for dependency in ("yyjson", "miniz"):
            shutil.copyfile(ROOT / "third_party" / dependency / "LICENSE", kit / f"{dependency}-LICENSE.txt")

        def cli(*args):
            subprocess.run([sys.executable, kit / "zbox.py", *args, "--json"], cwd=stage, check=True)

        # Test the assembled kit outside the checkout. Only the two generated
        # archives are needed for the Windows and macOS host acceptance runs.
        result = stage / "output"
        result.mkdir()
        cli("create", "demo", "--web")
        cli("validate", "demo")
        for name in ("text-cleaner", "drafts"):
            package = result / f"{name}.zbox"
            cli("pack", kit / "Examples" / name, "--output", package)
            cli("validate", package, "--target", "macos")
            cli("validate", package, "--target", "windows-x86_64")
        with ZipFile(result / "zbox-web-sdk-windows-x64.zip", "x", ZIP_DEFLATED) as archive:
            for path in sorted(kit.rglob("*")):
                if path.is_file():
                    archive.write(path, path.relative_to(kit).as_posix())
        hashes = "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(result.iterdir()))
        (result / "SHA256SUMS.txt").write_text(hashes, encoding="ascii", newline="\n")
        result.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    build_sdk(args.build.resolve(), (args.output or args.build / "WebSDK").resolve())
