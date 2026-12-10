#!/usr/bin/env python3
"""
Renderiza um vídeo 16:9 a partir de imagens estáticas, movimentos de câmera,
transições, legendas e áudio opcional.

Requisitos:
    - Python 3.10+
    - ffmpeg e ffprobe disponíveis no PATH

Uso:
    python3 gerar_video.py
    python3 gerar_video.py --project project.json
    python3 gerar_video.py --preview
    python3 gerar_video.py --no-subtitles
"""

from __future__ import annotations

import argparse
import math
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "packages/media/python"))
import sister_media

from typing import Any


# Tudo o que e necessario para o projeto padrao fica neste arquivo. Um JSON
# externo continua sendo aceito para criar variacoes sem alterar o script.
DEFAULT_CONFIG: dict[str, Any] = {
    "project": "prototipo_reconhecimento",
    "format": {"width": 1920, "height": 1080, "fps": 30},
    "transition": {"type": "fade", "duration": 0.8},
    "scenes": [
        {
            "id": 1,
            "duration": 7,
            "image": "assets/cena_01.png",
            "motion": "zoom_in",
            "zoom_start": 1.0,
            "zoom_end": 1.08,
            "narration": "A resiliência do campo nativo não nasce apenas de tecnologias ou insumos.",
        },
        {
            "id": 2,
            "duration": 8,
            "image": "assets/cena_02.png",
            "motion": "pan_right",
            "zoom_start": 1.1,
            "zoom_end": 1.12,
            "narration": (
                "Ela se constrói quando produtores e técnicos observam juntos a paisagem, "
                "fazem perguntas e reconhecem relações que nem sempre são visíveis."
            ),
        },
        {
            "id": 3,
            "duration": 8,
            "image": "assets/cena_03.png",
            "motion": "zoom_in",
            "zoom_start": 1.0,
            "zoom_end": 1.1,
            "narration": (
                "Uma caminhada, uma gaiola de exclusão ou um monólito de solo deixam de "
                "ser apenas instrumentos técnicos."
            ),
        },
        {
            "id": 4,
            "duration": 10,
            "image": "assets/cena_04.png",
            "motion": "pan_left",
            "zoom_start": 1.1,
            "zoom_end": 1.13,
            "narration": "Tornam-se ferramentas de diálogo, aprendizagem e decisão coletiva.",
        },
        {
            "id": 5,
            "duration": 9,
            "image": "assets/cena_05.png",
            "motion": "zoom_out",
            "zoom_start": 1.1,
            "zoom_end": 1.0,
            "narration": "Porque cuidar do campo também é aprender a enxergá-lo novamente.",
        },
    ],
    "audio": {
        "narration": "assets/narracao.wav",
        "music": "assets/trilha.wav",
        "music_volume": 0.1,
    },
    "subtitles": {
        "enabled": True,
        "font": "DejaVu Sans",
        "font_size": 32,
        "alignment": 2,
        "margin_v": 64,
    },
}


def run(command: list[str]) -> None:
    print("$", " ".join(command))
    if _media_selection and "-c:v" in command and command[command.index("-c:v") + 1] != "copy":
        command = sister_media.prepare(command, _media_selection)
    subprocess.run(command, check=True)
    if _media_selection and Path(command[-1]).is_file() and Path(command[-1]).suffix == ".mp4":
        sister_media.record(Path(command[-1]), _media_selection)


def require_binary(name: str) -> None:
    if name in {"ffmpeg", "ffprobe"}:
        sister_media.executable(name)
        return
    if shutil.which(name) is None:
        raise RuntimeError(
            f"'{name}' não foi encontrado. No Fedora, instale o FFmpeg antes de continuar."
        )


_media_selection = None

def ffmpeg_video_encoders() -> set[str]:
    return set(sister_media.invoke("inventory")["encoders"])


def encoder_works(options: list[str]) -> bool:
    try:
        encoder = options[options.index("-c:v") + 1]
        codec = "h264" if "264" in encoder else "av1"
        sister_media.select(container="mp4", codec=codec, encoder=encoder, acceleration="gpu" if encoder.endswith("_vaapi") else "cpu")
        return True
    except sister_media.CapabilityUnavailable:
        return False


