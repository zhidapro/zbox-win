"""Package offline Web light apps using Python 3.10+ and the Windows importer."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import shutil
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import BadZipFile, ZIP_DEFLATED, ZipFile, ZipInfo

SDK = Path(__file__).resolve().parent
WINDOWS = "windows-x86_64"
MAC = "macos"


class Issue(Exception):
    def __init__(self, code, field, suggestion):
        self.info = dict(code=code, field=field, suggestion=suggestion)
        super().__init__(f"{code} ({field}): {suggestion}")


def write_snapshot(source, destination):
    """Stable order, timestamps and file modes. Leave every payload byte intact."""
    total = 0
    count = 0

    def visit(folder):
        for path in sorted(folder.iterdir(), key=lambda p: p.name):
            info = path.lstat()
            if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise Issue("invalid_path", str(path), "请勿打入符号链接或联接目录。")
            if stat.S_ISDIR(info.st_mode):
                yield from visit(path)
            elif not stat.S_ISREG(info.st_mode):
                raise Issue("invalid_file", str(path), "仅支持普通文件。")
            elif path.name not in (".DS_Store", ".localized") and not path.name.startswith("._"):
                yield path, info.st_size

    with ZipFile(destination, "x", allowZip64=False) as archive:
        for path, size in visit(source):
            count += 1
            total += size
            if count > 4096 or total > 256 * 1024 * 1024:
                raise Issue("too_large", str(path), "最多 4096 项，展开后不超过 256 MiB。")
            entry = ZipInfo(path.relative_to(source).as_posix())
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            entry.compress_type = ZIP_DEFLATED
            with path.open("rb") as src, archive.open(entry, "w") as out:
                shutil.copyfileobj(src, out)
            if entry.file_size != size:
                raise Issue("file_changed", str(path), "文件在打包时已改变，请重新打包。")


def validate(checker, file, staging, target, version=None):
    if not checker.is_file():
        raise Issue("missing_checker", str(checker), "请先构建 zbox-web-check，或用 --build 指定构建目录。")
    command = [checker, file, staging, target]
    if version is not None:
        command.append(version)
    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8")
    if result.returncode:
        code, _, field = result.stderr.strip().partition(" ")
        raise Issue(code or "validation_failed", field or "archive", "请检查清单、目标宿主版本及包内资源。")
    digest, minimum = result.stdout.split()
    return digest, minimum


def run(args):
    source = args.input.resolve(strict=True) if args.action != "create" else args.input.absolute()
    if args.action == "create":
        shutil.copytree(SDK / "Examples" / "text-cleaner", source)
        return dict(folder=str(source), next="请修改 id、name、publisher.name 和翻译。")

    if not source.is_dir() and args.input.suffix.lower() != ".zbox":
        raise Issue("invalid_package_extension", str(args.input), "轻应用包仅支持 .zbox 文件。")
    output = None
    if args.action == "pack":
        output = args.output.absolute()
        if not source.is_dir() or output.suffix != ".zbox" or output.resolve().is_relative_to(source):
            raise Issue("invalid_output", "--output", "请指定载荷目录，在目录外输出小写 .zbox 文件。")
        output.parent.mkdir(parents=True, exist_ok=True)
    if args.action == "inspect" and source.is_dir():
        raise Issue("invalid_package", str(source), "请选择 .zbox 文件。")

    build = args.build.resolve()
    with TemporaryDirectory(prefix="zbox-sdk-", dir=output.parent if output else None) as folder:
        scratch = Path(folder).resolve()
        archive = source
        if source.is_dir():
            archive = scratch / "snapshot.zbox"
            if scratch.is_relative_to(source):
                raise Issue("invalid_path", str(source), "请将载荷放在独立目录。")
            write_snapshot(source, archive)
        checker = build / "zbox-web-check.exe"
        digest, minimum = validate(checker, archive, scratch, args.target, args.host_version)
        # The report and output must describe the exact bytes the importer inspected.
        with archive.open("rb") as stream:
            payload = stream.read(128 * 1024 * 1024 + 1)
        if hashlib.sha256(payload).hexdigest() != digest:
            raise Issue("file_changed", str(archive), "文件在校验时已改变。")
        with ZipFile(io.BytesIO(payload)) as package:
            manifest = json.loads(package.read("manifest.json"))
        report = {k: manifest[k] for k in ("id", "version", "platforms", "runtime", "capabilities")}
        report.update(sha256=digest, bytes=len(payload), source="local", publisherVerified=False,
                      target=args.target, minimumHostVersion=minimum)
        if args.action == "inspect":
            report["manifest"] = manifest
        if output:
            # A dual-platform release must pass both target ranges before replacing
            # the previous file. Never rewrite the manifest or repack by target.
            if MAC in manifest["platforms"] and args.target != MAC:
                other, _ = validate(checker, archive, scratch, MAC)
                if other != digest:
                    raise Issue("file_changed", str(archive), "两次校验的文件不同。")
            archive.replace(output)
            report["file"] = str(output)
        if args.action == "dev":
            host = build / "zbox-host-validation.exe"
            local = scratch / "Local"
            local.mkdir()
            if not host.is_file():
                raise Issue("host_missing", str(host), "请先构建验证宿主。")
            preview = scratch / "preview.zbox"
            preview.write_bytes(payload)
            result = subprocess.run([host, "--preview", "1", "--validation-local", local,
                                     "--validation-web-package", preview], cwd=build)
            if result.returncode == 183:
                raise Issue("busy", str(host), "已有验证宿主正在运行，请先退出后重试。")
            result.check_returncode()
        return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    for name in ("create", "pack", "validate", "inspect", "dev"):
        command = commands.add_parser(name)
        command.add_argument("input", type=Path)
        command.add_argument("--json", action="store_true")
        if name == "create":
            command.add_argument("--web", action="store_true")
            continue
        command.add_argument("--build", type=Path, default=SDK if (SDK / "zbox-web-check.exe").exists()
                              else SDK.parent / "build-release")
        if name == "pack":
            command.add_argument("--output", required=True, type=Path)
        command.set_defaults(target=WINDOWS, host_version=None)
        if name in ("validate", "inspect"):
            command.add_argument("--target", choices=[WINDOWS, MAC], default=WINDOWS)
            command.add_argument("--host-version")
    args = parser.parse_args()
    try:
        report = run(args)
    except Issue as error:
        report = dict(error=error.info)
    except (OSError, BadZipFile, ValueError, subprocess.CalledProcessError) as error:
        report = dict(error=dict(code="sdk_error", field=str(args.input), suggestion=str(error)))
    print(json.dumps(report, ensure_ascii=args.json, indent=None if args.json else 2))
    return int("error" in report)


if __name__ == "__main__":
    sys.exit(main())
