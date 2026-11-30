#!/usr/bin/env bash
set -euo pipefail

platform=${PLATFORM:?PLATFORM is required}
if [[ "$platform" != ps5 ]]; then
  echo "::error::Only the ps5 platform is supported"
  exit 1
fi

variable=PS5_PAYLOAD_SDK
wrapper=prospero-clang
default_repo=https://github.com/ps5-payload-dev/sdk

export_sdk() {
  local sdk=$1
  echo "Using PS5 payload SDK at $sdk"
  printf '%s=%s\n' "$variable" "$sdk" >> "$GITHUB_ENV"
  printf 'path=%s\n' "$sdk" >> "$GITHUB_OUTPUT"
}

current=${!variable:-}
if [[ -n "$current" && -x "$current/bin/$wrapper" ]]; then
  export_sdk "$current"
  exit 0
fi

target="$PWD/.sdk/ps5"
if [[ -x "$target/bin/$wrapper" ]]; then
  export_sdk "$target"
  exit 0
fi
if [[ -x "$target/.installed/bin/$wrapper" ]]; then
  export_sdk "$target/.installed"
  exit 0
fi

if [[ -n "${SDK_URL:-}" ]]; then
  archive="$RUNNER_TEMP/ps5-payload-sdk.archive"
  curl -fsSL --retry 3 --retry-delay 2 -o "$archive" "$SDK_URL"
  mkdir -p "$target"
  case "$SDK_URL" in
    *.zip) unzip -q "$archive" -d "$target" ;;
    *.tar.gz|*.tgz) tar -xzf "$archive" -C "$target" ;;
    *.tar.xz|*.txz) tar -xJf "$archive" -C "$target" ;;
    *) tar -xf "$archive" -C "$target" ;;
  esac
  found=$(find "$target" -maxdepth 5 -path "*/bin/$wrapper" -type f -print -quit)
  if [[ -z "$found" ]]; then
    echo "::error::SDK archive does not contain bin/$wrapper"
    exit 1
  fi
  root=$(dirname "$(dirname "$found")")
  if [[ "$root" != "$target" ]]; then
    shopt -s dotglob
    mv "$root"/* "$target"/
    shopt -u dotglob
    rm -rf "$root"
  fi
  export_sdk "$target"
  exit 0
fi

repo=${SDK_REPO:-$default_repo}
ref=${SDK_REF:-}
mkdir -p "$(dirname "$target")"
clone_args=(--depth 1)
if [[ -n "$ref" ]]; then clone_args+=(--branch "$ref"); fi

# The SDK's Makefile installs a self-contained toolchain under DESTDIR.
if ! git clone "${clone_args[@]}" "$repo" "$target"; then
  echo "::error::Could not clone $repo"
  exit 1
fi

root="$target/.installed"
make -C "$target" DESTDIR="$root" install
if [[ ! -x "$root/bin/$wrapper" ]]; then
  echo "::error::SDK installation did not produce bin/$wrapper"
  exit 1
fi
export_sdk "$root"
