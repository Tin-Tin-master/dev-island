# Local multilingual speech recognition

Dev Island uses these separately packaged upstream components. It does not
redistribute their model weights inside the source tarball. Nix fetches exact
revisions and checks their hashes; the installed model directories include
their model cards and original licenses.

| Component | Source | License |
| --- | --- | --- |
| whisper.cpp 1.8.4, CPU CLI | https://github.com/ggml-org/whisper.cpp | MIT |
| Multilingual Whisper base-q5_1 | https://huggingface.co/ggerganov/whisper.cpp/tree/f281eb45af861ab5e5297d23694b7d46e090c02c | MIT; original OpenAI Whisper model |
| Original Whisper model and license | https://github.com/openai/whisper | MIT |
| Silero VAD 5.1.2, streaming ONNX | https://github.com/snakers4/silero-vad/tree/6478567951ae5c9979ad7b234185b5515f4be7a1 | MIT |

The Nix package uses CPU-only ONNX Runtime and NumPy for the streaming detector.
They are imported only when that detector is started. Existing Vosk remains the
wake-word detector and the selectable legacy dictation implementation; its
packaging and notices remain in `nix/jarvis-runtime.nix`.

Exact model URLs, SHA-256 hashes, license downloads and byte counts are in
`nix/recognition-runtime.nix`. Synthetic audio regression fixtures include their
own generation/provenance notes under `jarvis/tests/fixtures/`.
