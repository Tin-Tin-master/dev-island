{ pkgs }:
let
  recognition = import ./recognition-runtime.nix { inherit pkgs; };
  inherit (recognition) whisper whisperModel vadModel;
  pythonBase = pkgs.python3;
  pythonPackages = pythonBase.pkgs;
  wheel = {
    x86_64-linux = {
      url = "https://files.pythonhosted.org/packages/fc/ca/83398cfcd557360a3d7b2d732aee1c5f6999f68618d1645f38d53e14c9ff/vosk-0.3.45-py3-none-manylinux_2_12_x86_64.manylinux2010_x86_64.whl";
      hash = "sha256-JeAlCTxDmdcnj1Q1aO2MxUYKw6S/SMI2c6zh4l0mYZ8=";
    };
    aarch64-linux = {
      url = "https://files.pythonhosted.org/packages/a4/23/3130a69fa0bf4f5566a52e415c18cd854bf561547bb6505666a6eb1bb625/vosk-0.3.45-py3-none-manylinux2014_aarch64.whl";
      sha256 = "54efb47dd890e544e9e20f0316413acec7f8680d04ec095c6140ab4e70262704";
    };
  }.${pkgs.stdenv.hostPlatform.system} or (throw "Jarvis Vosk runtime supports x86_64-linux and aarch64-linux.");
  vosk = pythonPackages.buildPythonPackage {
    pname = "vosk";
    version = "0.3.45";
    format = "wheel";
    src = pkgs.fetchurl wheel;
    nativeBuildInputs = [ pkgs.autoPatchelfHook ];
    buildInputs = [ pkgs.stdenv.cc.cc.lib pkgs.zlib ];
    propagatedBuildInputs = with pythonPackages; [ cffi requests tqdm srt websockets ];
    pythonImportsCheck = [ "vosk" ];
    meta = {
      description = "Offline speech recognition API used by the optional Jarvis service";
      homepage = "https://alphacephei.com/vosk/";
      license = pkgs.lib.licenses.asl20;
      sourceProvenance = [ pkgs.lib.sourceTypes.binaryNativeCode ];
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  };
  model = pkgs.runCommand "jarvis-vosk-model-small-en-us-0.15" {
    src = pkgs.fetchurl {
      url = "https://alphacephei.com/vosk/models/vosk-model-small-en-us-0.15.zip";
      hash = "sha256-MPJiQsTrRJ+UjkLLMC3XpobLKaNCOoNn+Z/0F4CUJJg=";
    };
    nativeBuildInputs = [ pkgs.unzip ];
    meta = {
      description = "Small offline US English Vosk model for Jarvis wake word and dictation";
      homepage = "https://alphacephei.com/vosk/models";
      license = pkgs.lib.licenses.asl20;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$TMPDIR/model" "$out"
    unzip -q "$src" -d "$TMPDIR/model"
    cp -R "$TMPDIR/model/vosk-model-small-en-us-0.15/." "$out/"
    test -f "$out/am/final.mdl"
    test -f "$out/conf/model.conf"
    test -d "$out/graph"
  '';
  russianModel = pkgs.runCommand "jarvis-vosk-model-small-ru-0.22" {
    src = pkgs.fetchurl {
      url = "https://alphacephei.com/vosk/models/vosk-model-small-ru-0.22.zip";
      hash = "sha256-lh1f+YoX9Kpt5phk0Kpx+lusaCMB0rXRej8kxcmaRtQ=";
    };
    nativeBuildInputs = [ pkgs.unzip ];
    meta = {
      description = "Small offline Russian Vosk model for optional Jarvis dictation";
      homepage = "https://alphacephei.com/vosk/models";
      license = pkgs.lib.licenses.asl20;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$TMPDIR/model" "$out"
    unzip -q "$src" -d "$TMPDIR/model"
    cp -R "$TMPDIR/model/vosk-model-small-ru-0.22/." "$out/"
    test -f "$out/am/final.mdl"
    test -f "$out/conf/model.conf"
    test -d "$out/graph"
  '';
  # Keep Piper inference separate from the always-on Jarvis interpreter. The
  # package defaults include training, HTTP and alignment extras; none are
  # needed for a local voice and training would add Torch/Lightning to closure.
  piperCore = (pkgs.piper-tts.override {
    withTrain = false;
    withHTTP = false;
    withAlignment = false;
  }).overrideAttrs (old: {
    postPatch = (old.postPatch or "") + ''
      # The pinned 1.4.2 CLI parses --config but does not pass it to load().
      substituteInPlace src/piper/__main__.py \
        --replace-fail 'PiperVoice.load(model_path, use_cuda=args.cuda)' \
          'PiperVoice.load(model_path, config_path=args.config, use_cuda=args.cuda)'
      # OMP variables alone do not bound ONNX Runtime's own worker pools.
      # This engine is owned by Jarvis, with two inference threads and no spin.
      substituteInPlace src/piper/voice.py \
        --replace-fail 'sess_options=onnxruntime.SessionOptions(),' \
          'sess_options=_jarvis_cpu_session_options(),'
      cat >> src/piper/voice.py <<'PY'


def _jarvis_cpu_session_options():
    options = onnxruntime.SessionOptions()
    options.intra_op_num_threads = 2
    options.inter_op_num_threads = 1
    options.execution_mode = onnxruntime.ExecutionMode.ORT_SEQUENTIAL
    # Do not retain size-dependent activation arenas across reply fragments.
    options.enable_cpu_mem_arena = False
    options.enable_mem_pattern = False
    options.add_session_config_entry("session.intra_op.allow_spinning", "0")
    options.add_session_config_entry("session.inter_op.allow_spinning", "0")
    return options
PY
    '';
  });
  piper = pkgs.writeShellScriptBin "dev-island-piper-gor" ''
    export OMP_NUM_THREADS=2
    export OPENBLAS_NUM_THREADS=1
    export MKL_NUM_THREADS=1
    export NUMEXPR_NUM_THREADS=1
    exec ${piperCore}/bin/piper "$@"
  '';
  piperModel = pkgs.runCommand "jarvis-piper-gor-hy-am-medium" {
    voice = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/hy/hy_AM/gor/medium/hy_AM-gor-medium.onnx";
      hash = "sha256-HJH8M/7Lv8a3kh+dEf10h6hZBTo6GYcUf1w2EVW4nnw=";
    };
    config = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/hy/hy_AM/gor/medium/hy_AM-gor-medium.onnx.json";
      hash = "sha256-AahFjU/yJvrBt9x7H2GYUf28ipvQnWpgTmXjBMlgDC4=";
    };
    modelCard = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/hy/hy_AM/gor/medium/MODEL_CARD";
      hash = "sha256-iqZXVAOFrLxuZRGF62DxYqkxerHM4dUKsI+WBJdcQBs=";
    };
    meta = {
      description = "Gor Armenian local speech synthesis voice for the optional Jarvis reader";
      homepage = "https://huggingface.co/rhasspy/piper-voices/tree/0d907f158acc877ddeebcbf827659ee13bea8bcd/hy/hy_AM/gor/medium";
      # The per-voice card, not the mirror's top-level MIT metadata, applies.
      license = pkgs.lib.licenses.gpl2Only;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$out"
    cp "$voice" "$out/hy_AM-gor-medium.onnx"
    cp "$config" "$out/hy_AM-gor-medium.onnx.json"
    cp "$modelCard" "$out/MODEL_CARD"
    test -s "$out/hy_AM-gor-medium.onnx"
    test -s "$out/hy_AM-gor-medium.onnx.json"
  '';
  # Pin the older Denis voice: it uses the supported Piper 1.0 model format.
  # Newer upstream retrainings require a different engine; do not fetch main.
  russianPiperModel = pkgs.runCommand "jarvis-piper-denis-ru-ru-medium" {
    voice = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/ru/ru_RU/denis/medium/ru_RU-denis-medium.onnx";
      hash = "sha256-Ffq1bhGgl4WO4RVUXQ9pf8KjFsQaKRpTYjSfuHBBGwo=";
    };
    config = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/ru/ru_RU/denis/medium/ru_RU-denis-medium.onnx.json";
      hash = "sha256-gxyGDawLUHPqqBYQoKY47CPZCmz45fhxtEhcLOw3Z8g=";
    };
    modelCard = pkgs.fetchurl {
      url = "https://huggingface.co/rhasspy/piper-voices/resolve/0d907f158acc877ddeebcbf827659ee13bea8bcd/ru/ru_RU/denis/medium/MODEL_CARD";
      hash = "sha256-i11oXdgPitP4274cVrFrsICfAMFErzZC2887cH64nBI=";
    };
    meta = {
      description = "Denis Russian local reply voice for optional Jarvis speech";
      homepage = "https://huggingface.co/rhasspy/piper-voices/tree/0d907f158acc877ddeebcbf827659ee13bea8bcd/ru/ru_RU/denis/medium";
      license = pkgs.lib.licenses.cc0;
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  } ''
    mkdir -p "$out"
    cp "$voice" "$out/ru_RU-denis-medium.onnx"
    cp "$config" "$out/ru_RU-denis-medium.onnx.json"
    cp "$modelCard" "$out/MODEL_CARD"
    test -s "$out/ru_RU-denis-medium.onnx"
    test -s "$out/ru_RU-denis-medium.onnx.json"
  '';
  tools = [ pkgs.alsa-utils pkgs.espeak-ng pkgs.pipewire pkgs.ffmpeg-headless piper whisper ];
  # The microphone adapter imports these only when listening is enabled.
  # ONNX Runtime and NumPy are already used by the separate Piper reader.
  pythonEnv = pythonBase.withPackages (ps: [ vosk ps.telethon ps.aiogram ps.aiohttp ps.python-dotenv ps.psutil ps.numpy ps.onnxruntime ]);
  # Plasma loads the Island plugin directly and never executes the standalone
  # application's Qt wrapper. Keep audio-tool discovery with the interpreter
  # used by both presentation modes instead of relying on Plasma's PATH.
  python = pkgs.symlinkJoin {
    name = "jarvis-python-${pythonBase.version}";
    paths = [ pythonEnv ];
    nativeBuildInputs = [ pkgs.makeWrapper ];
    postBuild = ''
      rm -f "$out/bin/python" "$out/bin/python3" "$out/bin/python${pythonBase.pythonVersion}"
      makeWrapper "${pythonEnv}/bin/python3" "$out/bin/python3" \
        --prefix PATH : "${pkgs.lib.makeBinPath (tools ++ [ pythonEnv ])}" \
        --set DEV_ISLAND_PIPER_COMMAND "${piper}/bin/dev-island-piper-gor" \
        --set DEV_ISLAND_PIPER_MODEL "${piperModel}/hy_AM-gor-medium.onnx" \
        --set DEV_ISLAND_PIPER_CONFIG "${piperModel}/hy_AM-gor-medium.onnx.json" \
        --set DEV_ISLAND_PIPER_RU_MODEL "${russianPiperModel}/ru_RU-denis-medium.onnx" \
        --set DEV_ISLAND_PIPER_RU_CONFIG "${russianPiperModel}/ru_RU-denis-medium.onnx.json" \
        --set DEV_ISLAND_VOSK_RU_MODEL "${russianModel}" \
        --set DEV_ISLAND_WHISPER_COMMAND "${whisper}/bin/whisper-cli" \
        --set DEV_ISLAND_WHISPER_MODEL "${whisperModel}/ggml-base-q5_1.bin" \
        --set DEV_ISLAND_VAD_MODEL "${vadModel}/silero_vad.onnx"
      ln -s python3 "$out/bin/python"
      ln -s python3 "$out/bin/python${pythonBase.pythonVersion}"
    '';
    meta = {
      description = "Jarvis Python runtime with its pinned desktop audio tools";
      mainProgram = "python3";
      platforms = [ "x86_64-linux" "aarch64-linux" ];
    };
  };
in {
  inherit vosk model russianModel python tools piper piperCore piperModel russianPiperModel whisper whisperModel vadModel;
}
