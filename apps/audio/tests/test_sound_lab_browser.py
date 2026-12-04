"""Optional Playwright acceptance against an isolated Sound Lab process; run from repo root."""
import importlib.util,os,subprocess
from pathlib import Path
spec=importlib.util.spec_from_file_location('sound_tests','apps/audio/tests/test_sound_lab.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
m.SoundLabTests.setUpClass()
try:
 subprocess.run(['node','apps/audio/tests/test_sound_lab_browser.cjs'],env=dict(os.environ,SOUND_LAB_TEST_URL=f'http://127.0.0.1:{m.SoundLabTests.port}'),check=True)
finally:m.SoundLabTests.tearDownClass()
