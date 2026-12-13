import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

from codex_bridge import CodexError
from hermes_bridge import HermesBridge, bounded_history, package_environment, runtime_for


# A real owned interpreter speaks the same framed protocol as the Hermes worker.
FIXTURE = '''
import json, os, subprocess, sys, time
from pathlib import Path
for line in sys.stdin:
    req = json.loads(line)
    turn = req['turn']
    def emit(event, **fields):
        print(json.dumps(dict(event=event, turn=turn, **fields)), flush=True)
    emit('progress', stage='waiting')
    if req['prompt'] == 'block':
        child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(90)'])
        Path('child.pid').write_text(str(child.pid))
        time.sleep(90)
    if req['prompt'] == 'secret error':
        emit('error', code='secret raw tool output')
        continue
    if req['prompt'] == 'foreign frame':
        turn = 'wrong'
    text = json.dumps(dict(prompt=req['prompt'], context=req['history'], pid=os.getpid(),
                           secret=os.environ.get('BOT_TOKEN'), project=os.getcwd(),
                           unattended=os.environ.get('HERMES_SINGLE_QUERY_SESSION')))
    emit('delta', text=text)
    emit('result', text=text)
'''


class HermesTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.bin = self.root / 'Hermes with spaces' / 'bin'
        self.bin.mkdir(parents=True)
        self.launch = self.bin / 'hermes'
        self.launch.touch(mode=0o700)
        (self.bin / 'python3').symlink_to(sys.executable)
        self.project = self.root / 'project'
        self.project.mkdir()
        self.worker = self.root / 'fixture.py'
        self.worker.write_text(FIXTURE)
        self.patch = patch('hermes_bridge.HELPER', self.worker)
        self.patch.start()
        self.addCleanup(self.patch.stop)
        self.db = self.root / 'state.sqlite'

    def bridge(self, access='read-only', idle=60, timeout=3):
        b = HermesBridge(self.db, command=str(self.launch), project=str(self.project),
                         sandbox=access, idle_seconds=idle, timeout=timeout)
        self.addAsyncCleanup(b.close)
        return b

    async def test_installed_after_start_and_explicit_missing_launcher(self):
        data = self.root / 'data'
        link = data / 'dev-island' / 'hermes-agent'
        link.parent.mkdir(parents=True)
        with patch.dict(os.environ, HOME=str(self.root), XDG_DATA_HOME=str(data), PATH=str(self.bin.parent)):
            default = HermesBridge(self.db, project=str(self.project), sandbox='read-only')
            self.addAsyncCleanup(default.close)
            explicit = HermesBridge(self.db, command='hermes', project=str(self.project), sandbox='read-only')
            self.addAsyncCleanup(explicit.close)
            with self.assertRaises(CodexError):
                await default.run(1, 'before installation')
            link.symlink_to(self.bin.parent, target_is_directory=True)
            self.assertEqual(json.loads(await default.run(1, 'after installation'))['prompt'], 'after installation')
            with self.assertRaises(CodexError):
                await explicit.run(1, 'explicit PATH lookup')

    def test_official_nix_manifest_and_no_extra_shell_arguments(self):
        manifest = self.bin.parent / 'manifest.json'
        manifest.write_text(json.dumps({'repo': 'code', 'runtime': {'storePython': sys.executable}}))
        self.assertEqual(runtime_for([str(self.launch)]), (sys.executable, str(self.bin.parent)))
        self.assertEqual(package_environment(self.bin.parent), {'HERMES_INSTALL_ROOT': str(self.bin.parent / 'code')})
        (self.bin.parent / 'command-map.json').write_text(json.dumps({'env': {
            'HERMES_INSTALL_ROOT': '/package/code', 'HERMES_BUNDLED_LOCALES': '/package/i18n',
            'BOT_TOKEN': 'unrelated',
        }}))
        self.assertEqual(package_environment(self.bin.parent), {
            'HERMES_INSTALL_ROOT': '/package/code', 'HERMES_BUNDLED_LOCALES': '/package/i18n'})
        with self.assertRaises(CodexError):
            runtime_for([str(self.launch), '--unexpected'])
        with self.assertRaisesRegex(CodexError, 'unavailable'):
            runtime_for([str(self.root / 'missing')])

    async def test_prompt_through_stdin_warm_speed_context_and_idle_release(self):
        b = self.bridge(idle=.08)
        deltas, final, stages = [], [], []
        b.on_progress = stages.append
        with patch.dict(os.environ, BOT_TOKEN='private-test-sentinel'):
            first = json.loads(await b.run(1, 'ինչ կա չկա', on_delta=deltas.append, on_message=final.append))
        self.assertIsNone(first['secret'])
        self.assertEqual(first['unattended'], '1')
        self.assertEqual(first['context'], [])
        self.assertEqual(json.loads(deltas[0]['text']), first)
        self.assertEqual(final[0]['phase'], 'final_answer')
        self.assertTrue(any('receiving' in s for s in stages))
        second = json.loads(await b.run(1, 'remember?'))
        self.assertEqual(first['pid'], second['pid'])
        self.assertEqual(second['context'][0], {'role':'user','content':'ինչ կա չկա'})
        self.assertEqual(json.loads(second['context'][1]['content']), first)
        for _ in range(100):
            if b._proc is None:
                break
            await asyncio.sleep(.01)
        self.assertIsNone(b._proc)
        third = json.loads(await b.run(1, 'again'))
        self.assertNotEqual(third['pid'], second['pid'])
        self.assertEqual(third['context'][-2]['content'], 'remember?')

    async def test_reopen_while_idle_worker_is_exiting(self):
        bridge = self.bridge(idle=.01)
        started, release = asyncio.Event(), asyncio.Event()
        from hermes_bridge import terminate

        async def slow_exit(proc):
            started.set()
            await release.wait()
            await terminate(proc)

        with patch("hermes_bridge.terminate", slow_exit):
            await bridge.run(1, "first")
            await asyncio.wait_for(started.wait(), 2)
            self.assertFalse(bridge.busy)
            next_turn = asyncio.create_task(bridge.run(1, "second"))
            await asyncio.sleep(0)
            release.set()
            result = json.loads(await asyncio.wait_for(next_turn, 5))
        self.assertEqual(result["context"][0]["content"], "first")

    async def test_owner_project_scope_and_reset(self):
        b = self.bridge()
        first = json.loads(await b.run(1, 'private text'))
        second_owner = json.loads(await b.run(2, 'other user'))
        self.assertEqual(second_owner['context'], [])
        self.assertNotEqual(second_owner['pid'], first['pid'])
        await b.close()
        changed_mode = self.bridge(access='workspace-write')
        self.assertEqual(json.loads(await changed_mode.run(1, 'different permissions'))['context'], [])
        second_project = self.root / 'another'
        second_project.mkdir()
        changed_mode.set_project(1, str(second_project))
        changed = json.loads(await changed_mode.run(1, 'different project'))
        self.assertEqual(changed['context'], [])
        self.assertEqual(changed['project'], str(second_project))
        changed_mode.reset(1)
        self.assertEqual(json.loads(await changed_mode.run(1, 'new conversation'))['context'], [])

    async def test_failures_not_committed_output_is_not_exposed(self):
        b = self.bridge()
        for prompt in ('secret error', 'foreign frame'):
            with self.assertRaises(CodexError) as raised:
                await b.run(1, prompt)
            self.assertNotIn('secret raw tool output', str(raised.exception))
            self.assertIsNone(b.state(1)['thread_id'])
        self.assertEqual(json.loads(await b.run(1, 'now'))['context'], [])

    async def test_cancel_kills_descendants_and_does_not_replay(self):
        b = self.bridge()
        active = asyncio.create_task(b.run(1, 'block'))
        for _ in range(150):
            if (self.project/'child.pid').exists():
                break
            await asyncio.sleep(.01)
        child = int((self.project/'child.pid').read_text())
        with self.assertRaises(CodexError):
            await b.steer(1, 'new request')
        self.assertTrue(await b.cancel())
        with self.assertRaisesRegex(CodexError, 'cancelled'):
            await active
        stat = Path(f'/proc/{child}/stat')
        self.assertTrue(not stat.exists() or stat.read_text().rsplit(')',1)[1].split()[0] == 'Z')
        self.assertFalse(b.busy)
        self.assertIsNone(b._proc)
        self.assertEqual(json.loads(await b.run(1, 'retry explicitly'))['context'], [])

    async def test_timeout_removes_worker(self):
        b = self.bridge(timeout=.25)
        with self.assertRaisesRegex(CodexError, 'time limit'):
            await b.run(1, 'block')
        self.assertIsNone(b._proc)

    def test_history_prunes_entire_turns(self):
        entries = [dict(role=r, content=str(i)) for i in range(40) for r in ('user', 'assistant')]
        retained = bounded_history(entries)
        self.assertEqual(len(retained), 40)
        self.assertEqual(retained[0], {'role':'user','content':'20'})
