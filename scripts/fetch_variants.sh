#!/usr/bin/env bash
set -euo pipefail

# Fetches & encodes the Arnold Schwarzenegger and Nathan Fielder voice banks
# into compact 48 kHz mono 128 kbps MP3s under docs/samples/{arnold,nathan}/.

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
RAW_DIR="$ROOT_DIR/samples/raw_variants"
mkdir -p "$RAW_DIR" "$ROOT_DIR/docs/samples/arnold" "$ROOT_DIR/docs/samples/nathan"

# Format: bank|filename|youtube_id|start_sec|duration_sec
CLIPS=(
  # --- ARNOLD SCHWARZENEGGER ---
  "arnold|01_choppa|ldiTspgwMZA|0|6"
  "arnold|02_ill_be_back|I-9dthiJw-Q|38|10"
  "arnold|03_cookie_down|7HrnWC8zBcE|0|4"
  "arnold|04_not_a_tumor|jTrBMrtDZrc|0|9"
  "arnold|05_who_is_daddy|imqapaYAPbY|32|10"
  "arnold|06_hasta_la_vista|LRxaXmXvjnU|0|7"
  "arnold|07_come_with_me|T-2FkSlShqo|0|10"
  "arnold|08_arnold_scream|kljDGdnhqo8|0|7"

  # --- NATHAN FIELDER ---
  "nathan|01_good_grades|_w5D4QJbLW8|0|11"
  "nathan|02_oh_okay|T9-2fDHwe3s|0|7"
  "nathan|03_door_city|sZLVjCMStQw|0|10"
  "nathan|04_i_love_you|HSHZd-qblIM|0|10"
  "nathan|05_wizard|5Ol3pTTVDjU|0|10"
  "nathan|06_mother_effin_beer|0T8jmJSE29o|0|10"
  "nathan|07_the_plan|XbC0-tuYE2o|55|10"
  "nathan|08_oh_okay_montage|T9-2fDHwe3s|24|7"
)

for entry in "${CLIPS[@]}"; do
  IFS='|' read -r bank name ytid start dur <<< "$entry"
  out_mp3="$ROOT_DIR/docs/samples/${bank}/${name}.mp3"
  raw_base="$RAW_DIR/${ytid}"
  raw_wav="${raw_base}.wav"

  if [[ -f "$out_mp3" && "${FORCE:-0}" != "1" ]]; then
    echo "[skip] $out_mp3"
    continue
  fi

  if [[ ! -f "$raw_wav" ]]; then
    echo "[dl]   $bank/$name ($ytid)..."
    yt-dlp --no-warnings -f "bestaudio/best" -x --audio-format wav \
      -o "${raw_base}.%(ext)s" "https://www.youtube.com/watch?v=${ytid}"
  fi

  ffmpeg -y -hide_banner -loglevel error \
    -ss "$start" -t "$dur" -i "$raw_wav" \
    -af "highpass=f=70,silenceremove=start_periods=1:start_silence=0.04:start_threshold=-38dB:stop_periods=-1:stop_silence=0.25:stop_threshold=-42dB,dynaudnorm=f=150:g=15:p=0.90:m=6.0,alimiter=limit=0.95:attack=2:release=40" \
    -ar 48000 -ac 1 -b:a 128k "$out_mp3"

  dur_out="$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$out_mp3" | awk '{printf "%.2fs", $1}')"
  echo "[ok]   $bank/${name}.mp3 ($dur_out)"
done

echo "Done! Arnold & Nathan banks ready."
