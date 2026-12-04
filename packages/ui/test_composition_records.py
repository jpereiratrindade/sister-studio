"""Composition title updates against an isolated C++ HTTP server."""
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import unittest
from urllib.request import Request, ProxyHandler, build_opener
from urllib.error import HTTPError

# Requests are exclusively to the isolated loopback server.
urlopen = build_opener(ProxyHandler({})).open
ROOT=Path(__file__).resolve().parents[2]
class CompositionRecordsTest(unittest.TestCase):
 def test_title_persistence_conflict_and_origin(self):
  (ROOT/'var/tests').mkdir(exist_ok=True,parents=True)
  with tempfile.TemporaryDirectory(dir=ROOT/'var/tests') as temporary:
   root=Path(temporary);owner=root/'audio/generated/00000000-0000-4000-8000-000000000001';owner.mkdir(parents=True)
   (owner/'abc-123.json').write_text(json.dumps({'id':'abc-123','request':{'style':'ambient'}}))
   (owner/'abc-123.wav').write_bytes(b'preserved')
   with socket.socket() as allocation:allocation.bind(('127.0.0.1',0));port=allocation.getsockname()[1]
   env=dict(os.environ,SISTER_STUDIO_ROOT=str(ROOT),SISTER_STUDIO_LOCAL_USER_ID=owner.name)
   binary=os.environ.get('SISTER_STUDIO_TEST_SERVER',str(ROOT/'apps/audio/build/sister_audio'))
   process=subprocess.Popen([binary,'serve','--host','127.0.0.1','--port',str(port),'--web',str(ROOT/'apps/audio/web'),'--generated',str(owner.parent)],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
   def call(method='GET',payload=None,origin=None):
    headers={'Content-Type':'application/json'}
    if origin:headers['Origin']=origin
    request=Request(f'http://127.0.0.1:{port}/api/generations/abc-123',data=json.dumps(payload).encode() if payload else None,headers=headers,method=method)
    try:
     with urlopen(request,timeout=2) as response:return response.status,json.load(response)
    except HTTPError as error:
     with error:return error.code,json.load(error)
   try:
    for _ in range(100):
     try:
      status, _ = call()
      if status == 200:break
     except OSError:pass
     if process.poll() is not None:self.fail('Isolated server exited during startup')
     time.sleep(.03)
    else:self.fail('Isolated server did not become ready')
    status,value=call('PATCH',{'title':'Trilha de abertura','version':0})
    self.assertEqual(status,200);self.assertEqual(value['record_version'],1)
    self.assertEqual(call()[1]['title'],'Trilha de abertura')
    self.assertEqual(call('PATCH',{'title':'Outro','version':0})[0],409)
    self.assertEqual(call('PATCH',{'title':'x'*161,'version':1})[0],400)
    self.assertEqual(call('PATCH',{'title':'Externo','version':1},'https://example.invalid')[0],403)
    self.assertEqual((owner/'abc-123.wav').read_bytes(),b'preserved')
   finally:
    process.terminate();process.wait(timeout=5)
if __name__=='__main__':unittest.main()
