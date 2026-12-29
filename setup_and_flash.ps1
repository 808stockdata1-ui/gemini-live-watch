$ErrorActionPreference = "Stop"

Write-Host "=== Gemini Live Watch Setup & Flash (Windows) ===" -ForegroundColor Cyan
Write-Host ""

$apiKey = Read-Host "Paste your Gemini API Key (AQ....)"
$hotspotSsid = Read-Host "iPhone Hotspot SSID [JOSEPH's iPhone]"
if ([string]::IsNullOrWhiteSpace($hotspotSsid)) { $hotspotSsid = "JOSEPH's iPhone" }
$hotspotPassSec = Read-Host "Hotspot Password for $hotspotSsid" -AsSecureString
$hotspotPass = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
    [Runtime.InteropServices.Marshal]::SecureStringToBSTR($hotspotPassSec)
)

$homeSsid = Read-Host "Optional Home Wi-Fi SSID (leave blank to skip)"
$homePass = ""
if (-not [string]::IsNullOrWhiteSpace($homeSsid)) {
    $homePassSec = Read-Host "Home Wi-Fi Password" -AsSecureString
    $homePass = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
        [Runtime.InteropServices.Marshal]::SecureStringToBSTR($homePassSec)
    )
}

function Escape-CString([string]$s) {
    return $s.Replace('\', '\\').Replace('"', '\"')
}

$apiEsc = Escape-CString $apiKey
$hsSsidEsc = Escape-CString $hotspotSsid
$hsCurlyEsc = $hsSsidEsc.Replace("'", '\xE2\x80\x99')
$hsPassEsc = Escape-CString $hotspotPass
$homeLine = ""
if (-not [string]::IsNullOrWhiteSpace($homeSsid)) {
    $homeLine = "  {`"$(Escape-CString $homeSsid)`", `"$(Escape-CString $homePass)`"},`n"
}

$content = @"
#pragma once

#define GEMINI_API_KEY "$apiEsc"
#define GEMINI_LIVE_MODEL "gemini-live-1"
#define GEMINI_LIVE_VOICE "Fola"
#define GEMINI_LIVE_LANG  "en-US"
#define GEMINI_SYSTEM_INSTRUCTION \
  "You are Gemini, a warm, concise voice assistant on the user's smartwatch. " \
  "Keep replies brief, clear, and conversational (1-3 sentences unless asked for more)."

struct WifiCredential {
  const char* ssid;
  const char* password;
};

static const WifiCredential WIFI_NETWORKS[] = {
  {"$hsSsidEsc", "$hsPassEsc"},
  {"$hsCurlyEsc", "$hsPassEsc"},
$homeLine};

static constexpr size_t WIFI_NETWORK_COUNT =
    sizeof(WIFI_NETWORKS) / sizeof(WIFI_NETWORKS[0]);
"@

Set-Content -Path "include/secrets.h" -Value $content -Encoding UTF8
Write-Host "`nSaved include/secrets.h (gitignored). Building & flashing watch..." -ForegroundColor Green
pio run -t upload
Write-Host "`nFlash complete! Opening Serial Monitor (Ctrl+C to exit)..." -ForegroundColor Green
pio device monitor -b 115200
