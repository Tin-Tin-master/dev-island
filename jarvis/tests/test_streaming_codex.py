"""Owned stdio app-server fixtures; no account, network, model or audio device."""
import asyncio
import json
import os
from pathlib import Path
import shlex
import signal
import sys
import tempfile
import unittest
from unittest.mock import patch

from codex_bridge import CodexError
from streaming_codex import StreamingCodexBridge, MAX_FRAME, MAX_TEXT


SERVER = r'''
import json,os,pathlib,signal,subprocess,sys,threading,time
root=pathlib.Path.cwd(); lock=threading.Lock(); current=None; number=0
with (root/'launches.jsonl').open('a') as stream:stream.write(json.dumps({'pid':os.getpid(),'args':sys.argv[1:],'secrets':[name for name in ('BOT_TOKEN','GEMINI_API_KEY','GOOGLE_API_KEY','OPENROUTER_API_KEY') if name in os.environ]})+'\n')
def emit(value):
 with lock: print(json.dumps(value,ensure_ascii=False),flush=True)
def response(request,value):emit({'id':request['id'],'result':value})
def error(request):emit({'id':request['id'],'error':{'code':-32601,'message':'SYNTHETIC_PRIVATE_PROVIDER_ERROR'}})
def notification(method,**params):emit({'method':method,'params':params})
def item(turn,kind,id,text='',phase=None):
 value={'id':id,'type':kind}
 if kind=='agentMessage':value.update(text=text,phase=phase)
 return value
def completed(turn,status='completed',items=None):notification('turn/completed',threadId=turn['thread'],turn={'id':turn['id'],'status':status,'items':items or []})
def public(turn,id,text,phase):
 value=item(turn,'agentMessage',id,phase=phase)
 notification('item/started',threadId=turn['thread'],turnId=turn['id'],startedAtMs=1,item=value)
 for piece in (text[:3],text[3:]):notification('item/agentMessage/delta',threadId=turn['thread'],turnId=turn['id'],itemId=id,delta=piece)
 value['text']=text
 notification('item/completed',threadId=turn['thread'],turnId=turn['id'],completedAtMs=2,item=value)
 return value
def finish(turn):
 while turn['prompt'].startswith('gate') and not (root/('release-'+turn['id'])).exists():
  if turn['cancelled']:return
  time.sleep(.005)
 if turn['cancelled']:return
 final=public(turn,'final-'+turn['id'],'Готово: '+turn['prompt'],'final_answer')
 # Duplicate completed notifications must not produce duplicate public messages.
 notification('item/completed',threadId=turn['thread'],turnId=turn['id'],completedAtMs=3,item=final)
 completed(turn,'failed' if turn['prompt']=='fail' else 'completed',[final])
for line in sys.stdin:
 request=json.loads(line)
 if 'id' not in request:continue
 with (root/'requests.jsonl').open('a') as stream:stream.write(json.dumps(request,ensure_ascii=False)+'\n')
 method=request.get('method'); params=request.get('params',{})
 if method=='initialize':response(request,{'userAgent':'offline-codex-fixture','codexHome':str(root),'platformOs':'linux','platformFamily':'unix'})
 elif method in ('thread/start','thread/resume'):
  if method=='thread/resume' and (root/'reject-resume').exists():error(request);continue
  thread=params.get('threadId','thread-one')
  model=params.get('model','default-model')
  policy={'read-only':'readOnly','workspace-write':'workspaceWrite','danger-full-access':'dangerFullAccess'}[params['sandbox']]
  status='active' if (root/'active-saved-thread').exists() else 'idle'
  thread_value={'id':thread,'cliVersion':'0.172.0-alpha.2','createdAt':0,'cwd':str(root),'ephemeral':False,'modelProvider':'openai','preview':'','projectId':None,'sessionId':'fixture-session','source':'appServer','status':{'type':status},'turns':[],'updatedAt':0}
  if status=='active':thread_value['status']['activeFlags']=[]
  value={'thread':thread_value,'model':model,'modelProvider':'openai','cwd':str(root),'sandbox':{'type':policy},'approvalPolicy':'never','approvalsReviewer':'user'}
  if (root/'replace-model').exists():value['model']='unselected-alternate'
  if (root/'replace-policy').exists():value['sandbox']={'type':'dangerFullAccess'}
  response(request,value)
 elif method=='model/list':
  if (root/'hold-catalog').exists():continue
  rows=[]
  for model,effort in [('default-model','low'),('chosen-model','high')]:rows.append({'id':model,'model':model,'defaultReasoningEffort':effort,'displayName':model,'description':'offline fixture','hidden':False,'isDefault':model=='default-model','supportedReasoningEfforts':[{'reasoningEffort':effort,'description':'supported effort'}]})
  response(request,{'data':rows,'nextCursor':None})
 elif method=='turn/start':
  number+=1
  prompt=params['input'][0]['text']; current={'id':'turn-'+str(number),'thread':params['threadId'],'prompt':prompt,'cancelled':False}
  turn=current
  if prompt in ('gate-retry','provider-failed','provider-unauthorized'):
   details={'message':'SYNTHETIC_PRIVATE_AUTH_DETAILS','codexErrorInfo':'unauthorized'}
   if prompt=='provider-failed':
    notification('turn/completed',threadId=turn['thread'],turn={'id':turn['id'],'status':'failed','items':[],'error':details})
   else:
    for _ in range(2):notification('error',threadId=turn['thread'],turnId=turn['id'],willRetry=prompt=='gate-retry',error=details)
  if number==2 and (root/'stale-before-ack').exists():
   stale={**turn,'id':'turn-1'}
   notification('turn/started',threadId=turn['thread'],turn={'id':stale['id'],'status':'inProgress','items':[]})
   public(stale,'stale-progress','OLD_TASK_PROGRESS','commentary')
  response(request,{'turn':{'id':turn['id'],'status':'inProgress','items':[]}})
  notification('turn/started',threadId=turn['thread'],turn={'id':turn['id'],'status':'inProgress','items':[]})
  if prompt=='crash':os._exit(4)
  if prompt=='malformed':print('invalid-json SYNTHETIC_PRIVATE_PROVIDER_ERROR',flush=True);continue
  if prompt=='oversized':print('x'*(1024*1024+100),flush=True);continue
  if prompt=='too-many-items':
   for n in range(130):notification('item/started',threadId=turn['thread'],turnId=turn['id'],startedAtMs=1,item=item(turn,'agentMessage','many-'+str(n),phase='commentary'))
   continue
  if prompt=='too-much-text':public(turn,'long','x'*(256*1024+1),'commentary');continue
  # Neither private content nor another thread/turn's public text is eligible.
  notification('item/started',threadId=turn['thread'],turnId=turn['id'],startedAtMs=1,item={'id':'reason','type':'reasoning','summary':['PRIVATE_REASONING']})
  notification('item/agentMessage/delta',threadId=turn['thread'],turnId=turn['id'],itemId='reason',delta='PRIVATE_REASONING')
  notification('item/reasoning/summaryTextDelta',threadId=turn['thread'],turnId=turn['id'],itemId='reason',delta='PRIVATE_REASONING')
  notification('item/commandExecution/outputDelta',threadId=turn['thread'],turnId=turn['id'],itemId='tool',delta='PRIVATE_TOOL_OUTPUT')
  notification('item/agentMessage/delta',threadId='wrong-thread',turnId=turn['id'],itemId='wrong',delta='WRONG_THREAD')
  notification('item/agentMessage/delta',threadId=turn['thread'],turnId='wrong-turn',itemId='wrong',delta='WRONG_TURN')
  public(turn,'progress-'+turn['id'],'Работаю.','commentary')
  (root/('started-'+turn['id'])).touch()
  if prompt=='child':
   child=subprocess.Popen([sys.executable,'-c',"import pathlib,time;time.sleep(3);pathlib.Path('orphan-tail').touch();time.sleep(30)"])
   (root/'child-pid').write_text(str(child.pid))
   continue
  threading.Thread(target=finish,args=(turn,),daemon=True).start()
 elif method=='turn/steer':
  if (root/'unsupported-steer').exists():error(request);continue
  if current is None or params.get('expectedTurnId')!=current['id'] or params.get('threadId')!=current['thread']:error(request);continue
  response(request,{'turnId':current['id']})
  public(current,'steer-'+current['id'],'Уточнение принято.','commentary')
 elif method=='turn/interrupt':
  response(request,{})
  if current is not None and not (root/'ignore-interrupt').exists():
   current['cancelled']=True
   if (root/'complete-on-interrupt').exists():
    final=public(current,'cancelled-final','UNVERIFIED_DONE','final_answer')
    completed(current,'completed',[final])
   else:completed(current,'interrupted')
 else:error(request)
'''


class StreamingCodexTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.script = self.root / "offline server.py"
        self.script.write_text(SERVER)
        self.bridge = self.make_bridge()

    def make_bridge(self, **options):
        return StreamingCodexBridge(self.root / "state.sqlite3",
            command=shlex.join([sys.executable, str(self.script)]), project=str(self.root),
            timeout=10, rpc_timeout=2, **options)

    async def asyncTearDown(self):
        await self.bridge.close()

    def requests(self, method=None):
        path = self.root / "requests.jsonl"
        values = [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []
        return [v for v in values if method is None or v["method"] == method]

    def launches(self):
        path = self.root / "launches.jsonl"
        return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []

    async def until(self, predicate, seconds=4):
        deadline = asyncio.get_running_loop().time() + seconds
        while not predicate():
            if asyncio.get_running_loop().time() >= deadline:
                self.fail("The owned protocol fixture did not reach its gate")
            await asyncio.sleep(.005)

    def release(self, turn="turn-1"):
        (self.root / ("release-" + turn)).touch()

    async def started(self, turn="turn-1"):
        await self.until(lambda: (self.root / ("started-" + turn)).exists()
                         and self.bridge._active is not None and self.bridge._active["turn"] == turn)

    async def test_public_text_arrives_before_completed_task_and_one_server_reuses_thread(self):
        deltas, messages = [], []
        task = asyncio.create_task(self.bridge.run(7, "gate-first", on_delta=deltas.append, on_message=messages.append))
        await self.until(lambda: len(messages) == 1)
        self.assertFalse(task.done())
        self.assertTrue(self.bridge.busy)
        self.assertEqual(messages[0]["text"], "Работаю.")
        self.assertEqual(messages[0]["phase"], "commentary")
        self.assertEqual("".join(d["text"] for d in deltas), "Работаю.")
        self.release()
        self.assertEqual(await task, "Готово: gate-first")
        self.assertEqual(len(messages), 2)
        self.assertEqual(messages[-1]["phase"], "final_answer")
        self.assertEqual({d["turnId"] for d in deltas}, {"turn-1"})
        self.assertEqual({d["generation"] for d in deltas}, {1})
        self.assertNotIn("PRIVATE", json.dumps(messages + deltas))
        self.assertNotIn("WRONG", json.dumps(messages + deltas))
        self.assertEqual(await self.bridge.run(7, "second"), "Готово: second")
        self.assertEqual(len(self.launches()), 1)
        self.assertEqual(len(self.requests("thread/start")), 1)
        self.assertEqual(len(self.requests("thread/resume")), 0)
        self.assertEqual(len(self.requests("turn/start")), 2)
        self.assertEqual(self.bridge.state(7)["thread_id"], "thread-one")
        for request in self.requests("turn/start"):
            self.assertEqual(request["params"]["effort"], "low")
            self.assertNotIn("model", request["params"])
            self.assertNotIn("serviceTier", request["params"])

    async def test_selected_model_and_unsupported_effort_are_preserved(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(model="chosen-model")
        await self.bridge.run(7, "first")
        await self.bridge.run(7, "second")
        self.assertEqual(self.requests("thread/start")[0]["params"]["model"], "chosen-model")
        for request in self.requests("turn/start"):
            self.assertEqual(request["params"]["model"], "chosen-model")
            self.assertNotIn("effort", request["params"])
            self.assertNotIn("modelProvider", request["params"])

    async def test_progress_distinguishes_acknowledgement_retry_and_public_reply(self):
        stages = []
        self.bridge.on_progress = stages.append
        task = asyncio.create_task(self.bridge.run(7, "gate-retry"))
        try:
            await self.started()
            await self.until(lambda: any("reply text" in stage for stage in stages))
            self.assertFalse(task.done())
            self.assertEqual(stages, ["Connecting to Codex app-server…", "Opening the Codex conversation…",
                                      "Waiting for Codex to accept the turn…",
                                      "Codex accepted the turn. Waiting for its reply…",
                                      "Codex is retrying this turn…", "Receiving Codex reply text…"])
        finally:
            self.release()
            await task
        self.assertEqual(len(self.requests("turn/start")), 1)
        self.assertNotIn("PRIVATE", " ".join(stages))

    async def test_provider_failure_before_start_ack_is_classified_without_private_details(self):
        for prompt in ("provider-failed", "provider-unauthorized"):
            with self.subTest(prompt=prompt):
                with self.assertRaisesRegex(CodexError, "(?i)(authenticat|login|sign.in)") as error:
                    await self.bridge.run(7, prompt)
                self.assertNotIn("SYNTHETIC_PRIVATE", str(error.exception))
        self.assertEqual(len(self.requests("turn/start")), 2)

    async def test_early_cli_exit_reports_safe_startup_reason(self):
        self.script.write_text("import sys\nprint('Error: unauthorized SYNTHETIC_PRIVATE', file=sys.stderr)\nsys.exit(1)")
        with self.assertRaisesRegex(CodexError, "(?i)(login|authenticat|sign.in)") as error:
            await self.bridge.run(7, "not-accepted")
        self.assertNotIn("SYNTHETIC_PRIVATE", str(error.exception))
        self.assertIsNone(self.bridge._proc)
        self.assertIsNone(self.bridge._startup_stderr)

    async def test_idle_server_is_released_then_explicit_next_turn_resumes_the_same_thread(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(idle_seconds=.1)
        await self.bridge.run(7, "first")
        await self.bridge.run(7, "second")
        self.assertEqual(len(self.launches()), 1)
        thread = self.bridge.state(7)["thread_id"]
        await self.until(lambda: self.bridge._proc is None)
        self.assertFalse(self.bridge.busy)
        self.assertEqual(self.bridge.state(7)["thread_id"], thread)
        self.assertEqual(len(self.requests("turn/start")), 2)
        self.assertEqual(await self.bridge.run(7, "explicit-next"), "Готово: explicit-next")
        self.assertEqual(len(self.launches()), 2)
        self.assertEqual(self.requests("thread/resume")[0]["params"]["threadId"], thread)
        self.assertEqual(self.bridge.state(7)["thread_id"], thread)

    async def test_new_gated_turn_cancels_idle_deadline_and_cannot_be_killed_by_stale_expiry(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(idle_seconds=.1)
        await self.bridge.run(7, "first")
        process, generation = self.bridge._proc, self.bridge._generation
        task = asyncio.create_task(self.bridge.run(7, "gate-work"))
        await self.started("turn-2")
        expiry = asyncio.create_task(self.bridge._expire_idle(process, generation))
        await asyncio.sleep(.15)
        self.assertTrue(self.bridge.busy)
        self.assertIs(self.bridge._proc, process)
        self.assertIsNone(process.returncode)
        self.assertTrue(await self.bridge.steer(7, "still working"))
        self.release("turn-2")
        await task
        await expiry
        self.assertIs(self.bridge._proc, process)
        self.assertEqual(len(self.launches()), 1)

    async def test_whole_service_close_cancels_idle_handle_and_never_reconnects(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(idle_seconds=.05)
        await self.bridge.run(7, "normal")
        self.assertIsNotNone(self.bridge._idle_handle)
        await self.bridge.close()
        await asyncio.sleep(.08)
        self.assertIsNone(self.bridge._idle_handle)
        self.assertIsNone(self.bridge._proc)
        self.assertEqual(len(self.launches()), 1)

    async def test_stale_pre_ack_events_cannot_bind_or_speak_under_the_next_generation(self):
        await self.bridge.run(7, "first")
        (self.root / "stale-before-ack").touch()
        messages, deltas = [], []
        self.assertEqual(await self.bridge.run(7, "second", on_delta=deltas.append, on_message=messages.append), "Готово: second")
        self.assertEqual({d["turnId"] for d in messages + deltas}, {"turn-2"})
        self.assertEqual({d["generation"] for d in messages + deltas}, {2})
        self.assertNotIn("OLD_TASK_PROGRESS", json.dumps(messages + deltas))

    async def test_slow_optional_catalog_does_not_hold_the_real_turn_or_change_effort(self):
        (self.root / "hold-catalog").touch()
        with patch("streaming_codex.CATALOG_TIMEOUT", .05):
            self.assertEqual(await asyncio.wait_for(self.bridge.run(7, "normal"), 2), "Готово: normal")
        self.assertNotIn("effort", self.requests("turn/start")[0]["params"])
        self.assertEqual(self.bridge._pending, {})
        self.assertEqual(len(self.requests("model/list")), 1)

    async def test_timeout_and_caller_cancel_during_spawn_leave_no_late_server_before_retry(self):
        original = asyncio.create_subprocess_exec
        entered, release = asyncio.Event(), asyncio.Event()
        async def delayed(*args, **kwargs):
            entered.set()
            await release.wait()
            return await original(*args, **kwargs)
        with patch("streaming_codex.asyncio.create_subprocess_exec", delayed):
            self.bridge.timeout = .1
            with self.assertRaisesRegex(CodexError, "timed out"):
                await self.bridge.run(7, "not-started")
            self.assertIsNone(self.bridge._spawn_task)
            self.assertIsNone(self.bridge._proc)
            self.bridge.timeout = 10
            entered.clear()
            task = asyncio.create_task(self.bridge.run(7, "caller-cancelled"))
            await entered.wait()
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task
            self.assertIsNone(self.bridge._spawn_task)
            self.assertIsNone(self.bridge._proc)
            release.set()
        self.assertEqual(self.launches(), [])
        self.assertEqual(await self.bridge.run(7, "explicit-retry"), "Готово: explicit-retry")
        self.assertEqual(len(self.launches()), 1)
        self.assertEqual(len(self.requests("turn/start")), 1)

    async def test_saved_thread_is_resumed_and_failed_resume_is_not_replaced(self):
        self.bridge._save(7, thread_id="saved-thread")
        (self.root / "reject-resume").touch()
        with self.assertRaises(CodexError):
            await self.bridge.run(7, "not-replayed")
        self.assertEqual(self.bridge.state(7)["thread_id"], "saved-thread")
        self.assertEqual(len(self.requests("thread/resume")), 1)
        self.assertEqual(self.requests("thread/start"), [])
        self.assertEqual(self.requests("turn/start"), [])
        (self.root / "reject-resume").unlink()
        self.assertEqual(await self.bridge.run(7, "explicit-new-request"), "Готово: explicit-new-request")
        self.assertEqual(self.bridge.state(7)["thread_id"], "saved-thread")
        self.assertEqual(len(self.requests("thread/resume")), 2)

    async def test_server_cannot_substitute_model_or_expand_access_before_start(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(model="chosen-model", sandbox="read-only")
        for name in ("replace-model", "replace-policy", "active-saved-thread"):
            with self.subTest(name=name):
                marker = self.root / name
                marker.touch()
                try:
                    with self.assertRaises(CodexError):
                        await self.bridge.run(7, "must-not-start")
                    self.assertEqual(self.requests("turn/start"), [])
                finally:
                    marker.unlink()

    async def test_steer_uses_expected_active_turn_without_starting_another(self):
        task = asyncio.create_task(self.bridge.run(7, "gate-work"))
        await self.started()
        self.assertTrue(await self.bridge.steer(7, "сделай иначе"))
        self.assertFalse(task.done())
        request = self.requests("turn/steer")[0]["params"]
        self.assertEqual(request, {"threadId": "thread-one", "expectedTurnId": "turn-1",
                                   "input": [{"type": "text", "text": "сделай иначе", "text_elements": []}]})
        self.assertEqual(len(self.requests("turn/start")), 1)
        with self.assertRaises(CodexError):
            await self.bridge.steer(8, "wrong conversation")
        with self.assertRaises(CodexError):
            await self.bridge.run(7, "overlapping turn")
        self.release()
        await task
        with self.assertRaises(CodexError):
            await self.bridge.steer(7, "already ended")

    async def test_unsupported_steer_does_not_replay_or_restart_current_task(self):
        (self.root / "unsupported-steer").touch()
        task = asyncio.create_task(self.bridge.run(7, "gate-work"))
        await self.started()
        with self.assertRaisesRegex(CodexError, "not restarted"):
            await self.bridge.steer(7, "follow-up")
        self.assertFalse(task.done())
        self.assertEqual(len(self.requests("turn/start")), 1)
        self.release()
        self.assertEqual(await task, "Готово: gate-work")

    async def test_failed_turn_never_returns_provisional_final_and_next_turn_reuses_server(self):
        messages = []
        with self.assertRaises(CodexError):
            await self.bridge.run(7, "fail", on_message=messages.append)
        self.assertEqual(messages[-1]["phase"], "final_answer")
        self.assertFalse(self.bridge.busy)
        self.assertEqual(await self.bridge.run(7, "second"), "Готово: second")
        self.assertEqual(len(self.launches()), 1)

    async def test_server_eof_fails_once_and_new_explicit_request_resumes_saved_thread(self):
        with self.assertRaisesRegex(CodexError, "not replayed"):
            await self.bridge.run(7, "crash")
        self.assertEqual(len(self.requests("turn/start")), 1)
        self.assertEqual(await self.bridge.run(7, "new-user-request"), "Готово: new-user-request")
        self.assertEqual(len(self.launches()), 2)
        self.assertEqual(len(self.requests("thread/resume")), 1)
        prompts = [r["params"]["input"][0]["text"] for r in self.requests("turn/start")]
        self.assertEqual(prompts, ["crash", "new-user-request"])

    async def test_cancel_interrupts_same_turn_and_close_reaps_idle_server(self):
        task = asyncio.create_task(self.bridge.run(7, "gate-work"))
        await self.started()
        self.assertTrue(await self.bridge.cancel())
        with self.assertRaisesRegex(CodexError, "cancelled"):
            await task
        self.assertEqual(self.requests("turn/interrupt")[0]["params"],
                         {"threadId": "thread-one", "turnId": "turn-1"})
        self.assertEqual(await self.bridge.run(7, "after-cancel"), "Готово: after-cancel")
        self.assertEqual(len(self.launches()), 1)
        process = self.bridge._proc
        await self.bridge.close()
        self.assertIsNotNone(process.returncode)
        self.assertIsNone(self.bridge._proc)
        self.assertFalse(await self.bridge.cancel())

    async def test_accepted_cancel_cannot_return_a_late_completed_success(self):
        (self.root / "complete-on-interrupt").touch()
        task = asyncio.create_task(self.bridge.run(7, "gate-work"))
        await self.started()
        self.assertTrue(await self.bridge.cancel())
        with self.assertRaisesRegex(CodexError, "cancelled"):
            await task

    async def test_unacknowledged_interrupt_reaps_owned_server_and_descendants(self):
        (self.root / "ignore-interrupt").touch()
        task = asyncio.create_task(self.bridge.run(7, "child"))
        await self.until(lambda: (self.root / "child-pid").exists())
        pid = int((self.root / "child-pid").read_text())
        self.assertTrue(await self.bridge.cancel())
        with self.assertRaises(CodexError):
            await task
        self.assertIsNone(self.bridge._proc)
        stat = Path(f"/proc/{pid}/stat")
        if stat.exists():
            self.assertEqual(stat.read_text().split(")", 1)[1].split()[0], "Z")
        self.assertFalse((self.root / "orphan-tail").exists())

    async def test_protocol_and_text_bounds_fail_without_echoing_private_error(self):
        for prompt in ("malformed", "oversized", "too-many-items", "too-much-text"):
            with self.subTest(prompt=prompt):
                with self.assertRaises(CodexError) as error:
                    await self.bridge.run(7, prompt)
                self.assertNotIn("SYNTHETIC_PRIVATE", str(error.exception))
                self.assertIsNone(self.bridge._proc)
                self.assertFalse(self.bridge.busy)

    async def test_audio_callback_failure_does_not_block_computer_task(self):
        def broken(_event):
            raise RuntimeError("synthetic callback failure")
        self.bridge.on_progress = broken
        self.assertEqual(await self.bridge.run(7, "normal", on_delta=broken, on_message=broken), "Готово: normal")

    async def test_reasoning_can_be_left_unchanged_without_catalog_or_paid_tier(self):
        await self.bridge.close()
        self.bridge = self.make_bridge(fast_reasoning=False)
        await self.bridge.run(7, "normal")
        self.assertEqual(self.requests("model/list"), [])
        params = self.requests("turn/start")[0]["params"]
        self.assertNotIn("effort", params)
        self.assertNotIn("serviceTier", params)

    async def test_timeout_kills_owned_server_without_replaying_turn(self):
        self.bridge.timeout = .3
        with self.assertRaisesRegex(CodexError, "timed out"):
            await self.bridge.run(7, "gate-timeout")
        self.assertIsNone(self.bridge._proc)
        self.assertEqual(len(self.requests("turn/start")), 1)
        self.assertFalse(self.bridge.busy)

    async def test_parent_death_reaps_the_persistent_idle_app_server(self):
        launcher = self.root / "parent.py"
        module_path = str(Path(__file__).resolve().parents[1])
        launcher.write_text(
            "import asyncio,json,os,pathlib,sys\n"
            "sys.path.insert(0," + repr(module_path) + ")\n"
            "from streaming_codex import StreamingCodexBridge\n"
            "async def main():\n"
            " bridge=StreamingCodexBridge('parent-state.db',command="
            + repr(shlex.join([sys.executable, str(self.script)])) + ",project=" + repr(str(self.root)) + ")\n"
            " await bridge.run(7,'normal')\n"
            " pathlib.Path('parent-ready').touch()\n"
            " while not pathlib.Path('kill-parent').exists():await asyncio.sleep(.01)\n"
            " os._exit(0)\n"
            "asyncio.run(main())\n")
        process = await asyncio.create_subprocess_exec(sys.executable, str(launcher), cwd=self.root,
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
        try:
            await self.until(lambda: (self.root / "parent-ready").exists())
            pid = self.launches()[0]["pid"]
            (self.root / "kill-parent").touch()
            await asyncio.wait_for(process.wait(), 3)
            def stopped():
                stat = Path(f"/proc/{pid}/stat")
                try:
                    return stat.read_text().split(")", 1)[1].split()[0] == "Z"
                except FileNotFoundError:
                    return True
            await self.until(stopped)
            self.assertEqual(process.returncode, 0)
        finally:
            if process.returncode is None:
                process.kill()
                await process.wait()

    async def test_credentials_are_not_inherited_and_prompt_is_not_in_command_arguments(self):
        with patch.dict(os.environ, {name: "SYNTHETIC_CREDENTIAL" for name in
                                     ("BOT_TOKEN", "GEMINI_API_KEY", "GOOGLE_API_KEY", "OPENROUTER_API_KEY")}):
            self.assertEqual(await self.bridge.run(7, "private-user-prompt"), "Готово: private-user-prompt")
        launch = self.launches()[0]
        self.assertEqual(launch["secrets"], [])
        self.assertNotIn("private-user-prompt", json.dumps(launch))
        self.assertEqual(launch["args"][-1], "app-server")
        self.assertIn('sandbox_mode="workspace-write"', launch["args"])


if __name__ == "__main__":
    unittest.main()
