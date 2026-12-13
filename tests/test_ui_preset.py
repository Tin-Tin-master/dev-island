import json,pathlib,subprocess,sys,tempfile
binary=sys.argv[1]
with tempfile.TemporaryDirectory() as folder:
    root=pathlib.Path(folder);items=root/'items.json';settings=root/'settings.json'
    original=b'{"schemaVersion":1,"settings":{"theme":"light","accent":"blue","expandedWidth":800,"animationsEnabled":false,"floatingMotion":"instant"}}\n'
    settings.write_bytes(original)
    def run(*args):return subprocess.run([binary,'--config',str(items),*args],capture_output=True,text=True,timeout=15)
    r=run('--ui-preset','coucou');assert r.returncode==0,r.stderr
    saved=json.loads(settings.read_bytes())['settings'];assert saved['interfaceStyle']=='coucou' and saved['motionProfile']=='coucou' and saved['animationsEnabled']
    assert saved['theme']=='light' and saved['accent']=='blue' and saved['expandedWidth']==800
    assert (root/'settings.json.before-v0301.bak').read_bytes()==original
    r=run('--ui-preset','classic');assert r.returncode==0,r.stderr
    saved=json.loads(settings.read_bytes())['settings'];assert saved['interfaceStyle']=='classic' and saved['motionProfile']=='classic'
    before=settings.read_bytes()
    for flags in [('--ui-preset','other'),('--ui-preset','coucou','--inspect-panels'),('--ui-preset','coucou','--dry-run')]:
        r=run(*flags);assert r.returncode==2,(flags,r.stderr);assert settings.read_bytes()==before
    assert not items.exists()
print('UI presets preserve workspace settings, exact backup and reject mixed actions.')
