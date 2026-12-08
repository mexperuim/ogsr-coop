#!/bin/sh
# Deploy the built co-op engine + co-op game files INTO a game install. Only built/shipped files go there - the source
# and the git repo stay in this repo (a game installer once wiped a repo kept inside the game folder).
# Usage (repo root): sh tools/deploy.sh [game folder]   (default: the test rig C:\Games\OGSR_DevRig)
set -e
GAME="${1:-/c/Games/OGSR_DevRig}"   # default: the test rig (HANDOFF "Installs"); never the user's game
[ -f "$GAME/bin_x64/xrEngine.exe" ] || { echo "not a game folder: $GAME"; exit 1; }
# only a game started from THIS folder blocks (another install may be running its own test)
WIN_GAME=$(cd "$GAME" && pwd -W 2>/dev/null || echo "$GAME")
if powershell -NoProfile -Command "Get-Process xrEngine -ErrorAction SilentlyContinue | Where-Object { \$_.Path -like ('$WIN_GAME' -replace '/', '\') + '\*' }" 2>/dev/null | grep -qi xrEngine; then
    echo "xrEngine is running from $GAME - close it first"; exit 1
fi
mkdir -p "$GAME/bin_x64_coop"
cp engine/bin_x64/xrEngine.exe engine/bin_x64/xrEngine.pdb "$GAME/bin_x64_coop/"
cp engine/redist/steam_api64.dll "$GAME/bin_x64_coop/"   # Steam join (Valve redistributable)
for f in OpenAL32.dll dbghelp.dll discord-rpc.dll ffx_fsr2_api_dx11_x64.dll ffx_fsr2_api_x64.dll nvngx_dlss.dll splash.png; do
    [ -f "$GAME/bin_x64/$f" ] && cp "$GAME/bin_x64/$f" "$GAME/bin_x64_coop/"
done
(cd gamedata && find . -type f) | while read -r f; do
    mkdir -p "$GAME/gamedata/$(dirname "$f")"
    cp "gamedata/$f" "$GAME/gamedata/$f"
done
cp "release_src/Play Co-op.bat" "$GAME/"
cp Coop-AutoTest.ps1 "$GAME/"          # dev test harness (not shipped)
echo "deployed to $GAME"
