#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
plugin_dir="${HOME}/.local/lib/hyprland-plugins"

make -C "${repo_dir}/src" all
install -Dm755 "${repo_dir}/src/hyprbars.so" "${plugin_dir}/beos-hyprbars.so"

if command -v hyprctl >/dev/null 2>&1; then
  hyprctl plugin unload "${plugin_dir}/beos-hyprbars.so" >/dev/null 2>&1 || true
  hyprctl plugin load "${plugin_dir}/beos-hyprbars.so" >/dev/null
  hyprctl reload >/dev/null
  hyprctl configerrors
fi

printf 'Installed %s\n' "${plugin_dir}/beos-hyprbars.so"
