#!/usr/bin/env python3
"""Offline integration smoke for LEARNING-EXP00-A + LEARNING-EXP00-B. Requires port 18015 free."""
import io
import json
import os
import pathlib
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave
import zipfile

BASE = 'http://127.0.0.1:18015'


def call(path, payload=None, expected=200, *, origin=True, ctype='application/json'):
    if payload is not None:
        if not isinstance(payload, bytes):
            payload = json.dumps(payload).encode()
        headers = {'Origin': BASE, 'X-Sister-Learning': '1', 'Content-Type': ctype} if origin else {}
    else:
        headers = {}
    req = urllib.request.Request(BASE + path, data=payload, headers=headers)
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req, timeout=5) as r:
            status, body = r.status, r.read()
    except urllib.error.HTTPError as e:
        status, body = e.code, e.read()
    assert status == expected, (path, status, body[:300])
    return body


def api(*args, **kw):
    return json.loads(call(*args, **kw))


def make_wav(frames=80):
    b = io.BytesIO()
    with wave.open(b, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(24000)
        w.writeframes(b'\x01\x00' * frames)
    return b.getvalue()


def fixture():
    from xml.sax.saxutils import escape

    def sheet(rows):
        return (
            '<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>'
            + ''.join(
                '<row>'
                + ''.join(f'<c r="{chr(65+i)}{n}" t="inlineStr"><is><t>{escape(v)}</t></is></c>' for i, v in enumerate(row))
                + '</row>'
                for n, row in enumerate(rows, 1)
            )
            + '</sheetData></worksheet>'
        )

    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        z.writestr(
            'xl/workbook.xml',
            '<workbook xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
            '<sheets><sheet name="Banco de vocabulário" r:id="rId1"/>'
            '<sheet name="Gramática e frases" r:id="rId2"/></sheets></workbook>',
        )
        z.writestr(
            'xl/_rels/workbook.xml.rels',
            '<Relationships><Relationship Id="rId1" Target="worksheets/sheet1.xml"/>'
            '<Relationship Id="rId2" Target="worksheets/sheet2.xml"/></Relationships>',
        )
        z.writestr(
            'xl/worksheets/sheet1.xml',
            sheet([
                ['Hanzi', 'Pinyin', 'Português', 'Exemplo em mandarim', 'Tradução do exemplo', 'Lista', 'Relacionado às aulas', 'Meu progresso'],
                ['爱', 'ài', 'amar', '我爱你。', 'Eu te amo.', 'HSK 2.0 e 3.0', 'Sim', 'Sei'],
            ]),
        )
        z.writestr(
            'xl/worksheets/sheet2.xml',
            sheet([
                ['Tema', 'Estrutura', 'Exemplo em mandarim', 'Pinyin da frase', 'Tradução', 'Observação'],
                ['Localização', 'Sujeito + 在 + lugar', '我在学校。', 'Wǒ zài xuéxiào.', 'Estou na escola.', 'Nota'],
            ]),
        )
    return b.getvalue()


def start_server(binary, data_dir, web, env=None):
    proc = subprocess.Popen(
        [binary, str(data_dir), str(web)],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        env=env,
    )
    for _ in range(50):
        if proc.poll() is not None:
            raise RuntimeError(proc.stderr.read().decode())
        try:
            if api('/api/health')['module'] == 'learning':
                return proc
        except (OSError, AssertionError):
            time.sleep(0.1)
    proc.terminate()
    raise RuntimeError('health indisponível')


def wait_job():
    for _ in range(100):
        job = api('/api/pronunciations/job')
        if job['status'] != 'running':
            return job
        time.sleep(0.1)
    raise RuntimeError('generation job timed out')


def test_idle_connections():
    # Browsers preconnect without sending an HTTP request. Partial headers must
    # also leave the server free to serve other clients.
    sockets = []
    try:
        for _ in range(4):
            sockets.append(socket.create_connection(('127.0.0.1', 18015), timeout=2))
        partial = socket.create_connection(('127.0.0.1', 18015), timeout=2)
        sockets.append(partial)
        partial.sendall(b'GET /api/health HTTP/1.1\r\nHost:')
        body = socket.create_connection(('127.0.0.1', 18015), timeout=2)
        sockets.append(body)
        body.sendall(
            b'POST /api/seed HTTP/1.1\r\nHost: 127.0.0.1:18015\r\n'
            b'Content-Length: 10\r\n\r\n{'
        )
        start = time.monotonic()
        assert api('/api/health')['module'] == 'learning'
        assert call('/').strip(), 'home unavailable with idle connections'
        assert time.monotonic() - start < 2, 'idle connections blocked HTTP service'
        for sock in sockets:
            sock.settimeout(12)
            assert sock.recv(1) == b'', 'idle or incomplete request was not expired'
        assert api('/api/health')['module'] == 'learning'
    finally:
        for sock in sockets:
            sock.close()


def test_v1_migration(binary, web):
    wav = make_wav(120)
    with tempfile.TemporaryDirectory() as d:
        db_path = pathlib.Path(d) / 'learning.sqlite3'
        conn = sqlite3.connect(db_path)
        conn.executescript(
            'CREATE TABLE entries(id INTEGER PRIMARY KEY AUTOINCREMENT, identity TEXT NOT NULL UNIQUE, data TEXT NOT NULL);'
            'CREATE TABLE progress(entry_id INTEGER NOT NULL, mode TEXT NOT NULL, attempts INTEGER NOT NULL, correct INTEGER NOT NULL, streak INTEGER NOT NULL, due INTEGER NOT NULL, last INTEGER NOT NULL, PRIMARY KEY(entry_id,mode));'
            'CREATE TABLE meta(k TEXT PRIMARY KEY,v TEXT NOT NULL);'
            'CREATE TABLE audio(entry_id INTEGER PRIMARY KEY, wav BLOB NOT NULL);'
            'PRAGMA user_version=1;'
        )
        entry_json = json.dumps({
            'kind': 'word', 'hanzi': '茶', 'pinyin': 'chá', 'pt': 'chá',
            'example': '', 'example_pt': '', 'list': 'HSK 3.0', 'class_related': '',
            'source_progress': '', 'topic': '', 'structure': '', 'note': ''
        }, ensure_ascii=False)
        conn.execute('INSERT INTO entries(id,identity,data) VALUES(1,?,?)', ('w:茶', entry_json))
        conn.execute('INSERT INTO audio(entry_id,wav) VALUES(1,?)', (wav,))
        conn.commit()
        conn.close()

        proc = start_server(binary, d, web)
        try:
            assert call('/api/audio/1') == wav
            s = api('/api/state')
            assert s['schema'] == 'sister.learning/2'
            assert s['entries'][0]['has_audio'] is True
        finally:
            proc.terminate()
            proc.wait(timeout=5)


def test(binary, web, xlsx):
    test_v1_migration(binary, web)

    with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as d_laptop:
        synth_script = pathlib.Path(d) / 'fake_synth.py'
        wav_fixture = make_wav(240)
        synth_script.write_text(
            '#!/usr/bin/env python3\n'
            'import json, pathlib, sys\n'
            f'WAV = {wav_fixture!r}\n'
            'req = json.loads(pathlib.Path(sys.argv[2]).read_text(encoding="utf-8"))\n'
            'for item in req["items"]:\n'
            '    p = pathlib.Path(item["output"])\n'
            '    p.parent.mkdir(parents=True, exist_ok=True)\n'
            '    p.write_bytes(WAV)\n'
            'print(json.dumps({"engine": req["engine"], "outputs": len(req["items"])}))\n',
            encoding='utf-8',
        )
        synth_script.chmod(0o755)
        env = dict(os.environ, SISTER_LEARNING_SYNTH_CMD=str(synth_script))

        proc = start_server(binary, d, web, env=env)
        try:
            test_idle_connections()
            assert b'Sister-Studio' in call('/')
            assert api('/api/state')['entries'] == []
            # eSpeak endpoint must be completely gone
            call('/api/speech', {'id': 1}, 404)

            # Seed HSK1 (if present) and verify zero personal source_progress
            seed_res = api('/api/seed', {})
            assert seed_res['added'] == 485, seed_res
            seeded = api('/api/state')
            assert len(seeded['entries']) == 485
            assert all(e['source_progress'] == '' for e in seeded['entries'])

            # XLSX import preserves IDs & works seamlessly on top of seed (or empty)
            payload = pathlib.Path(xlsx).read_bytes() if xlsx else fixture()
            expected = 485 if xlsx else 485
            r = api('/api/import', payload)
            assert r['added'] + r['updated'] == (485 if xlsx else 2), r
            s = api('/api/state')
            es = s['entries']
            assert len(es) == expected
            if xlsx:
                assert sum(e['kind'] == 'word' for e in es) == 457
                assert sum(e['kind'] == 'grammar' for e in es) == 28
                assert sum(e['source_progress'] == 'Sei' for e in es) == 3
            e = next(e for e in es if e['hanzi'] == '爱')
            assert e['pinyin'] == 'ài'
            eid = e['id']

            # Learning progress + repeated import
            assert s['progress'] == []
            p = api('/api/rate', {'id': eid, 'mode': 'pinyin_pt', 'rating': 2})
            assert p['attempts'] == 1 and p['streak'] == 1 and p['correct'] == 1
            assert api('/api/rate', {'id': eid, 'mode': 'pt_pinyin', 'rating': 0})['correct'] == 0
            api('/api/import', payload)
            s = api('/api/state')
            assert len(s['progress']) == 2 and next(x for x in s['entries'] if x['hanzi'] == '爱')['id'] == eid

            # Invalid import & origin guard
            api('/api/import', b'invalid', 400, ctype='application/octet-stream')
            assert len(api('/api/state')['entries']) == expected
            api('/api/rate', {'id': eid, 'mode': 'pinyin_pt', 'rating': 2}, 403, origin=False)

            # Edit entry
            e['pt'] = 'amar; gostar'
            api('/api/entry', e)
            assert next(x for x in api('/api/state')['entries'] if x['id'] == eid)['pt'] == 'amar; gostar'

            # Generate native pronunciation (normal + slow) via Qwen worker contract -> pending_review
            gen = api('/api/pronunciations/generate', {
                'engine': 'qwen3-tts-0.6b-customvoice',
                'speaker': 'Serena',
                'include_slow': True,
                'limit': 2,
                'texts': ['爱'],
            }, expected=202)
            assert gen['total'] == 2, gen
            job = wait_job()
            assert job['status'] == 'completed' and job['completed'] == 2, job

            # Pending pronunciations MUST NOT be served to study mode until approved
            call(f'/api/audio/{eid}', expected=404)
            plist = api('/api/pronunciations')['items']
            p_normal = next(x for x in plist if x['text'] == '爱' and x['variant'] == 'normal')
            p_slow = next(x for x in plist if x['text'] == '爱' and x['variant'] == 'slow')
            assert p_normal['status'] == 'pending_review'
            assert p_normal['speaker'] == 'Serena'
            # Reviewer can preview pending audio on the pronunciations tab
            assert len(call(f"/api/pronunciations/{p_normal['id']}/audio")) >= 44

            # Approve normal & slow -> study mode now receives them
            api(f"/api/pronunciations/{p_normal['id']}/review", {'status': 'approved', 'note': 'Tom 4 claro'})
            api(f"/api/pronunciations/{p_slow['id']}/review", {'status': 'approved'})
            assert len(call(f'/api/audio/{eid}')) >= 44
            assert len(call(f'/api/audio/{eid}?variant=slow')) >= 44

            # Reject removes from study mode
            api(f"/api/pronunciations/{p_slow['id']}/review", {'status': 'rejected'})
            call(f'/api/audio/{eid}?variant=slow', expected=404)
            # Summary stats must match 1-to-1 with /api/pronunciations items & missing_texts
            st_mid = api('/api/state')['pronunciation_summary']
            pdata_mid = api('/api/pronunciations')
            assert st_mid['approved'] == sum(1 for x in pdata_mid['items'] if x['status'] == 'approved'), st_mid
            assert st_mid['pending_review'] == sum(1 for x in pdata_mid['items'] if x['status'] == 'pending_review'), st_mid
            assert st_mid['rejected'] == sum(1 for x in pdata_mid['items'] if x['status'] == 'rejected'), st_mid
            assert st_mid['missing'] == len(pdata_mid['missing_texts']), (st_mid, len(pdata_mid['missing_texts']))
            api(f"/api/pronunciations/{p_slow['id']}/review", {'status': 'approved'})

            # Partial normal-only generation for next missing text must skip approved '爱'
            gen2 = api('/api/pronunciations/generate', {
                'engine': 'qwen3-tts-0.6b-customvoice',
                'speaker': 'Serena',
                'scope': 'missing',
                'include_slow': False,
                'limit': 1,
            }, expected=202)
            assert gen2['total'] == 1 and gen2['skipped_existing'] >= 1, gen2
            job2 = wait_job()
            assert job2['status'] == 'completed' and job2['completed'] == 1, job2
            assert job2['skipped_existing'] >= 1, job2
            plist2 = api('/api/pronunciations')['items']
            assert any(x['text'] == '爱' and x['variant'] == 'normal' and x['status'] == 'approved' for x in plist2)
            assert any(x['text'] == '爱' and x['variant'] == 'slow' and x['status'] == 'approved' for x in plist2)
            second_item = next(x for x in plist2 if x['text'] != '爱' and x['variant'] == 'normal')
            second_text = second_item['text']

            # Preview endpoint: missing prioritizes unseen texts, missing_only_new skips partial texts, all warns overwrites
            pv_missing = api('/api/pronunciations/preview', {
                'scope': 'missing',
                'include_slow': True,
                'limit': 0,
            })
            assert pv_missing['skipped_existing'] >= 3, pv_missing
            assert pv_missing['will_overwrite'] == 0 and pv_missing['will_overwrite_approved'] == 0, pv_missing
            assert pv_missing['first_items'][0]['text'] not in ('爱', second_text), pv_missing['first_items']

            pv_new = api('/api/pronunciations/preview', {
                'scope': 'missing_only_new',
                'include_slow': True,
                'limit': 0,
            })
            assert pv_new['will_overwrite'] == 0 and pv_new['will_overwrite_approved'] == 0, pv_new
            assert pv_new['to_generate'] == pv_missing['to_generate'] - 1, (pv_new, pv_missing)

            pv_all = api('/api/pronunciations/preview', {
                'scope': 'all',
                'include_slow': True,
                'limit': 10,
            })
            assert pv_all['will_overwrite'] >= 3 and pv_all['will_overwrite_approved'] >= 2, pv_all

            # Export portable ZIP pack
            pack_bytes = call('/api/pronunciations/pack?approved_only=1')
            assert pack_bytes[:2] == b'PK'

            # Manual WAV upload + backup/restore rollback
            wav = make_wav(80)
            api(f'/api/audio/{eid}', wav, ctype='application/octet-stream')
            assert call(f'/api/audio/{eid}') == wav
            backup = api('/api/backup')
            assert len(backup['audio']) >= 1
            broken = dict(backup)
            broken['progress'] = [{'id': 999999, 'mode': 'pinyin_pt', 'attempts': 1, 'correct': 1, 'streak': 1, 'due': 1, 'last': 1}]
            api('/api/restore', broken, 400)
            assert call(f'/api/audio/{eid}') == wav and len(api('/api/state')['entries']) == expected
            api('/api/restore', backup)
            assert call(f'/api/audio/{eid}') == wav and len(api('/api/state')['progress']) == 2

            # Restart persistence
            proc.terminate()
            proc.wait(timeout=5)
            proc = start_server(binary, d, web, env=env)
            s = api('/api/state')
            assert len(s['entries']) == expected and len(s['progress']) == 2
            assert call(f'/api/audio/{eid}') == wav
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)

        # Laptop flow: fresh DB -> seed -> import portable pack -> instant approved audio
        proc2 = start_server(binary, d_laptop, web)
        try:
            api('/api/seed', {})
            lid = next(x['id'] for x in api('/api/state')['entries'] if x['hanzi'] == '爱')
            api('/api/rate', {'id': lid, 'mode': 'hanzi_pt', 'rating': 2})
            imp = api('/api/pronunciations/pack', pack_bytes, ctype='application/zip')
            assert imp['imported'] == 2, imp
            assert len(call(f'/api/audio/{lid}')) >= 44
            assert len(call(f'/api/audio/{lid}?variant=slow')) >= 44
            assert len(api('/api/state')['progress']) == 1
        finally:
            if proc2.poll() is None:
                proc2.terminate()
                proc2.wait(timeout=5)

    print('PASS: EXP00-A + EXP00-B (seed, sem eSpeak, Qwen CustomVoice job, aprovação, normal/slow, pacote ZIP, migração v1->v2).')


if __name__ == '__main__':
    test(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else '')
