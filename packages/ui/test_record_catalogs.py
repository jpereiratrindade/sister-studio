"""Real C++ catalogs with private synthetic records; no production data or render."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
BIN=Path(os.environ.get('SISTER_STUDIO_CATALOG_BIN_DIR',ROOT/'apps/audio/build'))
OWNER='00000000-0000-4000-8000-000000000001'
OTHER='00000000-0000-4000-8000-000000000002'
RECORD='00000000-0000-4000-8000-000000000003'
class CatalogTests(unittest.TestCase):
 def setUp(self):
  (ROOT/'var/tests').mkdir(parents=True,exist_ok=True)
  self.tmp=tempfile.TemporaryDirectory(dir=ROOT/'var/tests');self.addCleanup(self.tmp.cleanup)
  self.root=Path(self.tmp.name);self.owner=self.root/OWNER
  (self.owner/'assets').mkdir(parents=True);(self.owner/'output').mkdir()
  self.config={'format':{'width':1920,'height':1080,'fps':30},'scenes':[]}
  (self.owner/'project.json').write_text(json.dumps(self.config))
 def invoke(self,tool,*args,payload=None,ok=True):
  result=subprocess.run([str(BIN/tool),str(self.root),OWNER,*args],input=json.dumps(payload or {}),capture_output=True,text=True,check=False)
  data=json.loads(result.stdout)
  self.assertEqual(result.returncode,0 if ok else 1,data)
  return data
 def video(self,action,key=None,payload=None,ok=True):
  return self.invoke('sister_video_records',action,*([key] if key else []),payload=payload,ok=ok)
 def test_project_copy_is_independent_and_versioned(self):
  original=(self.owner/'project.json').read_bytes()
  first=self.video('create',payload={'title':'Primeiro projeto'})
  source=self.owner/'projects'/first['id'];(source/'assets/frame.png').write_bytes(b'frame')
  copy=self.video('duplicate',first['id'],{'title':'Outra montagem'})
  target=self.owner/'projects'/copy['id']
  (source/'assets/frame.png').write_bytes(b'changed')
  self.assertEqual((target/'assets/frame.png').read_bytes(),b'frame')
  self.assertEqual((self.owner/'project.json').read_bytes(),original)
  self.assertEqual(len(self.video('list')['records']),3)
  updated=self.video('rename',first['id'],{'title':'Renomeado','version':1})
  self.assertEqual(updated['version'],2)
  self.assertEqual(self.video('rename',first['id'],{'title':'Obsoleto','version':1},ok=False)['status'],409)
  self.assertEqual(self.video('resolve',first['id'])['id'],first['id'])
  self.video('delete',copy['id'],{'version':1})
  self.assertFalse(target.exists());self.assertEqual(self.video('resolve')['id'],'legacy')
 def test_empty_project_save_and_invalid_input_preserve_source(self):
  record=self.video('create',payload={'title':'Em criação'})
  self.video('save',record['id'],self.config)
  invalid={**self.config,'format':{'width':-2,'height':1080,'fps':30}}
  self.video('save',record['id'],invalid,ok=False)
  self.assertEqual(self.video('resolve',record['id'])['id'],record['id'])
  self.video('open','../../outside',ok=False)
  self.video('create',payload={'title':'x'*161},ok=False)
  self.video('delete','legacy',{'version':0},ok=False)
  self.assertEqual((self.owner/'projects'/record['id']/'record.json').stat().st_mode&0o777,0o600)
 def test_duplicate_refuses_symlink_media(self):
  (self.owner/'assets/secret').symlink_to('/etc/passwd')
  self.video('duplicate','legacy',{'title':'Cópia'},ok=False)
  self.assertEqual(list((self.owner/'projects').iterdir()),[])
 def test_labels_conflict_and_owner_scope(self):
  (self.owner/(RECORD+'.wav')).write_bytes(b'private media')
  value=self.invoke('sister_record_labels','generation','rename',RECORD,payload={'title':'Abertura','version':0})
  self.assertEqual(value['version'],1)
  found=self.invoke('sister_record_labels','generation','list')
  self.assertEqual(found[RECORD]['title'],'Abertura')
  self.assertEqual(self.invoke('sister_record_labels','generation','rename',RECORD,payload={'title':'Outro','version':0},ok=False)['status'],409)
  result=subprocess.run([str(BIN/'sister_record_labels'),str(self.root),OTHER,'generation','list'],capture_output=True,text=True)
  self.assertEqual(json.loads(result.stdout),{})
  self.assertEqual((self.owner/(RECORD+'.wav')).read_bytes(),b'private media')
  job=self.owner/RECORD;job.mkdir();(job/'state').write_text('completed')
  self.invoke('sister_record_labels','transcription','rename',RECORD,payload={'title':'Reunião','version':0})
  self.assertEqual(self.invoke('sister_record_labels','transcription','list')[RECORD]['title'],'Reunião')
if __name__=='__main__':unittest.main()
