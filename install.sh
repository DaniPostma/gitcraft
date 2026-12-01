#!/usr/bin/env bash
set -euo pipefail

REPO="${GITCRAFT_REPO:-DaniPostma/gitcraft}"
PREFIX="${GITCRAFT_PREFIX:-$HOME/.local/bin}"
VERSION="${GITCRAFT_VERSION:-latest}"

OS="$(uname -s | tr '[:upper:]' '[:lower:]')"
ARCH="$(uname -m)"

case "$OS" in
  linux) OS_TAG="linux" ;;
  darwin) OS_TAG="macos" ;;
  *) echo "Unsupported OS: $OS" >&2; exit 1 ;;
esac

case "$ARCH" in
  x86_64|amd64) ARCH_TAG="x86_64" ;;
  arm64|aarch64) ARCH_TAG="aarch64" ;;
  *) echo "Unsupported architecture: $ARCH" >&2; exit 1 ;;
esac

ASSET="gitcraft-${OS_TAG}-${ARCH_TAG}.tar.gz"
if [[ "$VERSION" == "latest" ]]; then
  URL="https://github.com/${REPO}/releases/latest/download/${ASSET}"
else
  URL="https://github.com/${REPO}/releases/download/${VERSION}/${ASSET}"
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "Downloading ${URL}..."
curl -fsSL "$URL" -o "${TMP}/${ASSET}"
tar -xzf "${TMP}/${ASSET}" -C "$TMP"

mkdir -p "$PREFIX"
install -m 0755 "${TMP}/gitcraft" "${PREFIX}/gitcraft"
echo "Installed gitcraft to ${PREFIX}/gitcraft"
if ! command -v gitcraft >/dev/null 2>&1; then
  echo "Add ${PREFIX} to your PATH to run 'gitcraft' directly."
fi
