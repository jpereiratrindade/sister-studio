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
