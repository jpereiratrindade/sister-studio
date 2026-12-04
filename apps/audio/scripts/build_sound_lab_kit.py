#!/usr/bin/env python3
"""Install an immutable local sample kit. No network and no bundled third-party audio."""
import argparse
import array
import math
import sys
import ctypes as C
import ctypes.util
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import tempfile
import wave

IDS = ('kick','snare','hat_closed','hat_open','tom','floor_tom','crash','rim')
GM = (36,38,42,46,48,41,49,37)
FRAMES = (30870,13230,3969,22050,22050,35280,66150,5292)
RATE = 44100
VELOCITIES = (15,35,60,95,127)
ROOT = Path(__file__).resolve().parents[3]

def sha(data):
    return hashlib.sha256(data).hexdigest()

def wav_bytes(pcm):
    out = io.BytesIO()
    with wave.open(out, 'wb') as w:
        w.setparams((2, 2, RATE, 0, 'NONE', 'not compressed'))
        w.writeframes(pcm)
    return out.getvalue()

def read_wav(path, limit):
    with wave.open(str(path), 'rb') as w:
        if (w.getnchannels(),w.getsampwidth(),w.getframerate()) not in ((1,2,RATE),(2,2,RATE)) or not 0<w.getnframes()<=limit:
            raise ValueError(f'{path.name}: PCM16 mono/estéreo 44100 Hz, até {limit} frames')
        pcm=w.readframes(w.getnframes())
        if w.getnchannels()==1:
            pcm=b''.join(pcm[i:i+2]*2 for i in range(0,len(pcm),2))
        if not any(pcm): raise ValueError(f'{path.name}: amostra silenciosa')
    return wav_bytes(pcm)

def soundfont_samples(path, velocity=100):
    libname=C.util.find_library('fluidsynth')
    if not libname: raise RuntimeError('Biblioteca libfluidsynth indisponível; use --wav-dir ou instale o FluidSynth localmente.')
    lib=C.CDLL(libname)
    def bind(name, args, result=C.c_int):
        f=getattr(lib,name); f.argtypes=args; f.restype=result; return f
    ptr=C.c_void_p; integer=C.c_int
    settings_new=bind('new_fluid_settings',[],ptr)
    settings_delete=bind('delete_fluid_settings',[ptr],None)
    setnum=bind('fluid_settings_setnum',[ptr,C.c_char_p,C.c_double])
    setint=bind('fluid_settings_setint',[ptr,C.c_char_p,integer])
    synth_new=bind('new_fluid_synth',[ptr],ptr)
    synth_delete=bind('delete_fluid_synth',[ptr],None)
    load=bind('fluid_synth_sfload',[ptr,C.c_char_p,integer])
    select=bind('fluid_synth_program_select',[ptr,integer,integer,integer,integer])
    noteon=bind('fluid_synth_noteon',[ptr,integer,integer,integer])
    write=bind('fluid_synth_write_s16',[ptr,integer,ptr,integer,integer,ptr,integer,integer])
    version=bind('fluid_version_str',[],C.c_char_p)().decode()
    settings=settings_new()
    if not settings: raise RuntimeError('Falha ao criar configurações FluidSynth')
    samples=[]
    try:
        setnum(settings,b'synth.sample-rate',RATE)
        setnum(settings,b'synth.gain',0.6)
        setint(settings,b'synth.reverb.active',0)
        setint(settings,b'synth.chorus.active',0)
        setint(settings,b'synth.cpu-cores',1)
        for note,frames in zip(GM,FRAMES):
            synth=synth_new(settings)
            if not synth: raise RuntimeError('Falha ao criar sintetizador')
            try:
                sf=load(synth,os.fsencode(path),1)
                if sf<0 or select(synth,9,sf,128,0)!=0 or noteon(synth,9,note,velocity)!=0:
                    raise RuntimeError(f'SoundFont sem kit GM de percussão (nota {note})')
                pcm=(C.c_int16*(frames*2))()
                if write(synth,frames,pcm,0,2,pcm,1,2)!=0: raise RuntimeError('Falha na renderização')
                # Cut explicitly at the declared instrument budget; renderer applies release.
                if not any(pcm): raise RuntimeError(f'Nota GM {note} silenciosa')
                samples.append(wav_bytes(struct.pack('<'+'h'*len(pcm),*pcm)))
            finally: synth_delete(synth)
    finally: settings_delete(settings)
    return samples,version

