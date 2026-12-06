#!/usr/bin/env bash
set -euo pipefail

HOST="${1:-${CARDPUTER_ZERO_HOST:-192.168.199.179}}"
SSH_USER="${2:-${CARDPUTER_ZERO_USER:-pi}}"
TARGET="${SSH_USER}@${HOST}"
REMOTE_DIR="/tmp/cardputerzero-kandao-focus-deploy"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"
export PATH="/opt/homebrew/bin:/usr/local/bin:${PATH}"

shell_quote() {
  printf "'"
  printf "%s" "$1" | sed "s/'/'\\\\''/g"
  printf "'"
}

if [ -n "${CARDPUTER_ZERO_SUDO_PASSWORD:-${CARDPUTER_ZERO_PASSWORD:-}}" ]; then
  SUDO_PW="${CARDPUTER_ZERO_SUDO_PASSWORD:-${CARDPUTER_ZERO_PASSWORD:-}}"
  SUDO_PASSWORD_QUOTED="$(shell_quote "${SUDO_PW}")"
  REMOTE_SUDO_FUNC="run_sudo() { printf '%s\n' ${SUDO_PASSWORD_QUOTED} | sudo -S \"\$@\"; }"
else
  REMOTE_SUDO_FUNC='run_sudo() { sudo -n "$@"; }'
fi

SSH_CMD=(ssh -o StrictHostKeyChecking=no)
RSYNC_RSH="ssh -o StrictHostKeyChecking=no"
if [ -n "${CARDPUTER_ZERO_PASSWORD:-}" ]; then
  if ! command -v sshpass >/dev/null 2>&1; then
    echo "CARDPUTER_ZERO_PASSWORD requires sshpass" >&2
    exit 2
  fi
  export SSHPASS="${CARDPUTER_ZERO_PASSWORD}"
  SSH_CMD=(sshpass -e ssh -o StrictHostKeyChecking=no)
  RSYNC_RSH="sshpass -e ssh -o StrictHostKeyChecking=no"
fi

cd "$(dirname "$0")"

CONFIG_REPO_AUTOMATION=1 CardputerZero=y scons -j"${JOBS}"
if ! file dist/M5CardputerZero-KandaoFocus | grep -q 'ELF 64-bit.*ARM aarch64'; then
  echo "device build failed: dist/M5CardputerZero-KandaoFocus is not Linux AArch64" >&2
  file dist/M5CardputerZero-KandaoFocus >&2
  exit 1
fi

LOCAL_SHA="$(shasum -a 256 dist/M5CardputerZero-KandaoFocus | awk '{print $1}')"
BACKUP_TAG="kandao-focus-backup-$(date +%Y%m%d-%H%M%S)"

"${SSH_CMD[@]}" "${TARGET}" "rm -rf '${REMOTE_DIR}' && mkdir -p '${REMOTE_DIR}/bin' '${REMOTE_DIR}/applications' '${REMOTE_DIR}/share/images' '${REMOTE_DIR}/udev'"
rsync -az -e "${RSYNC_RSH}" dist/M5CardputerZero-KandaoFocus "${TARGET}:${REMOTE_DIR}/bin/"
rsync -az -e "${RSYNC_RSH}" applications/kandao-focus.desktop "${TARGET}:${REMOTE_DIR}/applications/"
rsync -az -e "${RSYNC_RSH}" share/images/kandao-focus.png "${TARGET}:${REMOTE_DIR}/share/images/"
rsync -az -e "${RSYNC_RSH}" packaging/99-kandao-focus.rules "${TARGET}:${REMOTE_DIR}/udev/"

"${SSH_CMD[@]}" "${TARGET}" "set -e
${REMOTE_SUDO_FUNC}
BACKUP_DIR=\"/home/${SSH_USER}/backups/${BACKUP_TAG}\"
mkdir -p \"\$BACKUP_DIR\"
for f in /usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus /usr/share/APPLaunch/applications/kandao-focus.desktop /usr/share/APPLaunch/share/images/kandao-focus.png /usr/lib/udev/rules.d/99-kandao-focus.rules; do
  if [ -f \"\$f\" ]; then
    cp -a \"\$f\" \"\$BACKUP_DIR/\"
  fi
done
run_sudo mkdir -p /usr/share/APPLaunch/bin /usr/share/APPLaunch/applications /usr/share/APPLaunch/share/images /usr/lib/udev/rules.d
run_sudo install -m 0755 '${REMOTE_DIR}/bin/M5CardputerZero-KandaoFocus' /usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus
run_sudo install -m 0644 '${REMOTE_DIR}/applications/kandao-focus.desktop' /usr/share/APPLaunch/applications/kandao-focus.desktop
run_sudo install -m 0644 '${REMOTE_DIR}/share/images/kandao-focus.png' /usr/share/APPLaunch/share/images/kandao-focus.png
run_sudo install -m 0644 '${REMOTE_DIR}/udev/99-kandao-focus.rules' /usr/lib/udev/rules.d/99-kandao-focus.rules
run_sudo udevadm control --reload-rules || true
run_sudo udevadm trigger --subsystem-match=usb || true
REMOTE_SHA=\"\$(sha256sum /usr/share/APPLaunch/bin/M5CardputerZero-KandaoFocus | awk '{print \$1}')\"
echo \"Backup directory: \$BACKUP_DIR\"
echo \"Deployed SHA-256: \$REMOTE_SHA\"
test \"\$REMOTE_SHA\" = '${LOCAL_SHA}'
systemctl --user restart APPLaunch.service
systemctl --user is-active APPLaunch.service"

echo "Deployed KandaoFocus to ${TARGET} (SHA-256: ${LOCAL_SHA})"
