{ pkgs }:
let
  # Speech recognition stays on the CPU and does not acquire an SDL window,
  # Python Torch runtime, GPU driver, or network service.
  whisper = pkgs.whisper-cpp.override {
    cudaSupport = false;
    rocmSupport = false;
    vulkanSupport = false;
    withSDL = false;
    withFFmpegSupport = false;
  };
  whisperModel = pkgs.runCommand "jarvis-whisper-base-q5_1" {
    model = pkgs.fetchurl {
      url = "https://huggingface.co/ggerganov/whisper.cpp/resolve/f281eb45af861ab5e5297d23694b7d46e090c02c/ggml-base-q5_1.bin";
      hash = "sha256-Qi8a5FKt5vMKAE1+XGpDGV5EM7w3C/I/rJzFkfAaiJg=";
    };
    modelCard = pkgs.fetchurl {
      url = "https://huggingface.co/ggerganov/whisper.cpp/raw/f281eb45af861ab5e5297d23694b7d46e090c02c/README.md";
      hash = "sha256-3+QLhXzHFr+aeoNOwaXCMMLfoOIHSqGWdn5+9eiVBH0=";
    };
    modelLicense = pkgs.fetchurl {
      url = "https://raw.githubusercontent.com/openai/whisper/25639fc17ddc013d56c594bfbf7644f2185fad84/LICENSE";
      hash = "sha256-tdZaWQYOaMT/lA4e3fpvlLLWj99Y7X9N1XchyZfjXp0=";
    };
    meta = {
      description = "Quantized multilingual Whisper base speech recognition model";
      homepage = "https://huggingface.co/ggerganov/whisper.cpp";
      license = pkgs.lib.licenses.mit;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$out"
    cp "$model" "$out/ggml-base-q5_1.bin"
    cp "$modelCard" "$out/MODEL_CARD.md"
    cp "$modelLicense" "$out/LICENSE"
    test "$(wc -c < "$out/ggml-base-q5_1.bin")" -eq 59707625
  '';
  vadModel = pkgs.runCommand "jarvis-silero-vad-5.1.2" {
    model = pkgs.fetchurl {
      url = "https://raw.githubusercontent.com/snakers4/silero-vad/6478567951ae5c9979ad7b234185b5515f4be7a1/src/silero_vad/data/silero_vad.onnx";
      hash = "sha256-JiOilT9v89LB5hdAxs23FoEzR5smff7xFKSjzFvdeI8=";
    };
    modelCard = pkgs.fetchurl {
      url = "https://raw.githubusercontent.com/snakers4/silero-vad/6478567951ae5c9979ad7b234185b5515f4be7a1/README.md";
      hash = "sha256-qpQd8OC6/THiKibg9TDcFoHVcWoKUTtJB23TPuzoK4U=";
    };
    modelLicense = pkgs.fetchurl {
      url = "https://raw.githubusercontent.com/snakers4/silero-vad/6478567951ae5c9979ad7b234185b5515f4be7a1/LICENSE";
      hash = "sha256-LmPpo4tuj8DHvDfOF0ysoYYocIVsba9Wl8+3heklUgs=";
    };
    meta = {
      description = "Small stateful CPU Silero voice activity detection model";
      homepage = "https://github.com/snakers4/silero-vad/tree/6478567951ae5c9979ad7b234185b5515f4be7a1";
      license = pkgs.lib.licenses.mit;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$out"
    cp "$model" "$out/silero_vad.onnx"
    cp "$modelCard" "$out/MODEL_CARD.md"
    cp "$modelLicense" "$out/LICENSE"
    test "$(wc -c < "$out/silero_vad.onnx")" -eq 2327524
  '';
in {
  inherit whisper whisperModel vadModel;
}
