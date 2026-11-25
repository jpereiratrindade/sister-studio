import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch, MagicMock

import numpy as np
import soundfile as sf
from fastapi import HTTPException, UploadFile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import app

OWNER='00000000-0000-4000-8000-000000000001'
PROFILE='00000000-0000-4000-8000-000000000009'


class VoiceMetadataTests(unittest.TestCase):
    def test_cpp_normalizes_profile_and_speaker_names_and_preserves_notes(self):
        result=app.validar_metadados_voz({'name':' José  Pedro · sala ', 'speaker_name':' José  Pedro ', 'notes':' Referência\nMicrofone USB '})
        self.assertEqual(result['name'],'José Pedro · sala')
        self.assertEqual(result['speaker_name'],'José Pedro')
        self.assertEqual(result['notes'],'Referência\nMicrofone USB')
        for values in ({'name':'  '},{'name':'á'*161},{'name':'A','speaker_name':'b'*161},{'name':'A','notes':'n'*1001},{'name':'A\x00B'}):
            with self.subTest(values=values),self.assertRaises(HTTPException) as error:
                app.validar_metadados_voz(values)
            self.assertEqual(error.exception.status_code,400)

    def test_update_is_owner_scoped_and_returns_only_metadata(self):
        payload=app.VoiceMetadata(name='José Pedro · referência 3',speaker_name='José Pedro',notes='Ambiente silencioso')
        expected={'profile_id':PROFILE,**payload.model_dump(),'language':'portuguese'}
        with patch('app.authdb.voice_for',return_value={'profile_id':PROFILE}) as lookup,patch('app.authdb.update_voice_metadata',return_value=expected) as update:
            result=app.editar_metadados_voz(PROFILE,payload,actor={'user_id':OWNER})
        lookup.assert_called_once_with(OWNER,PROFILE)
        update.assert_called_once_with(OWNER,PROFILE,**payload.model_dump())
        self.assertEqual(result,expected)

    def test_foreign_metadata_cannot_be_read_or_written(self):
        with patch('app.authdb.voice_for',return_value=None),patch('app.authdb.update_voice_metadata') as update:
            with self.assertRaises(HTTPException) as error:
                app.editar_metadados_voz(PROFILE,app.VoiceMetadata(name='Outro'),actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,404)
            with self.assertRaises(HTTPException) as error:
                app.consultar_metadados_voz(PROFILE,actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,404)
            update.assert_not_called()

    def test_creation_persists_operator_metadata_and_retains_reference_text(self):
        root=app.WORKSPACE/'var/tests'
        with tempfile.TemporaryDirectory(dir=root) as temporary:
            def normalize(source,target):
                sf.write(target,np.ones(48000)*.1,24000);return {'duration':2}
            with patch('app.VOICES',Path(temporary)),patch('app.normalizar_amostra_voz',side_effect=normalize),patch('app.authdb.add_voice') as save:
                result=app.exportar_voz(UploadFile(filename='ref.wav',file=io.BytesIO(b'fixture')),language='portuguese',reference_text='Texto informado.',
                    profile_name='Leandro · reunião',speaker_name='Leandro',notes='Microfone da sala',actor={'user_id':OWNER})
            self.assertEqual(save.call_args.args[2],'Leandro · reunião')
            self.assertEqual(save.call_args.args[-1],'Texto informado.')
            self.assertEqual(save.call_args.kwargs,{'speaker_name':'Leandro','notes':'Microfone da sala'})
            self.assertEqual(result['speaker_name'],'Leandro')

    def test_migrations_are_recorded_so_legacy_renaming_cannot_repeat(self):
        import authdb
        connection=MagicMock();connection.__enter__.return_value=connection
        connection.execute.return_value.fetchone.return_value={'name':'already-applied'}
        with patch('authdb.connection',return_value=connection):authdb.migrate()
        statements=[call.args[0] for call in connection.execute.call_args_list]
        self.assertFalse(any('UPDATE voice_profiles' in statement for statement in statements))

    def test_database_update_includes_owner_predicate(self):
        import authdb
        connection=MagicMock();connection.__enter__.return_value=connection
        with patch('authdb.connection',return_value=connection):authdb.update_voice_metadata(OWNER,PROFILE,'Perfil','Pessoa','Nota')
        sql,values=connection.execute.call_args.args
        self.assertIn('WHERE user_id=%s AND profile_id=%s',sql)
        self.assertEqual(values[-2:],(OWNER,PROFILE))
