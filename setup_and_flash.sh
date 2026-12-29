#!/usr/bin/env bash
set -euo pipefail

echo "=== Gemini Live Watch Setup & Flash (macOS / Linux) ==="
echo

read -r -p "Paste your Gemini API Key (AQ....): " API_KEY
read -r -p "iPhone Hotspot SSID [JOSEPH's iPhone]: " HOTSPOT_SSID
HOTSPOT_SSID="${HOTSPOT_SSID:-JOSEPH's iPhone}"
read -r -s -p "Hotspot Password for ${HOTSPOT_SSID}: " HOTSPOT_PASS
echo
read -r -p "Optional Home Wi-Fi SSID (leave blank to skip): " HOME_SSID
HOME_PASS=""
if [[ -n "$HOME_SSID" ]]; then
  read -r -s -p "Home Wi-Fi Password: " HOME_PASS
  echo
fi

# Escape backslashes and double quotes for C string literals
c_escape() {
  local s="$1"
  s="${s//\\/\\\\}"
  s="${s//\"/\\\"}"
  printf '%s' "$s"
}

API_KEY_ESC="$(c_escape "$API_KEY")"
HOTSPOT_SSID_ESC="$(c_escape "$HOTSPOT_SSID")"
HOTSPOT_CURLY_ESC="$(printf '%s' "$HOTSPOT_SSID_ESC" | sed "s/'/\\\\xE2\\\\x80\\\\x99/g")"
HOTSPOT_PASS_ESC="$(c_escape "$HOTSPOT_PASS")"
HOME_SSID_ESC="$(c_escape "$HOME_SSID")"
HOME_PASS_ESC="$(c_escape "$HOME_PASS")"

cat > include/secrets.h <<EOF
#pragma once

#define GEMINI_API_KEY "${API_KEY_ESC}"
#define GEMINI_LIVE_MODEL "gemini-live-1"
#define GEMINI_LIVE_VOICE "Fola"
#define GEMINI_LIVE_LANG  "en-US"
#define GEMINI_SYSTEM_INSTRUCTION \\
  "You are Gemini, a warm, concise voice assistant on the user's smartwatch. " \\
  "Keep replies brief, clear, and conversational (1-3 sentences unless asked for more)."

struct WifiCredential {
  const char* ssid;
  const char* password;
};

static const WifiCredential WIFI_NETWORKS[] = {
  {"${HOTSPOT_SSID_ESC}", "${HOTSPOT_PASS_ESC}"},
  {"${HOTSPOT_CURLY_ESC}", "${HOTSPOT_PASS_ESC}"},
EOF

if [[ -n "$HOME_SSID" ]]; then
  printf '  {"%s", "%s"},\n' "$HOME_SSID_ESC" "$HOME_PASS_ESC" >> include/secrets.h
fi

cat >> include/secrets.h <<'EOF'
};

static constexpr size_t WIFI_NETWORK_COUNT =
    sizeof(WIFI_NETWORKS) / sizeof(WIFI_NETWORKS[0]);
EOF

echo
echo "Saved include/secrets.h (gitignored). Building & flashing watch..."
pio run -t upload
echo
echo "Flash complete! Opening Serial Monitor (Ctrl+C to exit)..."
pio device monitor -b 115200