def select_video_encoder(codec="auto", acceleration="auto", quality="balanced") -> tuple[str, list[str]]:
    global _media_selection
    _media_selection = sister_media.select(container="mp4", codec=codec, acceleration=acceleration, quality=quality, purpose="distribution")
    return _media_selection["encoder"], _media_selection["parameters"]


def transition_settings(config: dict[str, Any]) -> tuple[str, float]:
    settings = config.get("transition", {})
    kind = settings.get("type", "fade")
    duration = float(settings.get("duration", 0.8))
    if not math.isfinite(duration) or duration < 0:
        raise ValueError("A duração da transição deve ser finita e não negativa.")
    return ("none", 0.0) if kind == "none" or duration == 0 else (kind, duration)


def validate_config(config: dict[str, Any], root: Path) -> None:
    """Falha cedo com mensagens claras, antes de iniciar um render demorado."""
    video_format = config.get("format", {})
    width = int(video_format.get("width", 0))
    height = int(video_format.get("height", 0))
    fps = int(video_format.get("fps", 0))
    if width <= 0 or height <= 0 or width % 2 or height % 2 or fps <= 0:
        raise ValueError("width/height devem ser positivos e pares; fps deve ser positivo.")

    scenes = config.get("scenes")
    if not isinstance(scenes, list) or not scenes:
        raise ValueError("O projeto precisa conter ao menos uma cena.")

    _, transition = transition_settings(config)

    subtitle_config = config.get("subtitles", {})
    font_size = int(subtitle_config.get("font_size", 32))
    alignment = int(subtitle_config.get("alignment", 2))
    margin_v = int(subtitle_config.get("margin_v", 64))
    if not 12 <= font_size <= 96:
        raise ValueError("O tamanho da legenda deve ficar entre 12 e 96.")
    if alignment not in range(1, 10):
        raise ValueError("A posição da legenda é inválida.")
    if not 0 <= margin_v <= height // 2:
        raise ValueError("A margem vertical da legenda é inválida.")

    valid_motions = {"zoom_in", "zoom_out", "pan_left", "pan_right", "pan_up", "pan_down"}
    for index, scene in enumerate(scenes, start=1):
        duration = float(scene.get("duration", 0))
        if duration <= transition and len(scenes) > 1:
            raise ValueError(f"Cena {index}: a duração deve ser maior que a transição.")
        image = root / str(scene.get("image", ""))
        if not image.is_file():
            raise FileNotFoundError(f"Cena {index}: imagem não encontrada: {image}")
        motion = scene.get("motion", "zoom_in")
        if motion not in valid_motions:
            raise ValueError(f"Cena {index}: movimento desconhecido: {motion}")
        if float(scene.get("zoom_start", 1.0)) < 1 or float(scene.get("zoom_end", 1.0)) < 1:
            raise ValueError(f"Cena {index}: o zoom não pode ser menor que 1.0.")


def media_duration(path: Path) -> float:
    command = [
        sister_media.executable("ffprobe"), "-v", "error",
        "-show_entries", "format=duration",
        "-of", "default=noprint_wrappers=1:nokey=1",
        str(path),
    ]
    result = subprocess.run(command, check=True, capture_output=True, text=True)
    return float(result.stdout.strip())


def seconds_to_srt(value: float) -> str:
    milliseconds = max(0, round(value * 1000))
    hours, remainder = divmod(milliseconds, 3_600_000)
    minutes, remainder = divmod(remainder, 60_000)
    seconds, milliseconds = divmod(remainder, 1000)
    return f"{hours:02d}:{minutes:02d}:{seconds:02d},{milliseconds:03d}"


_SRT_TIMING = re.compile(
    r"^\s*(?P<start>\d{1,3}:\d{2}:\d{2}[,.]\d{3})\s*-->\s*"
    r"(?P<end>\d{1,3}:\d{2}:\d{2}[,.]\d{3})(?:\s+.*)?$",
    re.MULTILINE,
)


def _srt_seconds(value: str) -> float:
    clock, milliseconds = value.replace(".", ",").rsplit(",", 1)
    hours, minutes, seconds = (int(part) for part in clock.split(":"))
    if not 0 <= minutes < 60 or not 0 <= seconds < 60:
        raise ValueError(f"Timestamp SRT inválido: {value}")
    return hours * 3600 + minutes * 60 + seconds + int(milliseconds) / 1000


