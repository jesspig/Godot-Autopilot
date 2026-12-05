#!/usr/bin/env bash
set -euo pipefail

VERSION=""
PREFIX="${HOME}/.godot-autopilot/bin"
ARCHIVE=""
PROJECT=""
SKILLS_MODE=""
NO_VERIFY=0
NO_PLUGIN=0
DRY_RUN=0
GITHUB_BASE="${GDA_GITHUB_BASE:-https://github.com/jesspig/Godot-Autopilot/releases}"

usage() {
  printf 'usage: install.sh [--version V] [--prefix DIR] [--archive PATH] [--project DIR]\n'
  printf '                  [--skills | --skills-project] [--no-path] [--no-plugin]\n'
  printf '                  [--skip-checksum] [--dry-run]\n'
}

fail() {
  printf 'error: %s\n' "$*" >&2
  exit 2
}

while [ "$#" -gt 0 ]; do
  case "$1" in
    --version) VERSION="$2"; shift 2 ;;
    --prefix) PREFIX="$2"; shift 2 ;;
    --archive) ARCHIVE="$2"; shift 2 ;;
    --project) PROJECT="$2"; shift 2 ;;
    --skills)
      [ "$SKILLS_MODE" = "project" ] && fail "--skills and --skills-project are mutually exclusive"
      SKILLS_MODE="global"
      shift
      ;;
    --skills-project)
      [ "$SKILLS_MODE" = "global" ] && fail "--skills and --skills-project are mutually exclusive"
      SKILLS_MODE="project"
      shift
      ;;
    --no-path) shift ;;
    --no-plugin) NO_PLUGIN=1; shift ;;
    --skip-checksum) NO_VERIFY=1; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    --help|-h) usage; exit 0 ;;
    *) fail "unknown option: $1" ;;
  esac
done

find_project_root() {
  local dir="$1"
  while :; do
    if [ -f "$dir/project.godot" ]; then
      printf '%s\n' "$dir"
      return 0
    fi
    local parent
    parent="$(dirname "$dir")"
    if [ "$parent" = "$dir" ]; then return 1; fi
    dir="$parent"
  done
}

if [ -n "${GDA_PROJECT:-}" ] && [ -z "$PROJECT" ]; then PROJECT="$GDA_PROJECT"; fi
if [ -z "$PROJECT" ]; then
  if [ -f "$PWD/project.godot" ]; then
    PROJECT="$PWD"
  elif PROJECT="$(find_project_root "$PWD")"; then
    :
  else
    PROJECT=""
  fi
fi
if [ "$SKILLS_MODE" = "project" ] && [ -z "$PROJECT" ]; then
  fail "--skills-project requires a Godot project; pass --project <dir>"
fi

if [ -z "$VERSION" ]; then VERSION="${GDA_VERSION:-}"; fi
if [ -z "$VERSION" ] && [ -n "$ARCHIVE" ] && [ -d "$ARCHIVE" ] && [ -f "$ARCHIVE/VERSION" ]; then
  VERSION="$(tr -d ' \t\r\n' < "$ARCHIVE/VERSION")"
fi
if [ -z "$VERSION" ]; then
  fail "a release version is required; pass --version <version> or set GDA_VERSION"
fi
VERSION="${VERSION#v}"

os="${GDA_TEST_UNAME_S:-$(uname -s)}"
arch="${GDA_TEST_UNAME_M:-$(uname -m)}"
case "$os" in
  Darwin)
    case "$arch" in
      arm64) PLATFORM="macos-arm64"; EXT="tar.gz" ;;
      x86_64) PLATFORM="macos-x64"; EXT="tar.gz" ;;
      *) fail "unsupported macOS arch: $arch" ;;
    esac
    ;;
  Linux)
    [ "$arch" = "x86_64" ] || fail "unsupported Linux arch: $arch"
    if ldd --version 2>&1 | grep -qi musl; then PLATFORM="linux-x64-musl"; else PLATFORM="linux-x64"; fi
    EXT="tar.gz"
    ;;
  MINGW*|MSYS*|CYGWIN*) PLATFORM="windows-x64"; EXT="zip" ;;
  *) fail "unsupported OS: $os" ;;
esac
ASSET="gda-${VERSION}-${PLATFORM}.${EXT}"
CACHE_DIR="${HOME}/.godot-autopilot/cache/cli/${VERSION}/${PLATFORM}"
if [ "$EXT" = "zip" ]; then TARGET="$PREFIX/gda.exe"; else TARGET="$PREFIX/gda"; fi

mkdir -p "$CACHE_DIR"

if [ "$DRY_RUN" -eq 1 ]; then
  printf '[dry-run] bootstrap gda %s to %s\n' "$VERSION" "$TARGET"
  if [ -n "$ARCHIVE" ]; then printf '[dry-run] local archive: %s\n' "$ARCHIVE"; else printf '[dry-run] signed release asset: %s\n' "$ASSET"; fi
  printf '[dry-run] verify signature and checksum for %s\n' "$ASSET"
  printf '[dry-run] require signed sha256sums.txt and sha256sums.txt.sig\n'
  if [ -n "$PROJECT" ] && [ "$NO_PLUGIN" -eq 0 ]; then
    printf '[dry-run] %s install plugin --project %s\n' "$TARGET" "$PROJECT"
  else
    printf '[dry-run] plugin skipped\n'
  fi
  if [ "$SKILLS_MODE" = "global" ]; then
    printf '[dry-run] %s install skills --force\n' "$TARGET"
  elif [ "$SKILLS_MODE" = "project" ]; then
    printf '[dry-run] %s install skills --path %s --force\n' "$TARGET" "$PROJECT/.agents/skills"
  else
    printf '[dry-run] skills skipped\n'
  fi
  exit 0
