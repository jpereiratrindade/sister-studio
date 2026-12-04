# Sound Lab EXP03-C — Dynamic sample banks

Base: Sister-Studio `1fb295c` (EXP03-A/B). Experimental, local-only; no new runtime dependency.

## Scope and compatibility

- `SISKIT01` / `sample-0.1.0`: same single-layer bank format and PCM arithmetic.
- `SISKIT02` / `sample-0.2.0`: five fixed velocity layers (15, 35, 60, 95, 127), one to four distinct PCM16 stereo 44.1 kHz WAVs per instrument/layer. Same eight instrument IDs, frame budgets, score version and score limits.
- Same schedule, seed, mix, silence and explicit cuts. No automatic timing humanization. The nearest velocity layer wins, ties go to the lower layer; gain is `0.8 * velocity / layer_velocity` before channel/master gain. This preserves recorded dynamics but is not a crossfade or a guarantee of perceptual monotonicity at layer boundaries.
- Variant rotation is per instrument/layer, ordered by bar and step, with starting offset `(seed + instrument_index*17 + layer_index*7) % variants`. A single-variant layer always chooses its sole sample. Muted hits still advance the rotation.
- In the new engine only, a closed hat cuts the open hat with a 5 ms fade ending at the closing attack. Closed wins at simultaneous onset. The earlier of explicit cut, silence boundary, sample end and closed-hat attack prevails. No old render is migrated.

## Constitute a local bank

From repository root:

```sh
python3 apps/audio/scripts/build_sound_lab_kit.py --layered \
  --soundfont /usr/share/soundfonts/FluidR3_GM.sf2 \
  --name 'FluidR3 Dynamic GM' --license "$(rpm -q --qf '%{LICENSE}' fluid-soundfont-gm)"
```

SoundFont mode renders forty samples (8 x 5 x 1), not 160; different velocity may change amplitude alone. The report includes RMS in PCM16 units and absolute cosine similarity between adjacent representative layer waveforms. Values near one indicate strong shape similarity, not proof of identical timbre; listening and spectral analysis remain necessary. No third-party recordings or banks are bundled.

For local multi-take recordings: use `--layered --wav-dir PATH` instead of `--soundfont`. Layout: `PATH/kick/15/01.wav`, `PATH/kick/15/02.wav`, etc., with all eight instrument directories and all five velocity subdirectories. Each contains one to four lowercase `.wav` files sorted lexically. Use true separate takes; identical canonical WAVs within a layer are rejected. No fabricated random pitch variations. Keep license/provenance of source material.

## Binary format

ASCII `SISKIT02`, uint32 LE manifest byte length (1–32768), UTF-8 JSON, then for each instrument in canonical order and each fixed layer in ascending order: uint32 LE variant count (1–4); for each variant: uint32 LE WAV length and canonical WAV bytes. No trailing data. Maximum bank size 16 MiB; existing v1 size ceiling unchanged. Manifest version `0.2.0` includes `velocity_layers` and `instruments[].layers[]` containing velocity and ordered SHA-256 list. Identifier `sample-kit-v2-` plus SHA-256 of entire file. Existing bank lookup stays administrator-local, with bounded enumeration. No path references in scores, no downloads, no executable content.

## Acceptance

Run CTest (Sound Lab first, then whole suite), restart, confirm all three banks in capabilities and switch between them. Use same original score and volume-match the exports for comparison. Test velocities on isolated instruments and repeated strokes. Compare real FluidR3 layer metrics; single-take SF2 banks do not exercise acoustic round robin. HTTP tests use synthetic two-variant banks and check dynamics, deterministic cycling, source preservation, mismatch/tamper rejection and hi-hat choke. Full build and perceptual validation are required on the target Fedora host.
