# Optional Armenian Piper Gor voice

Voice: `hy_AM-gor-medium` (Armenian/Armenia), one speaker, 22050 Hz.

The voice is fetched separately by Nix, with fixed hashes. Its model-card text
is preserved verbatim in `MODEL_CARD`. The per-voice card identifies its dataset
license as GPL 2.0 and points to the author's repository. Do not infer the
voice's license from the aggregate repository's MIT label.

- Original author: https://huggingface.co/davit312/piper-TTS-Armenian
- Mirrored voice/card: https://huggingface.co/rhasspy/piper-voices/tree/0d907f158acc877ddeebcbf827659ee13bea8bcd/hy/hy_AM/gor/medium
- Model SHA-256: `1c91fc33fecbbfc6b7921f9d11fd7487a859053a3a1987147f5c361155b89e7c`
- Model JSON SHA-256: `01a8458d4ff226fac1b7dc7b1f619851fdbc8a9bd09d6a604e65e304c9600c2e`
- Model card SHA-256: `8aa657540385acbc6e651185eb60f162a9317ab1cce1d50ab08f9604975c401b`
- ONNX file size: 63511038 bytes; this is not a RAM measurement.

Piper engine: https://github.com/OHF-Voice/piper1-gpl (GPL-3.0).
The project-pinned Nixpkgs supplies version 1.4.2. The inference-only override
excludes training, HTTP-server and alignment extras. The local Gor wrapper
uses CPU inference with two intra-op threads and one inter-op thread, disables
ONNX thread-pool spinning, disables the CPU memory arena and memory-pattern
cache, and does not select CUDA. See `nix/jarvis-runtime.nix`
for the actual package, source patch and command.

Dev Island launches the engine as a separate, owned child process and releases
it after speaking. No Piper source or model is represented as authored by
Dev Island. Existing project licensing and other notices are preserved.