def parse_srt_duration(content: str) -> float:
    """Valida a ordem básica do SRT e retorna o fim da última legenda."""

    matches = list(_SRT_TIMING.finditer(content.replace("\r\n", "\n").replace("\r", "\n")))
    if not matches:
        raise ValueError("O arquivo não contém uma linha de tempo SRT válida.")

    previous_start = -1.0
    last_end = 0.0
    for position, match in enumerate(matches, start=1):
        start = _srt_seconds(match.group("start"))
        end = _srt_seconds(match.group("end"))
        if end < start:
            raise ValueError(f"Legenda {position}: o fim ocorre antes do início.")
        if start < previous_start:
            raise ValueError(f"Legenda {position}: a linha do tempo está fora de ordem.")
        previous_start = start
        last_end = max(last_end, end)
    return last_end


def subtitle_duration(path: Path) -> float:
    return parse_srt_duration(path.read_text(encoding="utf-8-sig"))


def timeline_target(
    narration_duration: float | None, external_subtitle_duration: float | None
) -> float | None:
    """Escolhe uma linha do tempo única e rejeita artefatos incompatíveis."""

    if narration_duration is not None and external_subtitle_duration is not None:
        tolerance = max(1.0, narration_duration * 0.02)
        if external_subtitle_duration > narration_duration + tolerance:
            raise ValueError(
                "A narração dura "
                f"{narration_duration:.3f}s, mas o SRT termina em "
                f"{external_subtitle_duration:.3f}s. Use arquivos da mesma versão."
            )
    return narration_duration or external_subtitle_duration


def escape_subtitle_path(path: Path) -> str:
    # Escapamento necessário para o filtro subtitles do FFmpeg.
    return str(path.resolve()).replace("\\", "\\\\").replace(":", "\\:").replace("'", r"\'")


def adjusted_durations(
    scenes: list[dict[str, Any]],
    transition_duration: float,
    target_duration: float | None,
) -> list[float]:
    base = [float(scene["duration"]) for scene in scenes]
    if target_duration is None:
        return base

    overlap = transition_duration * max(0, len(base) - 1)
    scale = (target_duration + overlap) / sum(base)
    durations = [duration * scale for duration in base]

    if len(durations) > 1 and any(duration <= transition_duration for duration in durations):
        raise ValueError(
            "A narração é curta demais para as cenas e transições configuradas."
        )

    # Pequena correção numérica para que o resultado final coincida com o áudio.
    produced = sum(durations) - overlap
    durations[-1] += target_duration - produced
    return durations


def motion_filter(scene: dict[str, Any], frames: int, width: int, height: int, fps: int) -> str:
    motion = scene.get("motion", "zoom_in")
    z0 = float(scene.get("zoom_start", 1.0))
    z1 = float(scene.get("zoom_end", z0))
    denominator = max(1, frames - 1)

    zoom = f"({z0:.6f}+({z1 - z0:.6f})*on/{denominator})"
    centered_x = "iw/2-(iw/zoom/2)"
    centered_y = "ih/2-(ih/zoom/2)"

    if motion == "pan_left":
        # A janela começa à direita e se desloca para a esquerda.
        x = f"(iw-iw/zoom)*(1-on/{denominator})"
        y = centered_y
    elif motion == "pan_right":
        x = f"(iw-iw/zoom)*(on/{denominator})"
        y = centered_y
    elif motion == "pan_up":
        x = centered_x
        y = f"(ih-ih/zoom)*(1-on/{denominator})"
    elif motion == "pan_down":
        x = centered_x
        y = f"(ih-ih/zoom)*(on/{denominator})"
    else:
        x = centered_x
        y = centered_y

    # O próprio zoompan cria a margem de deslocamento. Processar a imagem-base
    # na resolução final evita uma etapa interna em 4K ao produzir Full HD.
    return (
        f"scale={width}:{height}:force_original_aspect_ratio=increase,"
        f"crop={width}:{height},"
        f"zoompan=z='{zoom}':x='{x}':y='{y}':"
        f"d={frames}:s={width}x{height}:fps={fps},"
        "format=yuv420p"
    )


