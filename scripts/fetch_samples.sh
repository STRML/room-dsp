#!/usr/bin/env bash
set -euo pipefail

# Reproducible fetcher for 8 iconic Tommy Wiseau lines from The Room (2003).
# Downloads short public YouTube clips via yt-dlp and trims/normalizes them into
# 48 kHz mono WAVs under samples/ (gitignored).

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
RAW_DIR="$ROOT_DIR/samples/raw"
OUT_DIR="$ROOT_DIR/samples"
mkdir -p "$RAW_DIR" "$OUT_DIR"

for tool in yt-dlp ffmpeg; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "Missing required tool: $tool (install via: brew install $tool)" >&2
    exit 1
  fi
done

# Format: filename|youtube_id|start_sec|duration_sec
CLIPS=(
  "01_oh_hi_mark|zLhoDB-ORLQ|0|7"
  "02_i_did_naaaht|6lBkGASkHk4|0|7"
  "03_tearing_me_apart|IJ_icDmulqU|0|6"
  "04_what_a_story|6pqhfSuoOug|0|4"
  "05_cheep_cheep|Z-PY9zJHDkI|0|10"
  "06_sex_life|xXYLbYdSdKg|24|8"
  "07_hi_doggy|aNv-tH0Vmik|6|10"
  "08_fed_up|DxWkfJ4uvV0|0|7"
)

for entry in "${CLIPS[@]}"; do
  IFS='|' read -r name ytid start dur <<< "$entry"
  out_wav="$OUT_DIR/${name}.wav"
  raw_base="$RAW_DIR/${name}"
  raw_wav="${raw_base}.wav"

  if [[ -f "$out_wav" && "${FORCE:-0}" != "1" ]]; then
    echo "[skip] $out_wav already exists (set FORCE=1 to re-fetch)"
    continue
  fi

  echo "[fetch] $name ($ytid)..."
  if [[ ! -f "$raw_wav" ]]; then
    yt-dlp --no-warnings -f "bestaudio/best" -x --audio-format wav \
      -o "${raw_base}.%(ext)s" "https://www.youtube.com/watch?v=${ytid}"
  fi

  # Trim to target window, strip leading/trailing silence, resample to 48 kHz mono,
  # and normalize loudness cleanly without hard clipping.
  ffmpeg -y -hide_banner -loglevel error \
    -ss "$start" -t "$dur" -i "$raw_wav" \
    -af "highpass=f=70,silenceremove=start_periods=1:start_silence=0.05:start_threshold=-38dB:stop_periods=-1:stop_silence=0.25:stop_threshold=-42dB,dynaudnorm=f=150:g=15:p=0.90:m=6.0,alimiter=limit=0.95:attack=2:release=40" \
    -ar 48000 -ac 1 -c:a pcm_f32le "$out_wav"

  dur_out="$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$out_wav" | awk '{printf "%.2fs", $1}')"
  echo "[ok]    $out_wav ($dur_out)"
done

echo "Done! 8 samples ready in $OUT_DIR"
