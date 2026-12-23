"""Run the real WebView2 session with a fixture or the two unmodified SDK examples."""
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile


def run(executable, archives):
    hashes = [sha256(path.read_bytes()).hexdigest() for path in archives]
    result = subprocess.run([executable, *archives], check=True, stdout=subprocess.PIPE)
    sys.stdout.buffer.write(result.stdout)
    for archive, digest in zip(archives, hashes):
        assert sha256(archive.read_bytes()).hexdigest() == digest
        assert f"sha256={digest}".encode() in result.stdout


def main():
    source = Path(__file__).resolve().parents[1]
    executable = Path(sys.argv[1]).resolve()
    with TemporaryDirectory() as folder:
        path = Path(folder) / "本地草稿.zbox"
        with ZipFile(path, "w", ZIP_DEFLATED) as archive:
            archive.write(source / "tests/fixtures/manifest/offline.json", "manifest.json")
            archive.write(source / "resources/brand.png", "icon.png")
            archive.writestr("index.html", '<!doctype html><script src="app.js"></script>')
            archive.writestr("app.js", """
                if (window.toolbox?.bridgeVersion !== 1) throw new Error('missing bridge');
                window.toolbox.getContext().then(c => document.title = c.language);
            """)
        run(executable, [path])
    if folder := os.environ.get("ZBOX_WEB_EXAMPLES"):
        run(executable, [Path(folder) / name for name in ("text-cleaner.zbox", "drafts.zbox")])


if __name__ == "__main__":
    main()