def write_subtitles(
    path: Path,
    scenes: list[dict[str, Any]],
    durations: list[float],
    transition: float,
) -> int:
    blocks: list[str] = []
    start = 0.0
    for scene, duration in zip(scenes, durations):
        end = start + duration
        text = str(scene.get("narration", "")).strip()
        if text:
            subtitle_index = len(blocks) + 1
            blocks.append(
                f"{subtitle_index}\n"
                f"{seconds_to_srt(start)} --> {seconds_to_srt(end)}\n"
                f"{text}\n"
            )
        start = end - transition
    path.write_text("\n".join(blocks), encoding="utf-8")
    return len(blocks)


def subtitle_source(
    root: Path,
    temporary: Path,
    subtitle_config: dict[str, Any],
    scenes: list[dict[str, Any]],
    durations: list[float],
    transition: float,
) -> Path | None:
    external_subtitle = root / str(subtitle_config.get("file", ""))
    if external_subtitle.is_file():
        print(f"Legendas externas: {external_subtitle.name}")
        return external_subtitle

    generated_subtitle = temporary / "legendas.srt"
    subtitle_count = write_subtitles(
        generated_subtitle,
        scenes,
        durations,
        transition,
    )
    if subtitle_count:
        print(f"Legendas dos cards: {subtitle_count}")
        return generated_subtitle
    print("Legendas ignoradas: nenhum SRT ou texto nos cards.")
    return None


def render_scene(
    image: Path,
    destination: Path,
    scene: dict[str, Any],
    duration: float,
    width: int,
    height: int,
    fps: int,
    video_encoder: list[str],
) -> None:
    frames = max(1, round(duration * fps))
    vf = motion_filter(scene, frames, width, height, fps)
    run([
        sister_media.executable("ffmpeg"), "-y",
        "-loop", "1",
        "-i", str(image),
        "-vf", vf,
        "-frames:v", str(frames),
        "-an",
        *video_encoder,
        "-pix_fmt", "yuv420p",
        str(destination),
    ])


def join_with_crossfades(
    clips: list[Path],
    durations: list[float],
    transition_type: str,
    transition_duration: float,
    destination: Path,
    video_encoder: list[str],
) -> None:
    if len(clips) == 1:
        shutil.copy2(clips[0], destination)
        return

    if transition_type == "none" or transition_duration == 0:
        # The renderer produces identically encoded clips in its own temporary
        # directory. Remux them in order without overlapping or re-encoding.
        if any(clip.parent != destination.parent or not re.fullmatch(r"[A-Za-z0-9_.-]+", clip.name) for clip in clips):
            raise ValueError("Clipes devem estar no mesmo diretório temporário seguro.")
        listing = destination.with_suffix(".concat.txt")
        try:
            listing.write_text("".join(f"file '{clip.name}'\n" for clip in clips), encoding="utf-8")
            run([sister_media.executable("ffmpeg"), "-y", "-f", "concat", "-safe", "1",
                 "-i", str(listing), "-map", "0:v:0", "-an", "-c:v", "copy",
                 "-movflags", "+faststart", str(destination)])
        finally:
            listing.unlink(missing_ok=True)
        return

    command = [sister_media.executable("ffmpeg"), "-y"]
    for clip in clips:
        command.extend(["-i", str(clip)])

    filters: list[str] = []
    current_label = "[0:v]"
    timeline = durations[0]

    for index in range(1, len(clips)):
        output_label = f"[v{index}]"
        offset = timeline - transition_duration
        filters.append(
            f"{current_label}[{index}:v]"
            f"xfade=transition={transition_type}:"
            f"duration={transition_duration:.3f}:offset={offset:.3f}"
            f"{output_label}"
        )
        current_label = output_label
        timeline += durations[index] - transition_duration

    command.extend([
        "-filter_complex", ";".join(filters),
        "-map", current_label,
        "-an",
        *video_encoder,
        "-pix_fmt", "yuv420p",
        "-movflags", "+faststart",
        str(destination),
    ])
    run(command)


