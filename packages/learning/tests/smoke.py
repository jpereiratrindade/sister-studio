#!/usr/bin/env python3
"""Offline integration smoke. Requires port 18015 free; optional real XLSX."""
import io, json, os, pathlib, subprocess, sys, tempfile, time, urllib.request, urllib.error, wave, zipfile
BASE='http://127.0.0.1:18015'

def call(path, payload=None, expected=200, *, origin=True):
    if payload is not None:
        if not isinstance(payload, bytes): payload=json.dumps(payload).encode()
        headers={'Origin':BASE,'X-Sister-Learning':'1'} if origin else {}
    else: headers={}
    req=urllib.request.Request(BASE+path,data=payload,headers=headers)
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req,timeout=5) as r: status,body=r.status,r.read()
    except urllib.error.HTTPError as e: status,body=e.code,e.read()
    assert status==expected,(path,status,body[:300]); return body

def api(*args,**kw): return json.loads(call(*args,**kw))

def fixture():
    from xml.sax.saxutils import escape
    def sheet(rows):
        return '<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>'+''.join('<row>'+''.join(f'<c r="{chr(65+i)}{n}" t="inlineStr"><is><t>{escape(v)}</t></is></c>' for i,v in enumerate(row))+'</row>' for n,row in enumerate(rows,1))+'</sheetData></worksheet>'
    b=io.BytesIO()
    with zipfile.ZipFile(b,'w') as z:
        z.writestr('xl/workbook.xml','<workbook xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><sheets><sheet name="Banco de vocabulário" r:id="rId1"/><sheet name="Gramática e frases" r:id="rId2"/></sheets></workbook>')
        z.writestr('xl/_rels/workbook.xml.rels','<Relationships><Relationship Id="rId1" Target="worksheets/sheet1.xml"/><Relationship Id="rId2" Target="worksheets/sheet2.xml"/></Relationships>')
        z.writestr('xl/worksheets/sheet1.xml',sheet([['Hanzi','Pinyin','Português','Exemplo em mandarim','Tradução do exemplo','Lista','Relacionado às aulas','Meu progresso'],['爱','ài','amar','我爱你。','Eu te amo.','HSK 2.0 e 3.0','Sim','Sei']]))
        z.writestr('xl/worksheets/sheet2.xml',sheet([['Tema','Estrutura','Exemplo em mandarim','Pinyin da frase','Tradução','Observação'],['Localização','Sujeito + 在 + lugar','我在学校。','Wǒ zài xuéxiào.','Estou na escola.','Nota']]))
    return b.getvalue()

def test(binary,web,xlsx):
    with tempfile.TemporaryDirectory() as d:
        proc=subprocess.Popen([binary,d,web],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        try:
            for _ in range(50):
                if proc.poll() is not None: raise RuntimeError(proc.stderr.read().decode())
                try:
                    if api('/api/health')['module']=='learning': break
                except (OSError,AssertionError): time.sleep(.1)
            else: raise RuntimeError('health indisponível')
            assert b'Sister-Studio' in call('/')
            assert api('/api/state')['entries']==[]
            payload=pathlib.Path(xlsx).read_bytes() if xlsx else fixture()
            expected=485 if xlsx else 2
            r=api('/api/import',payload);assert r=={'added':expected,'updated':0},r
            s=api('/api/state'); es=s['entries']; assert len(es)==expected
            if xlsx:
                assert sum(e['kind']=='word' for e in es)==457
                assert sum(e['kind']=='grammar' for e in es)==28
                assert sum(e['source_progress']=='Sei' for e in es)==3
            e=next(e for e in es if e['hanzi']=='爱'); assert e['pinyin']=='ài' and e['source_progress']=='Sei'; id=e['id']
            assert s['progress']==[] # source label is not a modality assessment
            p=api('/api/rate',{'id':id,'mode':'pinyin_pt','rating':2});assert p['attempts']==1 and p['streak']==1 and p['correct']==1
            assert api('/api/rate',{'id':id,'mode':'pt_pinyin','rating':0})['correct']==0
            r=api('/api/import',payload);assert r=={'added':0,'updated':expected}
            s=api('/api/state');assert len(s['progress'])==2 and next(e for e in s['entries'] if e['hanzi']=='爱')['id']==id
            api('/api/import',b'invalid',400);assert len(api('/api/state')['entries'])==expected
            api('/api/rate',{'id':id,'mode':'pinyin_pt','rating':2},403,origin=False)
            e['pt']='amar; gostar';api('/api/entry',e);assert next(e for e in api('/api/state')['entries'] if e['id']==id)['pt']=='amar; gostar'
            b=io.BytesIO()
            with wave.open(b,'wb') as w: w.setnchannels(1);w.setsampwidth(2);w.setframerate(8000);w.writeframes(b'\0\0'*80)
            wav=b.getvalue();api(f'/api/audio/{id}',wav);assert call(f'/api/audio/{id}')==wav
            backup=api('/api/backup');assert len(backup['audio'])==1
            broken=dict(backup);broken['progress']=[{'id':999999,'mode':'pinyin_pt','attempts':1,'correct':1,'streak':1,'due':1,'last':1}]
            api('/api/restore',broken,400);assert call(f'/api/audio/{id}')==wav and len(api('/api/state')['entries'])==expected
            api('/api/restore',backup);assert call(f'/api/audio/{id}')==wav and len(api('/api/state')['progress'])==2
            proc.terminate();proc.wait(timeout=5)
            proc=subprocess.Popen([binary,d,web],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
            for _ in range(50):
                try: s=api('/api/state');break
                except OSError:time.sleep(.1)
            else:raise RuntimeError('reinício indisponível')
            assert len(s['entries'])==expected and len(s['progress'])==2
            assert call(f'/api/audio/{id}')==wav
            print(f'PASS: {expected} registros; Unicode, importação repetida, histórico por modalidade, edição, backup/restauração, rollback, áudio, reinício, origem HTTP.')
        finally:
            if proc.poll() is None: proc.terminate();proc.wait(timeout=5)
if __name__=='__main__':test(sys.argv[1],sys.argv[2],sys.argv[3] if len(sys.argv)>3 else '')
