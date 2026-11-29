import hashlib, pathlib, subprocess, sys, tempfile, time, shutil
helper, fixture = map(pathlib.Path, sys.argv[1:])
with tempfile.TemporaryDirectory(prefix='zbox-updater-') as tmp:
    root=pathlib.Path(tmp); installer=root/'setup.exe'; shutil.copy2(fixture,installer); shutil.copy2(fixture,root/'zbox-host.exe')
    sha=hashlib.sha256(installer.read_bytes()).hexdigest()
    def launch(pid, digest=sha):
        return subprocess.Popen([str(helper),'--pid',str(pid),'--installer',str(installer),'--directory',str(root),'--sha256',digest,'--bytes',str(installer.stat().st_size),'--error-file',str(root/'error.txt')])
    parent=subprocess.Popen([sys.executable,'-c','import time;time.sleep(2)'])
    update=launch(parent.pid);time.sleep(.4);assert not (root/'installed.txt').exists(), 'installer ran before parent exit'
    parent.wait();assert update.wait(timeout=15)==0;assert (root/'installed.txt').exists()
    arguments=(root/'installed.txt').read_text();assert '/RESTARTZBOX=1' in arguments and '/NORESTART' in arguments
    (root/'installed.txt').unlink();update=launch(parent.pid,'0'*64);assert update.wait(timeout=15)==1
    assert not (root/'installed.txt').exists();assert 'hash_mismatch' in (root/'error.txt').read_text()
    for _ in range(50):
        if (root/'restarted.txt').exists():break
        time.sleep(.1)
    assert (root/'restarted.txt').exists(), 'failed upgrade did not restart original host'
    time.sleep(.2)
    (root/'restarted.txt').unlink()
    # A correctly hashed non-MSI must be rejected before Windows Installer is launched.
    fake_msi=root/'update.msi';shutil.copy2(fixture,fake_msi)
    update=subprocess.Popen([str(helper),'--pid',str(parent.pid),'--installer',str(fake_msi),
                            '--directory',str(root),'--sha256',sha,'--bytes',str(fake_msi.stat().st_size),
                            '--error-file',str(root/'error.txt'),'--version','0.1.14','--msi','machine'])
    assert update.wait(timeout=15)==1
    assert 'invalid_update_msi' in (root/'error.txt').read_text()
    for _ in range(50):
        if (root/'restarted.txt').exists():break
        time.sleep(.1)
    assert (root/'restarted.txt').exists(), 'failed MSI validation did not restart original host'
    time.sleep(.2)
print('helper waits for exit, validates bytes/hash, passes restart options, and recovers on failure')