def install(samples, metadata, out):
    metadata=dict(metadata,format='SIS-SOUND-KIT',version='0.1.0',sample_rate_hz=RATE,channels=2,
                  velocity_reference=100, instruments=[dict(id=i,sha256=sha(s)) for i,s in zip(IDS,samples)])
    manifest=json.dumps(metadata,sort_keys=True,ensure_ascii=False,separators=(',',':')).encode()
    if len(manifest)>16384: raise ValueError('Metadados muito grandes')
    data=b'SISKIT01'+struct.pack('<I',len(manifest))+manifest+b''.join(struct.pack('<I',len(s))+s for s in samples)
    if len(data)>1024*1024: raise ValueError('Banco excede 1 MiB')
    ident='sample-kit-v1-'+sha(data)
    out.mkdir(parents=True,exist_ok=True)
    if out.is_symlink(): raise ValueError('Diretório de saída não pode ser link simbólico')
    target=out/(ident+'.siskit')
    if target.exists():
        if target.is_symlink() or target.read_bytes()!=data: raise ValueError('Colisão ou banco alterado')
    else:
        with tempfile.NamedTemporaryFile(dir=out,delete=False) as f:
            temp=Path(f.name); f.write(data)
        try: os.link(temp,target)
        finally: temp.unlink(missing_ok=True)
    return ident,target

def install_layered(layers, metadata, out):
    """SISKIT02: eight instruments, five fixed velocities, 1–4 distinct WAVs/layer."""
    if len(layers)!=len(IDS): raise ValueError('Esperados oito instrumentos')
    entries=[]; chunks=[]
    for ident, instrument in zip(IDS,layers):
        if len(instrument)!=len(VELOCITIES): raise ValueError(f'{ident}: cinco camadas obrigatórias')
        descriptors=[]
        for velocity, variants in zip(VELOCITIES,instrument):
            if not 1<=len(variants)<=4: raise ValueError(f'{ident}/{velocity}: use 1 a 4 variações')
            hashes=[sha(wav) for wav in variants]
            if len(set(hashes))!=len(hashes): raise ValueError(f'{ident}/{velocity}: amostras duplicadas')
            descriptors.append(dict(velocity=velocity,sha256=hashes))
            chunks.append(struct.pack('<I',len(variants)))
            chunks.extend(struct.pack('<I',len(wav))+wav for wav in variants)
        entries.append(dict(id=ident,layers=descriptors))
    metadata=dict(metadata,format='SIS-SOUND-KIT',version='0.2.0',sample_rate_hz=RATE,channels=2,
                  velocity_layers=list(VELOCITIES),instruments=entries)
    manifest=json.dumps(metadata,sort_keys=True,ensure_ascii=False,separators=(',',':')).encode()
    if len(manifest)>32768: raise ValueError('Metadados excedem 32 KiB')
    data=b'SISKIT02'+struct.pack('<I',len(manifest))+manifest+b''.join(chunks)
    if len(data)>16*1024*1024: raise ValueError('Banco excede 16 MiB')
    ident='sample-kit-v2-'+sha(data)
    out.mkdir(parents=True,exist_ok=True)
    if out.is_symlink(): raise ValueError('Diretório de saída não pode ser link simbólico')
    target=out/(ident+'.siskit')
    if target.is_symlink(): raise ValueError('Destino não pode ser link simbólico')
    if target.exists():
        if target.stat().st_size!=len(data) or target.read_bytes()!=data: raise ValueError('Colisão ou banco alterado')
    else:
        with tempfile.NamedTemporaryFile(dir=out,delete=False) as f:
            temp=Path(f.name); f.write(data)
        try: os.link(temp,target)
        finally: temp.unlink(missing_ok=True)
    return ident,target


