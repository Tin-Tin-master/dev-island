<p align="center"><img src="preview/dev-island-banner.svg" alt="Dev Island for Linux" width="100%"></p>

# Dev Island 1.0.0

**English** · [Հայերեն](README_HY.md) &nbsp; | &nbsp; [Download 1.0.0](https://github.com/Tin-Tin-master/dev-island/releases/tag/v1.0.0)

Dev Island puts your shortcuts, music controls and terminal within reach of the same click. On KDE Plasma 6, a compact control in your top panel expands into a workspace. On other Linux desktops, open the workspace as a regular window. Jarvis adds optional typed and spoken commands.

[Install](#install) · [First run](#first-run) · [Jarvis](#jarvis) · [Inside the code](#inside-the-code) · [Build and test](#build-and-test) · [Troubleshooting](#troubleshooting)

## Install

| Where you want to use it | What to install | Where to open it |
| --- | --- | --- |
| Ubuntu, Fedora or another graphical Linux desktop | [Linux installer](https://github.com/Tin-Tin-master/dev-island/releases/download/v1.0.0/install-linux.sh) | **Dev Island (Floating)** in the applications menu |
| NixOS with KDE Plasma 6 | [Release package](https://github.com/Tin-Tin-master/dev-island/releases/download/v1.0.0/dev-island-1.0.0-install.tar.gz) via your Nix profile | **Dev Island** in the applications menu, then optionally switch to Panel |

### Linux desktop

Run this command in a terminal as your regular desktop user. It downloads the release script to the current directory and starts it.

```bash
curl -fL 'https://github.com/Tin-Tin-master/dev-island/releases/download/v1.0.0/install-linux.sh' -o install-linux.sh && bash install-linux.sh
```

The script uses Nix to build or fetch the pinned application and its dependencies. On a systemd machine without Nix, it downloads the official Nix 2.36.0 installer for your architecture, checks its SHA-256 and lets you review the system installation. That step can ask for administrator access. On a system without systemd, install Nix first. Allow several GiB for dependencies and additional space during a first build. [Read the installer](scripts/install-linux.sh)

Open **Dev Island (Floating)** when installation finishes. Its menu entry runs `--windowed --show` and selects software rendering when the Nix OpenGL driver directory is absent. You can use it on a desktop without Plasma.

### NixOS and Plasma 6

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  'https://github.com/Tin-Tin-master/dev-island/releases/download/v1.0.0/dev-island-1.0.0-install.tar.gz#default'
```

Choose **Dev Island** in the applications menu or run `dev-island --show`. To put it in your panel, follow the steps under [Panel mode](#panel-mode).

<details>
<summary>Installing from a downloaded archive</summary>

Save the release file as `~/Downloads/dev-island-1.0.0-install.tar.gz`, then run this command. Nix reads the archive directly and downloads any missing dependencies.

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  "tarball+file://$HOME/Downloads/dev-island-1.0.0-install.tar.gz#default"
```

</details>

**Compatibility.** The flake targets `x86_64-linux` and `aarch64-linux`. The packaged 1.0.0 executable opened a 560 × 700 Floating window on virtual X11 displays in isolated Ubuntu 22.04.5 and Fedora 44 x86_64 containers. Both used a read-only copy of the Nix store and software rendering. The 1.0.0 Nix build passed all 40 CTest groups. ARM64, hardware graphics, embedded apps, audio devices and native Plasma integration require separate checks on the target desktop.

## First run

[![The Main page with system activity, applications and shortcut cards](preview/main-menu.png)](preview/main-menu.png)

*Main with example shortcuts and test data. Select an image to view it at full size.*

| Open | Try it |
| --- | --- |
| **Main** | Check system activity, open the calendar or clipboard, and jump to a saved shortcut. Use **Customize** to arrange dashboard items. |
| **Shortcuts** | Add an application, command or project. A project shortcut keeps its working folder with its launch actions. Use groups to keep related shortcuts together. |
| **Music** | Play a local track or start an MPRIS-compatible player, then control playback from Island. Available controls depend on what the player exposes. |
| **Terminal** | Open a shell in the workspace. Commands run with your desktop user's permissions. |
| **+ → Add installed application…** | Pick an application from your desktop menu to give it a section. Hosting capabilities depend on the application. Native Telegram needs an installed Telegram Desktop and native Notion uses its installed Flatpak. |
| **Jarvis** | Ask a local calculation, connect your account for a conversation, or use the microphone for a desktop command. |

| Three-column shortcuts | Coucou appearance |
| :---: | :---: |
| [![Three equal columns of shortcut cards](preview/equal-shortcuts.png)](preview/equal-shortcuts.png) | [![Two-column shortcut cards in the Coucou style](preview/coucou.png)](preview/coucou.png) |

### Panel mode

On a compatible Plasma 6 desktop, open **Settings → Modes & startup…**, select your native top panel, then choose **Switch to Panel**. Island makes a timestamped backup before changing that panel. Expand Island from the compact control and choose **Switch to Floating** to return to the window. The same settings page controls startup at login.

For a terminal installation, run `dev-island --inspect-panels` first. Use the numeric ID reported for **your** top panel with `dev-island --enable-panel-mode <id>`. To remove the integration, open Floating and select **Remove Island from panel**, or run `dev-island --disable-panel-mode <id>`. The panel operation reports its backup path. The 1.0.0 full-panel widget ID is `com.tigran.devisland.fullpanel.v100`.

## Jarvis

1. Open **Settings → Jarvis**, enable **Enable Jarvis**, choose **Hermes Agent** and **Local speech recognition and playback**, then select **Apply**.
2. On the Jarvis page, type `Сколько будет 23 + 19?`. The local calculator can return **42** before you connect a conversation provider.
3. For ChatGPT conversations, run the following script **from the extracted release source or a checkout**. Complete the sign-in in your browser, then ask a question in Jarvis.

   ```bash
   bash scripts/install-hermes.sh --connect
   ```

4. For voice input, choose your microphone and apply the change. **Test microphone** checks the input level for eight seconds. **Talk** listens for one instruction. The separate **Listen for the wake word** option enables hands-free activation. For mixed commands such as `Открывай Telegram`, select **Russian + English · local**. Desktop actions require **Full computer access** and a usable target application.
5. Enable **Speak replies** to hear answers. Select the system voice, Armenian **Gor** or Russian **Denis**. Local recognition and playback run on your machine. Hermes sends conversational requests through your connected ChatGPT account. With full access, Hermes can also use terminal and file tools as your Linux user.

The packaged speech runtime includes Vosk, a multilingual Whisper model, voice activity detection and Piper voices. Hermes installs separately. The optional Telegram bot accepts private messages from its configured owner and needs its own connection credentials.

### Optional accounts and apps

| Integration | How to connect it |
| --- | --- |
| **Codex, Claude Code, ChatGPT, OpenRouter** | Open the **+** section manager and add the provider you want. Choose **Web** to open its site. **Terminal** uses the installed Codex or Claude CLI and its own sign-in. Native ChatGPT chat uses a signed-in Codex CLI. Native OpenRouter chat takes your own API key for the session. Jarvis has its own Hermes connection. |
| **Spotify** | For an already running Spotify player, open **Music → Player & lyrics**. To browse playlists inside Island, enter your Spotify Developer Client ID, register the exact redirect URI shown in the app, then choose **Connect Spotify**. **Save sign-in in KWallet** is optional. |
| **Telegram and Notion** | Install Telegram Desktop or the supported Notion Flatpak before opening its section. The embedded session uses its own profile. Sign in inside Island when prompted. [Native app setup in Armenian](NATIVE_APPS_HY.md) |

## Inside the code

Dev Island has two QML entry points. The standalone Qt application owns the Floating window, while a Plasma applet hosts the Panel interface. Both use shared page components and C++ services for shortcuts, media, settings and assistant state.

| Path | What to look for |
| --- | --- |
| [src/main.cpp](src/main.cpp) and [qml/Main.qml](qml/Main.qml) | Command-line handling, window setup, single-instance behavior and the Floating UI. |
| [panel/full/package/contents/ui](panel/full/package/contents/ui/) and [panel/plugin](panel/plugin/) | The native panel host, reusable workspace pages and the QML plugin that exposes C++ objects to Plasma. |
| [src/Backend.cpp](src/Backend.cpp) and [src/PanelManager.cpp](src/PanelManager.cpp) | Shortcut operations and service wiring, panel inspection, backups and widget installation. |
| [src/NativeAppSession.cpp](src/NativeAppSession.cpp) and [src/TerminalSession.cpp](src/TerminalSession.cpp) | Process and display lifecycles for hosted apps, and the pseudo-terminal behind the Terminal page. |
| [src/JarvisController.cpp](src/JarvisController.cpp) and [jarvis/island_service.py](jarvis/island_service.py) | The Qt controller starts a Python worker and exchanges newline-delimited JSON over its process streams. The worker routes text, voice and owner-authorized Telegram requests. |
| [jarvis/hermes_bridge.py](jarvis/hermes_bridge.py) and [jarvis/hermes_worker.py](jarvis/hermes_worker.py) | Conversation context, the Hermes subprocess and replies to the service. |
| [flake.nix](flake.nix), [nix](nix/) and [CMakeLists.txt](CMakeLists.txt) | Pinned dependencies, speech models, Qt modules, desktop and Plasma packages, and test registration. |

**Follow one request.** Sending a calculation from the Jarvis page gives the C++ controller a text request. The Python service recognizes the calculation locally and emits a reply tagged with the request ID. The controller updates its messages and QML displays the result. A conversational question takes the Hermes branch in that same worker. [Jarvis page](panel/full/package/contents/ui/JarvisPane.qml) · [Local calculator](jarvis/island_calculator.py)

### Local files

Paths below use the default XDG locations. To find the active shortcut configuration with the Nix profile installation, run `dev-island --print-config`.

| Location | Contents |
| --- | --- |
| `~/.config/dev-island/items.json` | Shortcuts and projects |
| `~/.config/dev-island/settings.json` and `mode.json` | Preferences and the selected presentation |
| `~/.config/dev-island/panel-backups/` | Timestamped Plasma configuration backups |
| `~/.local/share/dev-island/jarvis/` | Jarvis state, including conversation history |
| `~/.local/share/dev-island-linux/package` | Persistent link to the application installed by the generic Linux script |

## Build and test

To build the published sources with the package's Qt, Python and model dependencies, clone the release and run Nix from the project root.

```bash
git clone --branch v1.0.0 https://github.com/Tin-Tin-master/dev-island.git
cd dev-island
nix --extra-experimental-features 'nix-command flakes' build "path:$PWD#default" --option cores 4
./result/bin/dev-island --version
```

The expected version is `dev-island 1.0.0`. The default build enables embedded web pages and runs the registered CTest suite when building from source. The `native` flake output omits Qt WebEngine. Tests cover C++ behavior, QML interactions, Plasma management scripts and the Python assistant. [Qt and integration tests](tests/) · [Jarvis tests](jarvis/tests/)

For a C++ or QML change, start the development shell and keep a separate Debug build directory. The local CMake defaults enable a smaller feature set than the packaged release.

```bash
nix --extra-experimental-features 'nix-command flakes' develop
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

The base build requires a C++20 compiler, CMake 3.24+ and Qt 6.5+. Full native app hosting and embedded web pages require Qt 6.8+ with Wayland Compositor and WebEngine Quick. The Nix build supplies the other KDE, multimedia and runtime dependencies.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The terminal cannot find `dev-island` after using the Linux script | Launch **Dev Island (Floating)** from the applications menu. To check that installation directly, run `"${XDG_DATA_HOME:-$HOME/.local/share}/dev-island-linux/package/bin/dev-island" --version`. |
| The panel selector is empty | Open **Modes & startup… → Refresh** in a Plasma 6 session with a top panel. On another desktop, use Floating. |
| A local calculation works but chat does not | Check the Hermes runtime and sign-in. The diagnostic below distinguishes local service startup from a live account request. |
| Voice input stays silent | Apply the microphone selection and use **Test microphone** first. Check the PipeWire input level, then try **Talk**. |
| A desktop action is recognized but nothing opens | Check the Jarvis access setting and that the target app is installed. For a hosted app, check its own status in the corresponding section. |

From a source tree with a completed Nix build, run the diagnostic with its packaged Python. The first command checks local state and arithmetic (`241 + 128 = 369`). The second adds one short request through the connected ChatGPT account.

```bash
./result/share/dev-island/runtime/python/bin/python3 scripts/jarvis-check.py
./result/share/dev-island/runtime/python/bin/python3 scripts/jarvis-check.py --live
```

### Upgrading from 0.35.0

Finish any work in Island’s terminal and close the running Floating instance. If you used the generic Linux installer, run the 1.0.0 Linux command above to update the existing launcher. For an existing Nix profile installation, a pinned 0.35.0 URL still points to the old release. If Nix reports a file conflict, use `nix --extra-experimental-features 'nix-command flakes' profile list` to identify the old Dev Island entry, remove that entry with `profile remove`, then run the 1.0.0 profile command above. If you use the Plasma panel, enable the new widget on the same top panel ID. The panel installer recognizes the 0.35.0 widget and backs up the layout before replacing it.

### Removing the application

If you enabled the panel widget or login startup, turn them off in **Settings → Modes & startup…** first. For the generic Linux installer, remove the `dev-island-linux/package` symlink and the `applications/com.tigran.devisland.Windowed.desktop` entry under `${XDG_DATA_HOME:-$HOME/.local/share}`. For the Nix profile installation, use `nix --extra-experimental-features 'nix-command flakes' profile list` to find the installed name and remove that entry with `nix --extra-experimental-features 'nix-command flakes' profile remove <name>`. Your workspace settings and Jarvis history live in the separate directories listed above.

## License

Dev Island is distributed under the [MIT License](LICENSE). The repository includes upstream notices for libvterm, Coucou and speech components, and model cards for the bundled voices. [Third-party licenses and notices](third_party/)
