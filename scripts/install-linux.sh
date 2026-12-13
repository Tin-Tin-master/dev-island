#!/usr/bin/env bash
# Install Dev Island Floating for a desktop user on Linux.
set -euo pipefail

fail() { printf '%s\n' "$*" >&2; exit 1; }

[[ $(uname -s) == Linux ]] || fail "Dev Island needs Linux."
arch=$(uname -m)
case $arch in
    x86_64) nix_installer_sha=650457665d09a3d06574656a10b870505ebd157faff00c62829927043414f88d ;;
    aarch64) nix_installer_sha=ef11bf8a12d3d62b7cb89a2f2f667b7ec9a44cd5f8c0ceb859b824207338a059 ;;
    *) fail "This release is packaged for x86_64 and aarch64 Linux." ;;
esac
[[ $EUID != 0 ]] || fail "Run this installer as your desktop user, without sudo."

work=$(mktemp -d)
desktop_tmp=''
cleanup() {
    rm -rf -- "$work"
    if [[ -n $desktop_tmp ]]; then rm -f -- "$desktop_tmp"; fi
}
trap cleanup EXIT

find_nix() {
    local candidate
    if command -v nix; then return; fi
    for candidate in "$HOME/.nix-profile/bin/nix" \
                     "/nix/var/nix/profiles/default/bin/nix"; do
        if [[ -x $candidate ]]; then printf '%s\n' "$candidate"; return; fi
    done
    return 1
}

if ! nix_bin=$(find_nix); then
    [[ -d /run/systemd/system ]] || fail "Install Nix for your distribution first, then run this script again. Automatic Nix setup needs a systemd system."
    command -v curl >/dev/null || fail "Install curl and run this script again."
    echo "Installing the Nix package manager. Its installer will show the system changes and may ask for sudo."
    curl --fail --show-error --location --retry 3 --proto '=https' \
        "https://releases.nixos.org/nix/nix-2.36.0/nix-installer-${arch}-linux" -o "$work/nix-installer"
    # Published by the corresponding upstream Nix 2.36.0 bootstrap script.
    (cd "$work" && printf '%s  nix-installer\n' "$nix_installer_sha" | sha256sum --check --status) \
        || fail "Could not verify the official Nix installer download."
    chmod 700 "$work/nix-installer"
    "$work/nix-installer" install
    nix_bin=$(find_nix) || fail "Open a new terminal and run this script again to use the new Nix installation."
fi

release='https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/dev-island-0.35.0-install.tar.gz'
data_dir=${XDG_DATA_HOME:-"$HOME/.local/share"}
install_dir="$data_dir/dev-island-linux"
applications="$data_dir/applications"
mkdir -p -- "$install_dir" "$applications"

# The persistent out-link also keeps the installed application alive during Nix GC.
"$nix_bin" --extra-experimental-features 'nix-command flakes' build \
    --option cores 4 --out-link "$install_dir/package" "$release#default"
program=$(readlink -f -- "$install_dir/package/bin/dev-island")
"$program" --version

# The packaged executable has a stable store path and needs no login-shell PATH.
# Software Qt Quick works on hosts without a Nix-compatible OpenGL driver.
launch="$program --windowed --show"
if [[ ! -d /run/opengl-driver/lib ]]; then
    launch="env QT_QUICK_BACKEND=software $launch"
fi
desktop_tmp=$(mktemp "$applications/.dev-island-windowed.XXXXXXXX")
cat > "$desktop_tmp" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Dev Island (Floating)
Comment=Open the Dev Island workspace in a window
Exec=$launch
Icon=applications-development
Terminal=false
Categories=Utility;Development;
DESKTOP
chmod 644 "$desktop_tmp"
mv -fT -- "$desktop_tmp" "$applications/com.tigran.devisland.Windowed.desktop"
desktop_tmp=''
echo "Installed. Open Dev Island (Floating) from your applications menu."
