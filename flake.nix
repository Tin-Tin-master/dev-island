{
  description = "Dev Island — a floating Linux workspace and KDE Plasma 6 panel";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/f68407657ad294471eb4b2e65d193df26edf729f";
  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      eachSystem = nixpkgs.lib.genAttrs systems;
      makePkgs = system: import nixpkgs { inherit system; };
      mediaPluginPath = pkgs: "${pkgs.qt6.qtmultimedia}/${pkgs.qt6.qtbase.qtPluginPrefix}";
      qmlImportPath = pkgs: web:
        pkgs.lib.makeSearchPath pkgs.qt6.qtbase.qtQmlPrefix (
          [ pkgs.qt6.qtdeclarative pkgs.qt6.qtwayland pkgs.qt6.qtmultimedia pkgs.kdePackages.prison ]
          ++ pkgs.lib.optionals web [ pkgs.qt6.qtwebengine pkgs.qt6.qtwebchannel ]
        );
    in {
      packages = eachSystem (system:
        let pkgs = makePkgs system;
          jarvisRuntime = import ./nix/jarvis-runtime.nix { inherit pkgs; };
          makeIsland = web: pkgs.stdenv.mkDerivation {
            pname = "dev-island";
            version = "1.0.0";
            src = pkgs.lib.cleanSourceWith {
              src = ./.;
              filter = path: type:
                let name = baseNameOf path;
                in pkgs.lib.cleanSourceFilter path type
                  && !(dirOf (toString path) == toString ./. && builtins.elem name [ "README.md" "README_HY.md" ])
                  && !(name == "build" || pkgs.lib.hasPrefix "build-" name
                    || builtins.elem name [ ".idea" ".agents" ".aws" ".codex" ] || name == "panel-report.json" || name == ".env" || name == "__pycache__" || pkgs.lib.hasSuffix ".pyc" name
                    || pkgs.lib.hasPrefix "VALIDATION" name
                    || pkgs.lib.hasPrefix "validation-" name
                    || pkgs.lib.hasPrefix "result" name);
            };
            nativeBuildInputs = with pkgs; [ cmake ninja pkg-config nodejs python3 wayland-scanner qt6.wrapQtAppsHook ];
            buildInputs = with pkgs; [ qt6.qtbase qt6.qtdeclarative qt6.qtwayland qt6.qtmultimedia qt6.qtsvg glib wayland libxkbcommon libxcb
              kdePackages.layer-shell-qt kdePackages.libplasma kdePackages.kcalendarcore ] ++ pkgs.lib.optionals web [ pkgs.qt6.qtwebengine ];
            qtWrapperArgs = [
              "--prefix PATH : ${pkgs.lib.makeBinPath ([ pkgs.kdePackages.kpackage pkgs.flatpak pkgs.dbus pkgs.desktop-file-utils pkgs.kdePackages.kservice ] ++ jarvisRuntime.tools)}"
              "--prefix QML_IMPORT_PATH : ${qmlImportPath pkgs web}"
              "--prefix QT_PLUGIN_PATH : ${mediaPluginPath pkgs}"
            ];
            cmakeFlags = [ "-DISLAND_REQUIRE_CALENDAR=ON" "-DISLAND_CALENDAR_ZONEINFO=${pkgs.tzdata}/share/zoneinfo" "-DISLAND_GIT_EXECUTABLE=${pkgs.gitMinimal}/bin/git" "-DISLAND_XWAYLAND=${pkgs.xwayland}/bin/Xwayland" "-DISLAND_JARVIS_PYTHON=${jarvisRuntime.python}/bin/python3" "-DISLAND_JARVIS_SERVICE_SCRIPT=${builtins.placeholder "out"}/share/dev-island/jarvis/island_service.py" "-DISLAND_JARVIS_VOSK_MODEL=${jarvisRuntime.model}" "-DCMAKE_BUILD_TYPE=Release" "-DBUILD_TESTING=ON" "-DISLAND_MULTIMEDIA_PLUGIN_PATH=${mediaPluginPath pkgs}" "-DISLAND_WITH_NATIVE_TELEGRAM=ON" "-DISLAND_WITH_SPOTIFY_WEB=${if web then "ON" else "OFF"}" ]
              ++ pkgs.lib.optionals web [ "-DISLAND_BROWSER_EXECUTABLE=${pkgs.firefox}/bin/firefox" ];
            # QStringLiteral embeds paths as UTF-16. Explicit ASCII symlinks
            # retain these runtime dependencies in Nix's reference closure.
            postInstall = ''
              mkdir -p "$out/share/dev-island/runtime"
              ln -s ${pkgs.xwayland} "$out/share/dev-island/runtime/xwayland"
              ln -s ${jarvisRuntime.python} "$out/share/dev-island/runtime/python"
              ln -s ${jarvisRuntime.model} "$out/share/dev-island/runtime/model"
              ln -s ${jarvisRuntime.piper} "$out/share/dev-island/runtime/piper"
              ln -s ${jarvisRuntime.piperModel} "$out/share/dev-island/runtime/gor"
              ln -s ${jarvisRuntime.russianModel} "$out/share/dev-island/runtime/model-ru"
              ln -s ${jarvisRuntime.russianPiperModel} "$out/share/dev-island/runtime/denis"
              ln -s ${jarvisRuntime.whisper} "$out/share/dev-island/runtime/whisper"
              ln -s ${jarvisRuntime.whisperModel} "$out/share/dev-island/runtime/whisper-model"
              ln -s ${jarvisRuntime.vadModel} "$out/share/dev-island/runtime/vad-model"
            '' + pkgs.lib.optionalString web ''
              ln -s ${pkgs.firefox} "$out/share/dev-island/runtime/firefox"
            '';
            doCheck = true;
            nativeCheckInputs = [ pkgs.dbus pkgs.gitMinimal ];
            preCheck = ''
              export XDG_CACHE_HOME="$TMPDIR/dev-island-cache"
              export XDG_CONFIG_HOME="$TMPDIR/dev-island-config"
              export XDG_RUNTIME_DIR="$TMPDIR/dev-island-runtime"
              mkdir -p "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_RUNTIME_DIR"
              chmod 700 "$XDG_RUNTIME_DIR"
              export TZDIR="${pkgs.tzdata}/share/zoneinfo"
              export FONTCONFIG_FILE="${pkgs.makeFontsConf { fontDirectories = [ pkgs.dejavu_fonts ]; }}"
              export QML_IMPORT_PATH="${qmlImportPath pkgs web}''${QML_IMPORT_PATH:+:$QML_IMPORT_PATH}"
              export QT_PLUGIN_PATH="${mediaPluginPath pkgs}:${pkgs.qt6.qtbase}/${pkgs.qt6.qtbase.qtPluginPrefix}''${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}"
              export JARVIS_TEST_PIPER_COMMAND="${jarvisRuntime.piper}/bin/dev-island-piper-gor"
              export JARVIS_TEST_PIPER_MODEL="${jarvisRuntime.piperModel}/hy_AM-gor-medium.onnx"
              export JARVIS_TEST_PIPER_CONFIG="${jarvisRuntime.piperModel}/hy_AM-gor-medium.onnx.json"
              export JARVIS_TEST_PIPER_RU_MODEL="${jarvisRuntime.russianPiperModel}/ru_RU-denis-medium.onnx"
              export JARVIS_TEST_PIPER_RU_CONFIG="${jarvisRuntime.russianPiperModel}/ru_RU-denis-medium.onnx.json"
              export JARVIS_TEST_VOSK_RU_MODEL="${jarvisRuntime.russianModel}"
              export JARVIS_TEST_WHISPER_COMMAND="${jarvisRuntime.whisper}/bin/whisper-cli"
              export JARVIS_TEST_WHISPER_MODEL="${jarvisRuntime.whisperModel}/ggml-base-q5_1.bin"
              export JARVIS_TEST_VAD_MODEL="${jarvisRuntime.vadModel}/silero_vad.onnx"
            '';
            meta = {
              description = "Floating launcher and experimental full-panel Plasma island";
              mainProgram = "dev-island";
              platforms = pkgs.lib.platforms.linux;
            };
          };
        in {
          default = makeIsland true;
          web = makeIsland true;
          native = makeIsland false;
        });
      apps = eachSystem (system: {
        default = {
          type = "app";
          program = "${self.packages.${system}.default}/bin/dev-island";
        };
        web = {
          type = "app";
          program = "${self.packages.${system}.web}/bin/dev-island";
        };
        native = {
          type = "app";
          program = "${self.packages.${system}.native}/bin/dev-island";
        };
      });
      devShells = eachSystem (system:
        let pkgs = makePkgs system;
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.default ];
            packages = with pkgs; [ git gdb qt6.qttools ];
            shellHook = ''
              export QML_IMPORT_PATH="${qmlImportPath pkgs true}''${QML_IMPORT_PATH:+:$QML_IMPORT_PATH}"
              export QT_PLUGIN_PATH="${mediaPluginPath pkgs}:${pkgs.kdePackages.layer-shell-qt}/${pkgs.qt6.qtbase.qtPluginPrefix}:${pkgs.qt6.qtwayland}/${pkgs.qt6.qtbase.qtPluginPrefix}:${pkgs.qt6.qtbase}/${pkgs.qt6.qtbase.qtPluginPrefix}''${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}"
              echo "Dev Island: cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug"
            '';
          };
        });
      checks = eachSystem (system: { build = self.packages.${system}.default; });
    };
}
