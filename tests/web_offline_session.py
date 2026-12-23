"""Run a route/storage probe and the two unmodified SDK examples in WebView2."""
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile
from web_sdk import EXAMPLES, SDK, cli


def run(executable, archives):
    hashes = [sha256(path.read_bytes()).hexdigest() for path in archives]
    result = subprocess.run([executable, *archives], stdout=subprocess.PIPE)
    sys.stdout.buffer.write(result.stdout)
    result.check_returncode()
    for archive, digest in zip(archives, hashes):
        assert sha256(archive.read_bytes()).hexdigest() == digest
        assert f"sha256={digest}".encode() in result.stdout


def main():
    source = Path(__file__).resolve().parents[1]
    executable = Path(sys.argv[1]).resolve()
    with TemporaryDirectory() as folder:
        folder = Path(folder)
        path = folder / "本地草稿.zbox"
        manifest = json.loads((source / "tests/fixtures/manifest/offline.json").read_bytes())
        manifest["id"] = "test.route-probe"
        manifest["capabilities"].append("storage.readText")
        manifest["purposes"]["storage.readText"] = "Read drafts"
        manifest["actions"] = [
            dict(id="open", title="Open", input={}, output={}, requiresUI=True, agentCallable=False),
            dict(id="roundtrip", title="Round trip", input={"text": {"description": "Draft", "required": True}},
                 output={"text": "Restored draft"}, requiresUI=True, agentCallable=False),
        ]
        with ZipFile(path, "w", ZIP_DEFLATED) as archive:
            archive.writestr("manifest.json", json.dumps(manifest))
            archive.write(source / "resources/brand.png", "icon.png")
            # A Mac checkout may use a decomposed accent for the same filename.
            archive.writestr("index.html", '<!doctype html><script src="café.js"></script>')
            archive.writestr("cafe\u0301.js", """
                if (window.toolbox?.bridgeVersion !== 1) throw new Error('missing bridge');
                toolbox.actions.register('roundtrip', async ({text}) => {
                    history.replaceState(null, '', '?draft=1#edit');
                    const settings = await toolbox.settings.get();
                    if (settings.count !== true || settings.size !== 16) throw Error('wrong setting types');
                    const path = 'drafts/current.txt';
                    await toolbox.storage.writeText(path, text);
                    return {text: await toolbox.storage.readText(path)};
                });
            """)
        run(executable, [path])
        if external := os.environ.get("ZBOX_WEB_EXAMPLES"):
            folder = Path(external).resolve()
        else:
            for name in EXAMPLES:
                cli(executable.parent, folder, "pack", SDK / "Examples" / name, "--output", folder / (name + ".zbox"))
        run(executable, [folder / (name + ".zbox") for name in EXAMPLES])


if __name__ == "__main__":
    main()
