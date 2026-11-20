"""Cancellation-aware Hugging Face download bridge for pinned inference runtimes.

The worker serializes all model loading. Hub 0.36 exposes progress at http_get,
while newer Hub versions expose tqdm_class directly on hf_hub_download.
"""
import inspect


def download_file(repo, filename, revision, progress=None):
    from huggingface_hub import hf_hub_download, file_download
    if progress is None:
        return hf_hub_download(repo, filename, revision=revision)
    progress.check()
    if "tqdm_class" in inspect.signature(hf_hub_download).parameters:
        return hf_hub_download(repo, filename, revision=revision, tqdm_class=progress.download_bar())
    original = file_download.http_get

    def cancellable_http_get(*args, **kwargs):
        if kwargs.get("_tqdm_bar") is not None:
            return original(*args, **kwargs)
        with progress.download_bar()(total=kwargs.get("expected_size")) as bar:
            kwargs["_tqdm_bar"] = bar
            return original(*args, **kwargs)

    file_download.http_get = cancellable_http_get
    try:
        return hf_hub_download(repo, filename, revision=revision)
    finally:
        file_download.http_get = original


_REQUIRED_QWEN_FILES = (
    'config.json', 'generation_config.json', 'preprocessor_config.json',
    'tokenizer_config.json', 'vocab.json', 'merges.txt',
    'speech_tokenizer/config.json', 'speech_tokenizer/preprocessor_config.json',
)


def complete_qwen_snapshot(folder):
    import json
    from pathlib import Path
    folder = Path(folder)
    try:
        if not all((folder / name).is_file() and (folder / name).stat().st_size > 0
                   for name in _REQUIRED_QWEN_FILES):
            return False
        for location in (folder, folder / 'speech_tokenizer'):
            weights = location / 'model.safetensors'
            if weights.is_file() and weights.stat().st_size > 0:
                continue
            index = json.loads((location / 'model.safetensors.index.json').read_text())
            shards = set(index['weight_map'].values())
            if not shards:
                return False
            for name in shards:
                path = Path(name)
                if path.is_absolute() or '..' in path.parts:
                    return False
                target = location / path
                if not target.is_file() or target.stat().st_size == 0:
                    return False
        return True
    except (OSError, ValueError, TypeError, KeyError):
        return False


def local_qwen_snapshot(repo):
    from huggingface_hub import snapshot_download, scan_cache_dir
    from huggingface_hub.errors import LocalEntryNotFoundError, CacheNotFound
    try:
        folder = snapshot_download(repo, local_files_only=True)
        if complete_qwen_snapshot(folder):
            return folder
    except (LocalEntryNotFoundError, OSError):
        pass
    # A different revision may be complete even when the cached main ref is partial.
    try:
        cache = scan_cache_dir()
    except (OSError, CacheNotFound):
        return None
    for cached in cache.repos:
        if cached.repo_id != repo or cached.repo_type != 'model':
            continue
        for revision in sorted(cached.revisions, key=lambda item: item.last_modified, reverse=True):
            if complete_qwen_snapshot(revision.snapshot_path):
                return str(revision.snapshot_path)
    return None


def resolve_qwen_snapshot(repo, progress=None):
    """Use complete local weights without performing any network request."""
    from pathlib import Path
    from huggingface_hub import HfApi
    from requests import RequestException
    from fastapi import HTTPException
    if progress:
        progress.check()
    folder = local_qwen_snapshot(repo)
    if folder:
        return folder
    if progress:
        progress.update('checking_model')
    try:
        info = HfApi().model_info(repo, timeout=10)
    except RequestException as exc:
        raise HTTPException(status_code=503, detail='O modelo local está incompleto e a consulta de download falhou ou excedeu 10 segundos. Verifique a conexão.') from exc
    if progress:
        progress.update('downloading')
    folder = None
    for entry in info.siblings:
        if not entry.rfilename.endswith(('.json', '.safetensors', '.txt', '.model')):
            continue
        if progress:
            progress.check()
        path = download_file(repo, entry.rfilename, info.sha, progress)
        if entry.rfilename == 'config.json':
            folder = str(Path(path).parent)
    if folder is None or not complete_qwen_snapshot(folder):
        raise HTTPException(status_code=503, detail='Os arquivos do modelo estão incompletos. Conclua o download antes de gerar a locução.')
    return folder
