#!/usr/bin/env bash
# Sakura Online Backend deployment helper for Ubuntu 24.04 (/srv/sakura-online)
set -euo pipefail

APP_DIR="${APP_DIR:-/srv/sakura-online}"
NODE_BIN="${NODE_BIN:-/opt/node-v22/bin}"
export PATH="${NODE_BIN}:${PATH}"

cd "${APP_DIR}"

ENV_FILE="${APP_DIR}/.env"
if [[ ! -f "${ENV_FILE}" ]] || ! grep -Eq '^[[:space:]]*(export[[:space:]]+)?SAKURA_JWT_SECRET=["\x27]?[^[:space:]#"\x27]+' "${ENV_FILE}"; then
  touch "${ENV_FILE}"
  chmod 600 "${ENV_FILE}"
  JWT_SECRET="$(node -e "console.log(require('node:crypto').randomBytes(32).toString('hex'))")"
  if [[ -s "${ENV_FILE}" ]] && [[ "$(tail -c 1 "${ENV_FILE}" | wc -l)" -eq 0 ]]; then
    printf '\n' >> "${ENV_FILE}"
  fi
  printf 'SAKURA_JWT_SECRET=%s\n' "${JWT_SECRET}" >> "${ENV_FILE}"
  echo "[INFO] Generated persistent SAKURA_JWT_SECRET in ${ENV_FILE}."
fi
chmod 600 "${ENV_FILE}"

DROPIN_DIR="/etc/systemd/system/sakura-online.service.d"
DROPIN_FILE="/etc/systemd/system/sakura-online.service.d/env.conf"
sudo mkdir -p "${DROPIN_DIR}"
printf '[Service]\nEnvironmentFile=-%s/.env\n' "${APP_DIR}" | sudo tee "${DROPIN_FILE}" >/dev/null

npm install --no-audit --no-fund
npm run build
sudo systemctl daemon-reload
sudo systemctl restart sakura-online.service
sleep 1
systemctl is-active --quiet sakura-online.service
echo "[OK] sakura-online.service restarted and healthy."