def finish_video(
    video: Path,
    destination: Path,
    narration: Path | None,
    music: Path | None,
    music_volume: float,
    subtitles: Path | None,
    subtitle_options: dict[str, Any],
    target_duration: float,
    video_encoder: list[str],
    enhanced: bool = False,
    output_fps: int = 30,
) -> None:
    command = [sister_media.executable("ffmpeg"), "-y", "-i", str(video)]
    next_input_index = 1
    narration_index: int | None = None
    music_index: int | None = None
    subtitle_input_index: int | None = None

    if narration:
        narration_index = next_input_index
        command.extend(["-i", str(narration)])
        next_input_index += 1

    if music:
        music_index = next_input_index
        command.extend(["-stream_loop", "-1", "-i", str(music)])
        next_input_index += 1

    if subtitles:
        subtitle_input_index = next_input_index
        command.extend(["-i", str(subtitles)])

    filters: list[str] = []
    video_label = "0:v"

    if enhanced:
        smooth_fps = min(120, max(48, output_fps * 2))
        filters.append(
            f"[0:v]hqdn3d=1.5:1.5:6:6,"
            f"unsharp=5:5:0.65:3:3:0.25,"
            f"minterpolate=fps={smooth_fps}:mi_mode=mci:mc_mode=aobmc:"
            f"me_mode=bidir:vsbmc=1[vquality]"
        )
        video_label = "[vquality]"

    if subtitles:
        font = subtitle_options.get("font", "DejaVu Sans")
        font_size = int(subtitle_options.get("font_size", 32))
        alignment = int(subtitle_options.get("alignment", 2))
        margin_v = int(subtitle_options.get("margin_v", 64))
        subtitle_path = escape_subtitle_path(subtitles)
        video_input = video_label if video_label.startswith("[") else f"[{video_label}]"
        filters.append(
            f"{video_input}subtitles='{subtitle_path}':"
            f"force_style='FontName={font},FontSize={font_size},"
            f"PrimaryColour=&H00FFFFFF,OutlineColour=&H90000000,"
            f"BorderStyle=1,Outline=2,Shadow=0,Alignment={alignment},MarginV={margin_v}'[vout]"
        )
        video_label = "[vout]"

    audio_label: str | None = None
    if narration and music:
        assert narration_index is not None and music_index is not None
        filters.extend([
            f"[{narration_index}:a]aresample=async=1:first_pts=0,volume=1.0[voice]",
            f"[{music_index}:a]aresample=async=1:first_pts=0,volume={music_volume:.3f}[music]",
            "[voice][music]amix=inputs=2:duration=first:dropout_transition=2[aout]",
        ])
        audio_label = "[aout]"
    elif narration:
        assert narration_index is not None
        filters.append(f"[{narration_index}:a]aresample=async=1:first_pts=0[aout]")
        audio_label = "[aout]"
    elif music:
        assert music_index is not None
        filters.append(f"[{music_index}:a]volume={music_volume:.3f}[aout]")
        audio_label = "[aout]"

    if filters:
        command.extend(["-filter_complex", ";".join(filters)])

    command.extend(["-map", video_label])
    if audio_label:
        command.extend(["-map", audio_label, "-c:a", "aac", "-b:a", "192k"])
    else:
        command.append("-an")

    if subtitle_input_index is not None:
        command.extend(
            [
                "-map",
                f"{subtitle_input_index}:0",
                "-c:s",
                "mov_text",
                "-metadata:s:s:0",
                "language=por",
                "-metadata:s:s:0",
                "title=Português (Sister-Studio)",
                "-disposition:s:0",
                "0",
            ]
        )

    command.extend([
        *video_encoder,
        "-pix_fmt", "yuv420p",
        "-t", f"{target_duration:.3f}",
        "-movflags", "+faststart",
        str(destination),
    ])
    run(command)


