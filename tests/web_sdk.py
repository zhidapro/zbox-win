"""End-to-end SDK checks with the production Windows package importer."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile

SDK = Path(__file__).resolve().parents[1] / "SDK"
EXAMPLES = ("text-cleaner", "drafts")


def cli(build, cwd, *args, error=False):
    params = [] if args[0] == "create" else ["--build", build]
    result = subprocess.run([sys.executable, SDK / "zbox.py", *args, *params, "--json"],
                            cwd=cwd, capture_output=True)
    assert result.returncode == int(error), (args, result.stdout, result.stderr)
    response = json.loads(result.stdout)
    return response["error"] if error else response


def examples(build, folder):
    for name in EXAMPLES:
        source = SDK / "Examples" / name
        file = folder / (name + ".zbox")
        report = cli(build, folder, "pack", source, "--output", file)
        original = file.read_bytes()
        digest = hashlib.sha256(original).hexdigest()
        assert report["sha256"] == digest and report["publisherVerified"] is False
        with ZipFile(file) as archive:
            assert {k: archive.read(k) for k in archive.namelist()} == {
                p.relative_to(source).as_posix(): p.read_bytes() for p in source.rglob("*") if p.is_file()
            }
        for platform, minimum, old in (("macos", "2.0.5", "2.0.4"), ("windows-x86_64", "1.1.2", "1.1.1")):
            report = cli(build, folder, "validate", file, "--target", platform)
            assert report["sha256"] == digest and report["minimumHostVersion"] == minimum
            issue = cli(build, folder, "validate", file, "--target", platform, "--host-version", old, error=True)
            assert issue["code"] == "incompatible_host", issue
            assert file.read_bytes() == original
        assert cli(build, folder, "inspect", file)["manifest"] == json.loads((source / "manifest.json").read_bytes())
        print(f"PASS {name} macos + windows-x86_64 sha256={digest}", flush=True)


def diagnostics(build, folder):
    source = folder / "整理"
    file = folder / "整理.zbox"
    cli(build, folder, "create", source, "--web")
    (source / "中文.txt").write_text("测试", encoding="utf-8")
    pack = ("pack", source, "--output", file)
    cli(build, folder, *pack)
    original = file.read_bytes()
    for filename in ("demo.zhplugin", "demo.zip", "demo.zbox.bak", "demo"):
        renamed = folder / filename
        renamed.write_bytes(original)
        for action in ("validate", "inspect", "dev"):
            issue = cli(build, folder, action, renamed, error=True)
            assert issue["code"] == "invalid_package_extension", issue
        assert renamed.read_bytes() == original
    assert cli(build, folder, "pack", source, "--output", folder / "demo.zip", error=True)["code"] == "invalid_output"
    assert file.read_bytes() == original
    (source / "中文.txt").touch()
    cli(build, folder, *pack)
    assert file.read_bytes() == original
    issue = cli(build, folder, "pack", source, "--output", source / "bad.zbox", error=True)
    assert issue["code"] == "invalid_output"
    extra = source / "plugin.dll"
    extra.write_bytes(b"bad")
    assert cli(build, folder, *pack, error=True)["code"] == "unsupported_resource"
    extra.unlink()
    manifest = source / "manifest.json"
    values = json.loads(manifest.read_bytes())
    values["minimumHostVersion"] = "3.0.0"
    manifest.write_text(json.dumps(values), encoding="utf-8")
    assert cli(build, folder, *pack, error=True)["code"] == "incompatible_host"
    assert file.read_bytes() == original
    values.update(platforms=["windows-x86_64"], minimumHostVersion="1.1.2")
    manifest.write_text(json.dumps(values), encoding="utf-8")
    cli(build, folder, *pack)
    assert cli(build, folder, "validate", file, "--target", "macos", error=True)["code"] == "unsupported_platform"
    values.update(platforms=["macos"], minimumHostVersion="2.0.5", maximumHostVersion="2.1.0")
    del values["platformVersions"]
    manifest.write_text(json.dumps(values), encoding="utf-8")
    assert cli(build, folder, "validate", source, "--target", "macos")["minimumHostVersion"] == "2.0.5"
    assert cli(build, folder, "validate", source, "--target", "macos", "--host-version", "2.1.1",
               error=True)["code"] == "incompatible_host"
    assert cli(build, folder, "validate", source, error=True)["code"] == "unsupported_platform"
    values.update(platforms=["macos", "windows-x86_64"],
                  platformVersions={"windows-x86_64": {"minimumHostVersion": "9.0.0"}})
    manifest.write_text(json.dumps(values), encoding="utf-8")
    assert cli(build, folder, "validate", source, "--target", "macos")["minimumHostVersion"] == "2.0.5"
    assert cli(build, folder, "validate", source, error=True)["code"] == "incompatible_host"
    print("PASS .zbox only, reproducibility, input paths, unsupported files, atomic failure and single-platform compatibility")


if __name__ == "__main__":
    directory = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as temp:
        examples(directory, Path(temp))
        diagnostics(directory, Path(temp))