def layered_wavs(directory):
    layers=[]
    for ident,limit in zip(IDS,FRAMES):
        instrument=[]
        for velocity in VELOCITIES:
            base=directory/ident/str(velocity)
            paths=sorted(base.glob('*.wav'))
            if not 1<=len(paths)<=4: raise ValueError(f'{base}: use 1 a 4 arquivos WAV')
            instrument.append([read_wav(path,limit) for path in paths])
        layers.append(instrument)
    return layers


def layered_soundfont(path):
    by_velocity=[]; version=None
    for velocity in VELOCITIES:
        samples,current=soundfont_samples(path,velocity)
        if version is not None and current!=version: raise RuntimeError('FluidSynth alterado durante a geração')
        version=current; by_velocity.append(samples)
    return [[[by_velocity[layer][i]] for layer in range(len(VELOCITIES))] for i in range(len(IDS))],version


def layer_analysis(layers):
    """Amplitude and shape diagnostics, not an automatic naturalness score."""
    def pcm(wav):
        with wave.open(io.BytesIO(wav),'rb') as f:
            values=array.array('h',f.readframes(f.getnframes()))
        if sys.byteorder!='little': values.byteswap()
        return values
    result=[]
    for ident,instrument in zip(IDS,layers):
        representatives=[pcm(variants[0]) for variants in instrument]
        energies=[sum(x*x for x in values) for values in representatives]
        correlations=[]
        for a,b,ea,eb in zip(representatives,representatives[1:],energies,energies[1:]):
            correlations.append(round(abs(sum(x*y for x,y in zip(a,b)))/math.sqrt(ea*eb),6) if ea and eb else None)
        result.append(dict(id=ident,velocities=list(VELOCITIES),variants=[len(v) for v in instrument],
                           rms_pcm16=[round(math.sqrt(e/len(v)),2) for e,v in zip(energies,representatives)],
                           adjacent_abs_cosine=correlations))
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    group=p.add_mutually_exclusive_group(required=True)
    group.add_argument('--soundfont',type=Path); group.add_argument('--wav-dir',type=Path)
    p.add_argument('--layered',action='store_true',help='SISKIT02: cinco intensidades, até quatro WAVs por camada')
    p.add_argument('--name',required=True); p.add_argument('--license',required=True,help='Licença/proveniência declarada pelo operador')
    p.add_argument('--out',type=Path,default=Path(os.environ.get('SISTER_SOUND_LAB_KITS',ROOT/'var/sound-lab-kits')))
    a=p.parse_args()
    if not a.name.strip() or len(a.name)>120 or not a.license.strip() or len(a.license)>1000: p.error('Nome/licença inválidos')
    if a.soundfont:
        path=a.soundfont.resolve(strict=True)
        if path.suffix.lower() not in ('.sf2','.sf3'): p.error('Esperado SF2/SF3')
        if path.stat().st_size>512*1024*1024: p.error('SoundFont excede 512 MiB')
        source_hash=sha(path.read_bytes())
        samples,version=layered_soundfont(path) if a.layered else soundfont_samples(path)
        if sha(path.read_bytes())!=source_hash: raise RuntimeError('SoundFont alterado durante a geração')
        metadata=dict(name=a.name,license=a.license,source_type='soundfont',source_name=path.name,source_sha256=source_hash,fluidsynth_version=version,gm_notes=list(GM))
    else:
        samples=layered_wavs(a.wav_dir) if a.layered else [read_wav(a.wav_dir/(i+'.wav'),limit) for i,limit in zip(IDS,FRAMES)]
        metadata=dict(name=a.name,license=a.license,source_type='local-wav')
    ident,target=(install_layered if a.layered else install)(samples,metadata,a.out)
    result=dict(id=ident,path=str(target),metadata=metadata)
    if a.layered: result['layer_analysis']=layer_analysis(samples)
    print(json.dumps(result,ensure_ascii=False,indent=2))

if __name__=='__main__': main()
