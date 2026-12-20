#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DYLIB="${CORAL_DYLIB:-}"

if [[ -z "$DYLIB" ]]; then
    for candidate in \
        "$SCRIPT_DIR/build/libCoralOverlay.dylib" \
        "$SCRIPT_DIR/build/Release/libCoralOverlay.dylib" \
        "$SCRIPT_DIR/libCoralOverlay.dylib"; do
        if [[ -f "$candidate" ]]; then
            DYLIB="$candidate"
            break
        fi
    done
fi

if [[ -z "$DYLIB" || ! -f "$DYLIB" ]]; then
    echo "Errore: libCoralOverlay.dylib non trovata. Compila prima con:" >&2
    echo "  cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build" >&2
    exit 1
fi

DYLIB="$(cd "$(dirname "$DYLIB")" && pwd)/$(basename "$DYLIB")"
PID="${1:-}"

if [[ -z "$PID" ]]; then
    PID="$(ps -axo pid=,args= | awk '
        /[j]ava/ && (/minecraft/ || /Minecraft/ || /net\.fabricmc/ || /launchwrapper/ || /quilt/ || /neoforge/ || /lunar/ || /feather/) && !/attach\.sh/ {
            print $1; exit
        }
    ')"
fi

if [[ -z "$PID" ]]; then
    echo "Nessun processo Minecraft Java trovato." >&2
    echo "Avvia Minecraft oppure passa il PID manualmente: ./attach.sh <PID>" >&2
    echo "In alternativa aggiungi agli argomenti JVM del launcher:" >&2
    echo "  -agentpath:$DYLIB" >&2
    exit 1
fi

echo "Collegamento di $DYLIB a Minecraft (PID $PID)..."

if command -v jcmd >/dev/null 2>&1; then
    if jcmd "$PID" JVMTI.agent_load "$DYLIB"; then
        echo "Coral Overlay caricato! Log: ~/Library/Application Support/CoralOverlay/overlay.log"
        exit 0
    fi
fi

# Fallback: use com.sun.tools.attach.VirtualMachine via java
JAVA_BIN="$(ps -p "$PID" -o args= | awk '{print $1}')"
if [[ ! -x "$JAVA_BIN" ]]; then
    JAVA_BIN="$(command -v java || true)"
fi

if [[ -n "$JAVA_BIN" && -x "$JAVA_BIN" ]]; then
    TMP_DIR="$(mktemp -d)"
    trap 'rm -rf "$TMP_DIR"' EXIT
    cat > "$TMP_DIR/CoralAttach.java" << 'EOF'
import com.sun.tools.attach.VirtualMachine;
public class CoralAttach {
    public static void main(String[] args) throws Exception {
        VirtualMachine vm = VirtualMachine.attach(args[0]);
        try {
            vm.loadAgentPath(args[1]);
        } finally {
            vm.detach();
        }
    }
}
EOF
    if "$JAVA_BIN" "$TMP_DIR/CoralAttach.java" "$PID" "$DYLIB"; then
        echo "Coral Overlay caricato! Log: ~/Library/Application Support/CoralOverlay/overlay.log"
        exit 0
    fi
fi

echo "Impossibile collegarsi a caldo (il client potrebbe usare -XX:+DisableAttachMechanism)." >&2
echo "Aggiungi invece questo argomento JVM nelle impostazioni del tuo launcher:" >&2
echo "  -agentpath:$DYLIB" >&2
exit 1