def main() -> int:
    parser = argparse.ArgumentParser(description="Gera um vídeo completo a partir das cenas.")
    parser.add_argument(
        "--project",
        help="JSON opcional. Sem ele, usa a configuração embutida neste script.",
    )
    parser.add_argument("--output", help="Caminho opcional do MP4 de saída.")
    parser.add_argument(
        "--preview",
        action="store_true",
        help="Ignora narração e trilha, mantendo as durações definidas no JSON.",
    )
    parser.add_argument("--no-subtitles", action="store_true")
    parser.add_argument(
        "--enhanced",
        action="store_true",
        help="Aplica redução de ruído, nitidez e interpolação de movimento experimental.",
    )
    args = parser.parse_args()

    require_binary("ffmpeg")
    require_binary("ffprobe")
    print(f"Perfil de vídeo: {'enhanced (experimental)' if args.enhanced else 'standard'}")

    if args.project:
        project_path = Path(args.project).resolve()
        root = project_path.parent
        config = json.loads(project_path.read_text(encoding="utf-8"))
    else:
        root = Path(__file__).resolve().parent
        config = DEFAULT_CONFIG

    encoder_name, video_encoder = select_video_encoder(config.get("format", {}).get("codec", "auto"), config.get("format", {}).get("acceleration", "auto"), config.get("format", {}).get("quality", "balanced"))
    print(f"Codificador de vídeo: {encoder_name}")
    validate_config(config, root)

    width = int(config["format"]["width"])
    height = int(config["format"]["height"])
    fps = int(config["format"]["fps"])
    scenes = config["scenes"]

    transition_type, transition_duration = transition_settings(config)

    narration_path = root / config.get("audio", {}).get("narration", "")
    music_path = root / config.get("audio", {}).get("music", "")
    narration = narration_path if narration_path.is_file() and not args.preview else None
    music = music_path if music_path.is_file() and not args.preview else None

    subtitle_config = config.get("subtitles", {})
    external_subtitle = root / str(subtitle_config.get("file", ""))
    external_subtitle_duration = None
    if (
        subtitle_config.get("enabled", True)
        and not args.no_subtitles
        and external_subtitle.is_file()
    ):
        external_subtitle_duration = subtitle_duration(external_subtitle)

    target_from_audio = media_duration(narration) if narration else None
    target_duration = timeline_target(target_from_audio, external_subtitle_duration)
    durations = adjusted_durations(scenes, transition_duration, target_duration)
    final_duration = sum(durations) - transition_duration * max(0, len(durations) - 1)

    if args.output:
        final_path = Path(args.output).resolve()
    else:
        project_name = str(config.get("project", "video")).strip() or "video"
        final_path = root / "output" / f"{project_name}.mp4"
    final_path.parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="video_reconhecimento_") as temporary:
        temp = Path(temporary)
        clips: list[Path] = []

        for index, (scene, duration) in enumerate(zip(scenes, durations), start=1):
            image = root / scene["image"]
            if not image.is_file():
                raise FileNotFoundError(f"Imagem não encontrada: {image}")
            clip = temp / f"scene_{index:02d}.mp4"
            print(f"\nCena {index}: {duration:.2f} s | {scene.get('motion', 'zoom_in')}")
            render_scene(image, clip, scene, duration, width, height, fps, video_encoder)
            clips.append(clip)

        joined = temp / "joined.mp4"
        join_with_crossfades(
            clips,
            durations,
            transition_type,
            transition_duration,
            joined,
            video_encoder,
        )

        subtitle_path: Path | None = None
        if subtitle_config.get("enabled", True) and not args.no_subtitles:
            subtitle_path = subtitle_source(
                root,
                temp,
                subtitle_config,
                scenes,
                durations,
                transition_duration,
            )

        completed = temp / "completed.mp4"
        finish_video(
            joined,
            completed,
            narration=narration,
            music=music,
            music_volume=float(config.get("audio", {}).get("music_volume", 0.10)),
            subtitles=subtitle_path,
            subtitle_options=subtitle_config,
            target_duration=final_duration,
            video_encoder=video_encoder,
            enhanced=args.enhanced,
            output_fps=fps,
        )
        shutil.move(completed, final_path)
        if _media_selection:
            sister_media.record(final_path, _media_selection)
        final_subtitle = final_path.with_suffix(".srt")
        if subtitle_path is not None:
            shutil.copyfile(subtitle_path, final_subtitle)
        else:
            final_subtitle.unlink(missing_ok=True)

    print(f"\nVídeo criado: {final_path}")
    if subtitle_path is not None:
        print(f"SRT criado: {final_path.with_suffix('.srt')}")
    print(f"Duração final: {final_duration:.2f} segundos")
    if args.preview:
        print("Prévia concluída sem áudio.")
    elif narration is None:
        print("Vídeo sem narração: adicione assets/narracao.wav para incluir a voz.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as exc:
        print(f"\nErro ao executar FFmpeg: {exc}", file=sys.stderr)
        raise SystemExit(1)
    except Exception as exc:
        print(f"\nErro: {exc}", file=sys.stderr)
        raise SystemExit(1)
