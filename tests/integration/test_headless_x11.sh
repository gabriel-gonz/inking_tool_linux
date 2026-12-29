#!/usr/bin/env bash
set -euo pipefail

BIN="${1:-./build/mint-ink-toolbar}"

if [[ ! -x "$BIN" ]]; then
    echo "Binary not found: $BIN"
    exit 1
fi

echo "[1/4] Checking --version..."
"$BIN" --version | grep -q "mint-ink-toolbar"

TMP_HOME="$(mktemp -d)"
trap 'rm -rf "$TMP_HOME"' EXIT

echo "[2/4] Running headless Xvfb + picom + D-Bus integration test..."
xvfb-run -a -s "-screen 0 1280x720x24" dbus-run-session -- bash -c "
set -euo pipefail
export HOME='$TMP_HOME'
export XDG_CONFIG_HOME="\$HOME/.config"
export XDG_CACHE_HOME="\$HOME/.cache"
export XDG_DATA_HOME="\$HOME/.local/share"

mkdir -p "\$HOME/.config" "\$HOME/Imágenes"
printf 'XDG_PICTURES_DIR=\"\$HOME/Imágenes\"\\n' > "\$XDG_CONFIG_HOME/user-dirs.dirs"

picom --backend xrender >/dev/null 2>&1 &
PICOM_PID=\$!
sleep 0.5

'$BIN' >/dev/null 2>&1 &
APP_PID=\$!
trap 'kill \$APP_PID \$PICOM_PID 2>/dev/null || true' EXIT

# Wait for D-Bus service
for i in \$(seq 1 30); do
    if gdbus call --session --dest org.mint.InkToolbar \
        --object-path /org/mint/InkToolbar/Controller \
        --method org.mint.InkToolbar.Control1.GetTimerState >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done

# Measure memory footprint (RSS / PSS / Private_Dirty)
RSS_KB=\$(ps -o rss= -p \$APP_PID | tr -d ' ')
echo \"Measured RSS: \${RSS_KB} KB\"
if [[ -r \"/proc/\$APP_PID/smaps_rollup\" ]]; then
    grep -E 'Rss:|Pss:|Private_Dirty:' \"/proc/\$APP_PID/smaps_rollup\" || true
fi

# D-Bus functional checks
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetTool 'PEN' | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetColor '#00FF00' | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetBackdrop 'BLACK' | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetTool 'PASSTHROUGH' | grep -q 'true'

gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetTool 'CURSOR_HIGHLIGHT' | grep -q 'true'

# Invalid timer duration must return InvalidArgument
INVALID_OUT=\$(gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.TimerConfigure 'COUNTDOWN' 0 2>&1 || true)
if echo \"\$INVALID_OUT\" | grep -q 'InvalidArgument'; then
    echo 'InvalidArgument check passed'
else
    echo \"FAIL: Expected InvalidArgument for duration 0, got: \$INVALID_OUT\"
    exit 1
fi

# Valid timer flow
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.TimerConfigure 'COUNTDOWN' 120 | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.TimerStart | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.GetTimerState | grep -q \"'COUNTDOWN'\"
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.TimerPause | grep -q 'true'
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.TimerReset | grep -q 'true'

# Path traversal rejection
PERM_OUT=\$(gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.ExportSnapshot '/etc/cron.d/malicious.png' 2>&1 || true)
if echo \"\$PERM_OUT\" | grep -q 'PermissionDenied'; then
    echo 'PermissionDenied path traversal check passed'
else
    echo \"FAIL: Expected PermissionDenied for /etc/cron.d/malicious.png, got: \$PERM_OUT\"
    exit 1
fi

# Safe PNG export inside HOME
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.ExportSnapshot '~/test_snap.png' >/dev/null
test -s \"\$HOME/test_snap.png\"
echo 'Safe ExportSnapshot PNG check passed'

# Default snapshot must land in the localized Pictures folder (XDG_PICTURES_DIR)
SNAP_RESULT=\$(gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.ExportSnapshot '')
echo \"Default snapshot result: \$SNAP_RESULT\"
SNAP_FILE=\$(ls \"\$HOME/Imágenes/Mint Ink Toolbar\"/annotation_*.png | head -n 1)
test -s \"\$SNAP_FILE\"
case \"\$SNAP_RESULT\" in
    *\"Imágenes/Mint Ink Toolbar/annotation_\"*) ;;
    *) echo \"FAIL: Unexpected snapshot path: \$SNAP_RESULT\"; exit 1 ;;
esac
echo \"Localized Pictures export check passed: \$SNAP_FILE\"

# Clipboard must expose the captured image as image/png
if command -v xclip >/dev/null 2>&1; then
    CLIP_PNG=\"\$HOME/clipboard_check.png\"
    if timeout 5 xclip -selection clipboard -t image/png -o > \"\$CLIP_PNG\"; then
        PNG_SIG=\$(head -c 8 \"\$CLIP_PNG\" | od -An -tx1 | tr -d ' \\n')
        if [[ \"\$PNG_SIG\" == \"89504e470d0a1a0a\" ]]; then
            echo 'Clipboard image/png check passed'
        else
            echo \"FAIL: Clipboard image is not a PNG (signature: \$PNG_SIG)\"
            exit 1
        fi
    else
        echo 'FAIL: Could not read image/png from the clipboard'
        exit 1
    fi
else
    echo 'xclip not available, skipping clipboard check'
fi

# Screensaver lock signal check
gdbus call --session --dest org.mint.InkToolbar --object-path /org/mint/InkToolbar/Controller \
    --method org.mint.InkToolbar.Control1.SetTool 'HIGHLIGHTER' | grep -q 'true'
gdbus emit --session --object-path /org/cinnamon/ScreenSaver \
    --signal org.cinnamon.ScreenSaver.ActiveChanged true
sleep 0.1

# Single-instance check (second launch must exit 0 immediately)
'$BIN'
echo 'Single-instance check passed'
"

echo "[3/4] Updating README or desktop check..."
test -f ./packaging/mint-ink-toolbar.desktop
echo "[4/4] All headless integration checks passed!"
