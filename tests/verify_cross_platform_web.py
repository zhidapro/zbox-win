"""Exercise the two original SDK archives in a fresh Windows validation profile."""
import argparse
import hashlib
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from market_flow import button, cls, post, press, record, wait, windows
from web_sdk import EXAMPLES, SDK, cli


def verify(build, folder, name):
    package = folder / (name + ".zbox")
    app = "com.example." + name
    digest = hashlib.sha256(package.read_bytes()).hexdigest()
    with TemporaryDirectory() as directory:
        local = Path(directory) / "Local"
        local.mkdir()
        root = local / "zBox"
        # Only auto-confirm the bundled examples. Check their files, not the
        # compression, ordering or timestamps chosen by the other platform.
        expected = SDK / "Examples" / name
        for target in ("windows-x86_64", "macos"):
            info = cli(build, local, "validate", package, "--target", target)
            assert info["id"] == app and info["sha256"] == digest
        with ZipFile(package) as archive:
            if {f.filename: archive.read(f) for f in archive.infolist() if not f.is_dir()} != {
                p.relative_to(expected).as_posix(): p.read_bytes() for p in expected.rglob("*") if p.is_file()
            }:
                raise ValueError(f"Unexpected example content in {package}")

        args = [build / "zbox-host-validation.exe", "--preview", "1", "--validation-local", local,
                "--validation-web-package", package]
        process = subprocess.Popen(args, cwd=build)

        def window(kind):
            if process.poll() is not None:
                raise RuntimeError(f"Validation host exited with {process.returncode}")
            return next((w for w in windows(pid=process.pid) if cls(w) == kind), None)

        try:
            host = wait(lambda: window("ZboxHostValidation"))
            wait(lambda: button(host, 35002))
            assert not record(root, app).get("installed")
            post(host, 273, 35002, 0)
            review = wait(lambda: window("zBox.RecoveryReminder"))
            post(review, 273, 1, 0)
            wait(lambda: button(host, 35004))
            assert record(root, app)["sha256"] == digest
            press(host, 35004)
            wait(lambda: (root / "plugins" / app / "opened").is_file(), 25)
            actions = Path(__file__).with_name("web_example_actions.ps1")
            subprocess.run(["pwsh.exe", "-NoProfile", "-File", actions, str(process.pid), name],
                           check=True, timeout=25)
            if name == "drafts":
                saved = root / "business" / app / "web-storage/drafts/current.txt"
                wait(lambda: saved.is_file() and saved.read_text(encoding="utf-8") == "跨平台测试")
            post(host, 16, 0, 0)
            assert process.wait(20) == 0
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(8)
        assert hashlib.sha256(package.read_bytes()).hexdigest() == digest
        print(f"PASS {app} editing sha256={digest}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--build", type=Path, default=Path("build-release"))
    options = parser.parse_args()
    for example in EXAMPLES:
        verify(options.build.resolve(), options.folder.resolve(), example)