fi

if [ -n "$ARCHIVE" ]; then
  if [ -d "$ARCHIVE" ]; then
    ARCHIVE_ASSET="$ARCHIVE/$ASSET"
    ARCHIVE_SUMS="$ARCHIVE/sha256sums.txt"
    ARCHIVE_SIG="$ARCHIVE/sha256sums.txt.sig"
  else
    ARCHIVE_ASSET="$ARCHIVE"
    ARCHIVE_SUMS="$(dirname "$ARCHIVE")/sha256sums.txt"
    ARCHIVE_SIG="$(dirname "$ARCHIVE")/sha256sums.txt.sig"
  fi
  [ -f "$ARCHIVE_ASSET" ] || fail "archive not found: $ARCHIVE_ASSET"
  sums="$ARCHIVE_SUMS"
  if [ ! -f "$sums" ]; then
    fail "checksum file missing: $sums"
  fi
  [ -f "$ARCHIVE_SIG" ] || fail "detached signature missing: $ARCHIVE_SIG"
  cp "$ARCHIVE_ASSET" "$CACHE_DIR/$ASSET"
  cp "$ARCHIVE_SUMS" "$CACHE_DIR/sha256sums.txt"
  cp "$ARCHIVE_SIG" "$CACHE_DIR/sha256sums.txt.sig"
else
  tag="v${VERSION}"
  if ! curl -fsSL --retry 2 --connect-timeout 15 "$GITHUB_BASE/download/$tag/sha256sums.txt" -o "$CACHE_DIR/sha256sums.txt"; then
    tag="$VERSION"
    curl -fsSL --retry 2 --connect-timeout 15 "$GITHUB_BASE/download/$tag/sha256sums.txt" -o "$CACHE_DIR/sha256sums.txt" || fail "cannot download signed manifest for gda $VERSION"
  fi
  curl -fsSL --retry 2 --connect-timeout 15 "$GITHUB_BASE/download/$tag/sha256sums.txt.sig" -o "$CACHE_DIR/sha256sums.txt.sig" || fail "detached signature is required for gda $VERSION"
  curl -fsSL --retry 2 --connect-timeout 15 "$GITHUB_BASE/download/$tag/$ASSET" -o "$CACHE_DIR/$ASSET" || fail "download failed for gda $VERSION ($PLATFORM)"
fi

command -v bun >/dev/null 2>&1 || fail "bun is required to verify the signed release manifest"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
bun "$SCRIPT_DIR/verify_release.ts" "$CACHE_DIR/sha256sums.txt" "$CACHE_DIR/sha256sums.txt.sig" "$CACHE_DIR/$ASSET" "$ASSET" || fail "signed release verification failed"

mkdir -p "$PREFIX"
TMP="${TARGET}.new-$$"
BACKUP=""
cp "$CACHE_DIR/$ASSET" "$TMP"
chmod +x "$TMP"
if [ -f "$TARGET" ]; then
  BACKUP="${TARGET}.old-$(date +%s)"
  mv "$TARGET" "$BACKUP"
fi
if ! mv "$TMP" "$TARGET"; then
  [ -z "$BACKUP" ] || mv "$BACKUP" "$TARGET" || true
  rm -f "$TMP"
  fail "failed to place the verified CLI; previous version was restored"
fi

if [ -z "${GDA_NO_PATH:-}" ]; then
  case "${SHELL:-}" in
    *zsh*) PROFILE="$HOME/.zshrc" ;;
    *bash*) PROFILE="$HOME/.bashrc" ;;
    *) PROFILE="$HOME/.profile" ;;
  esac
  PATH_MARKER="# >>> godot-autopilot cli >>>"
  PATH_END_MARKER="# <<< godot-autopilot cli <<<"
  PATH_LINE="export PATH=\"$PREFIX:\$PATH\""
  if [ ! -f "$PROFILE" ] || ! grep -Fq "$PATH_MARKER" "$PROFILE"; then
    printf '\n%s\n%s\n%s\n' "$PATH_MARKER" "$PATH_LINE" "$PATH_END_MARKER" >> "$PROFILE"
    printf 'updated PATH in %s\n' "$PROFILE"
  fi
fi

printf 'verified and installed gda %s to %s\n' "$VERSION" "$TARGET"

if [ -n "$PROJECT" ] && [ "$NO_PLUGIN" -eq 0 ]; then
  "$TARGET" install plugin --project "$PROJECT"
  [ -f "$PROJECT/addons/godot-autopilot/godot-autopilot.gdextension" ] || fail "plugin install did not produce godot-autopilot.gdextension"
else
  printf 'plugin: skipped\n'
fi

if [ "$SKILLS_MODE" = "global" ]; then
  "$TARGET" install skills --force
elif [ "$SKILLS_MODE" = "project" ]; then
  "$TARGET" install skills --path "$PROJECT/.agents/skills" --force
else
  printf 'skills: skipped\n'
fi

printf 'next: %s --version\n' "$TARGET"