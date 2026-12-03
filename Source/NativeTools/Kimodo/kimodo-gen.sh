#!/usr/bin/env bash
# Text-to-motion with NVIDIA Kimodo (github.com/nv-tlabs/kimodo), called by the `anim.text` debug command
# through `wsl.exe --cd <repo> --exec bash Source/NativeTools/Kimodo/kimodo-gen.sh ...`.
#
#   kimodo-gen.sh <output-stem> <duration-seconds> <seed> <prompt...>
#   kimodo-gen.sh --convert <kimodo.npz> <output-stem>     (no text encoder; for checking the pipeline)
#
# Writes <output-stem>.bvh (SOMA77, standard T-pose rest, centimetres, 30 fps) and <output-stem>.log.
# Setup (once, WSL Ubuntu): python3 -m venv ~/tools/kimodo-venv; pip install torch (CUDA build);
# pip install -e "<kimodo clone>[soma]"; `hf auth login` with a token that has access to the gated
# meta-llama/Meta-Llama-3-8B-Instruct (the LLM2Vec text encoder is built on it).
# Env: KIMODO_VENV (default ~/tools/kimodo-venv), TEXT_ENCODER_DEVICE (default cpu: the 12 GB GPU here
# cannot hold the ~17 GB encoder), KIMODO_MODEL (default: kimodo_gen's own default).
set -uo pipefail

VENV="${KIMODO_VENV:-$HOME/tools/kimodo-venv}"
export TEXT_ENCODER_DEVICE="${TEXT_ENCODER_DEVICE:-cpu}"

if [ "${1:-}" = "--convert" ]; then
    [ $# -eq 3 ] || { echo "usage: kimodo-gen.sh --convert <kimodo.npz> <output-stem>" >&2; exit 2; }
    INPUT="$2"
    OUT="$3"
else
    [ $# -ge 4 ] || { echo "usage: kimodo-gen.sh <output-stem> <duration> <seed> <prompt...>" >&2; exit 2; }
    OUT="$1"
    DURATION="$2"
    SEED="$3"
    shift 3
    PROMPT="$*"
fi

mkdir -p "$(dirname "$OUT")"
LOG="$OUT.log"
rm -f "$OUT.bvh"

{
    echo "kimodo-gen $(date -Iseconds) venv=$VENV TEXT_ENCODER_DEVICE=$TEXT_ENCODER_DEVICE"
    if [ ! -f "$VENV/bin/activate" ]; then
        echo "ERROR no venv at $VENV"
        exit 3
    fi
    # shellcheck disable=SC1091
    source "$VENV/bin/activate"
    if [ -n "${INPUT:-}" ]; then
        kimodo_convert "$INPUT" "$OUT.bvh" --bvh_standard_tpose
    else
        MODEL_ARGS=()
        if [ -n "${KIMODO_MODEL:-}" ]; then
            MODEL_ARGS=(--model "$KIMODO_MODEL")
        fi
        kimodo_gen "$PROMPT" --duration "$DURATION" --seed "$SEED" --output "$OUT" --bvh --bvh_standard_tpose "${MODEL_ARGS[@]}"
    fi
} > "$LOG" 2>&1
STATUS=$?

if [ $STATUS -ne 0 ] || [ ! -s "$OUT.bvh" ]; then
    echo "ERROR exit=$STATUS, see $LOG" >&2
    tail -n 5 "$LOG" >&2
    exit 1
fi
echo "OK $OUT.bvh"
