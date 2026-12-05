#!/bin/sh
# Remote testing on a Linux handheld over SSH. Written for muOS; other
# firmwares work by setting PORTS_DIR and SH_DIR.
#
# Usage: scripts/device.sh HOST COMMAND [ARGS...]
#
# Commands:
#   probe          firmware, folders, SDL, memory, clock, network
#   deploy         copy dist/pocketfedi and the launch script (keeps config.ini)
#   selftest       pocketfedi --test on the device (parsers, image decoders)
#   net            HTTPS check with the built-in TLS stack (--fetch)
#   demo           demo feed with scripted input, screenshots fetched to $OUT
#   live           like demo, but with the device's config.ini (real accounts)
#   run ARGS...    pocketfedi with ARGS; log and screenshots fetched
#   log            fetch log.txt written when started from the Ports menu
#   video          video capabilities: ffmpeg/mpv, decoder speed, hardware decoding,
#                  5-second playback test on screen (tools/videotest clips)
#   all            deploy, probe, selftest, net, demo
#
# Environment:
#   SSH_USER   default root
#   PORTS_DIR  folder for port folders   (muOS: /mnt/sdcard/ports or /mnt/mmc/ports)
#   SH_DIR     folder for launch scripts (muOS: /mnt/sdcard/ROMS/Ports or /mnt/mmc/ROMS/Ports)
#   OUT        local result folder, default ./device-out
#   SSH_CMD    replaces the ssh command (e.g. "sh -c" to test the script locally)
#
# Needs SSH key login (ssh-copy-id), so no password prompts get in the way.
# Don't press buttons on the device while a scripted run is active.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=$1
CMD=$2
[ -n "$HOST" ] && [ -n "$CMD" ] || { sed -n '2,25p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }
shift 2

SSH_USER=${SSH_USER:-root}
OUT=${OUT:-$PWD/device-out}
DIST=${DIST:-$ROOT/dist}
SSH=${SSH_CMD:-ssh -o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=accept-new $SSH_USER@$HOST}

remote() { $SSH "$*"; }

detect_dirs() {
  if [ -z "$PORTS_DIR" ] || [ -z "$SH_DIR" ]; then
    base=$(remote 'for d in /mnt/sdcard /mnt/mmc; do
                     if [ -d "$d/ROMS/Ports" ] || [ -d "$d/ROMS/PORTS" ]; then echo "$d"; break; fi
                   done')
    [ -n "$base" ] || { echo "Could not find a ROMS/Ports folder; set PORTS_DIR and SH_DIR." >&2; exit 1; }
    sh=$(remote "[ -d '$base/ROMS/Ports' ] && echo '$base/ROMS/Ports' || echo '$base/ROMS/PORTS'")
    PORTS_DIR=${PORTS_DIR:-$base/ports}
    SH_DIR=${SH_DIR:-$sh}
  fi
  GAMEDIR=$PORTS_DIR/pocketfedi
}

# Standard walk through the demo feed: feed, Lemmy thread with comments,
# image viewer (fit, fit width, pan), grid, Bluesky thread and quote, WebP,
# content warning, Unicode/emoji, filter, menu, status page, action menu,
# like, profile, hashtag, keyboard + search, Lemmy vote, community, profile.
DEMO_SCRIPT="idle,wait:30,idle,shot:01_feed,find:Jedes,idle,wait:20,shot:02_meme,a,idle,wait:30,shot:03_thread,\
down*3,wait:20,shot:04_comments,b,wait:10,x,idle,wait:30,shot:05_viewer,b,find:Skizzen,idle,wait:30,shot:06_grid,\
find:Lange Meme,idle,wait:30,shot:07_comic,x,idle,wait:40,shot:08_comic_viewer,hold-down:60,wait:10,shot:09_pan,\
a,wait:10,shot:10_fit,b,find:Handheld-Projekt,a,idle,wait:30,shot:11_bsky_thread,b,find:Testger,idle,wait:30,\
shot:12_quote,find:Webp,idle,wait:30,shot:13_webp,find:Spoiler,idle,wait:30,shot:14_cw,find:日本語,\
idle,wait:20,shot:15_unicode,l2,idle,wait:20,shot:16_filter,l2*6,wait:5,start,wait:10,shot:17_menu,down*8,a,wait:10,\
shot:18_status,b,wait:5,find:Guten Morgen,y,wait:10,shot:19_actions,a,idle,wait:20,shot:20_liked,\
y,act:Anna,idle,wait:40,shot:21_profile,b,y,act:# handheld,idle,wait:40,shot:22_hashtag,b,\
r2,wait:10,type:handheld,wait:5,shot:23_keyboard,start,idle,wait:40,shot:24_search,b,\
find:Jedes,y,act:Upvote,idle,wait:20,y,wait:5,shot:25_lemmy_actions,act:!memes,idle,wait:40,shot:26_community,\
b,y,act:meme_lord,idle,wait:40,shot:27_lemmy_profile,b,\
find:Kurzes Testvideo,idle,wait:20,shot:28_video_feed,x,wait:150,shot:29_video_play,right,wait:40,shot:30_video_seek,\
a,wait:20,shot:31_video_pause,up,wait:5,shot:32_video_volume,b,find:Endlosschleife,x,wait:120,shot:33_gifv,b,\
find:HLS-Video,x,wait:200,shot:34_bsky_hls,b,find:Video ohne,x,wait:150,shot:35_lemmy_video,b,\
find:Flaggen,idle,wait:20,shot:36_emoji,l2*3,idle,wait:20,shot:37_account_filter,l2*4,wait:5,\
start,down*8,a,wait:10,shot:38_status_accounts,b,\
find:Guten Morgen,a,idle,wait:20,y,wait:5,shot:39_reply_action,act:Antworten,type:Danke! #handheld,wait:5,\
shot:40_compose,start,wait:5,shot:41_confirm,a,idle,wait:20,shot:42_reply_in_thread,b,\
start,down*2,a,idle,wait:30,shot:43_notifications,b,start,down*3,a,wait:5,shot:44_post_picker,\
act:Mastodon  mastodon,type:Hallo vom RG35XX SP 🎮,start,a,idle,wait:20,shot:45_new_post,\
start,down*4,a,wait:5,act:Mastodon  mastodon,idle,wait:30,shot:46_my_profile,a,wait:5,shot:47_profile_actions,\
act:Follower,idle,wait:30,shot:48_followers,b,b,find:Montag,y,act:Ben,idle,wait:30,a,wait:5,shot:49_follow_action,\
act:Entfolgen,idle,wait:10,shot:50_unfollowed,b,find:Jedes,y,act:!memes,idle,wait:30,a,act:Abonnieren,idle,wait:10,\
a,act:Neuer Beitrag,type:Mein Meme-Titel,start,type:Hier ist der Text.,wait:5,shot:51_lemmy_compose,start,a,idle,\
wait:20,shot:52_lemmy_new_post,b,wait:5"

# Read-only walk with real accounts: feed, a thread, a profile, a search,
# a hashtag, notifications, own profile and who it follows. Nothing is
# liked, boosted, followed or posted (writing is tested by hand).
LIVE_SCRIPT="idle,wait:120,idle,shot:01_live,down,idle,wait:60,shot:02_live,a,idle,wait:90,shot:03_thread,b,\
y,wait:10,shot:04_actions,act:👤,idle,wait:90,shot:05_profile,down*2,idle,wait:40,shot:06_profile_posts,b,\
r2,type:fediverse,start,idle,wait:120,shot:07_search,down*4,wait:20,shot:08_search_more,b,\
r2,type:#retrogaming,start,idle,wait:120,shot:09_hashtag,b,\
start,down*2,a,idle,wait:120,shot:10_notifications,down*3,idle,wait:40,shot:11_notifications_more,b,\
start,down*4,a,wait:5,act:Mastodon,idle,wait:90,shot:12_my_profile,a,wait:5,shot:13_profile_actions,\
act:Folgt,idle,wait:90,shot:14_following,b,b,start,down*8,a,wait:10,shot:15_status,b"

run_remote() { # name, args...
  name=$1
  shift
  detect_dirs
  mkdir -p "$OUT"
  echo "Running $name - please don't press buttons on the device." >&2
  remote "cd '$GAMEDIR' && rm -rf shots && mkdir -p shots &&
          T=''; command -v timeout >/dev/null && T='timeout 180';
          \$T ./pocketfedi --base . $* > run.log 2>&1; echo \"exit code \$?\" >> run.log" || true
  remote "cd '$GAMEDIR' && tar -cf - run.log shots" | (mkdir -p "$OUT/$name" && tar -C "$OUT/$name" -xf -)
  echo "== $name"
  cat "$OUT/$name/run.log"
}

case "$CMD" in
  probe)
    detect_dirs
    remote "echo '--- firmware'; cat /opt/muos/config/version.txt 2>/dev/null || cat /etc/os-release 2>/dev/null | head -3
            echo '--- kernel'; uname -a
            echo '--- folders'; echo 'ports: $PORTS_DIR'; echo 'launch scripts: $SH_DIR'
            echo '--- SDL'; ls -l /usr/lib/libSDL2* /usr/lib/aarch64-linux-gnu/libSDL2* 2>/dev/null
            echo '--- memory'; free -m 2>/dev/null || head -3 /proc/meminfo
            echo '--- clock (UTC)'; date -u
            echo '--- network'; ip -4 addr 2>/dev/null | grep inet || ifconfig 2>/dev/null | grep 'inet '
            echo '--- dns'; cat /etc/resolv.conf 2>/dev/null | grep nameserver
            echo '--- video (for a later stage)'; ls /usr/lib /usr/lib/aarch64-linux-gnu 2>/dev/null | grep -iE 'avcodec|avformat|swscale|mpv|gstreamer|cedar|v4l2' | sort -u | head -20
            for b in ffmpeg ffplay mpv gst-launch-1.0; do command -v \$b; done
            ls /dev/video* /dev/cedar* 2>/dev/null; grep -iE 'h264|hevc|vpu|cedar' /proc/devices 2>/dev/null"
    ;;
  deploy)
    detect_dirs
    [ -x "$DIST/pocketfedi/pocketfedi" ] || { echo "No build in $DIST - run scripts/build-arm64.sh" >&2; exit 1; }
    remote "mkdir -p '$GAMEDIR' && rm -rf '$GAMEDIR/fixtures' '$GAMEDIR/fonts'"
    tar -C "$DIST" -cf - pocketfedi | remote "tar -C '$PORTS_DIR' -xf -"
    remote "cat > '$SH_DIR/pocketfedi.sh'" < "$DIST/pocketfedi.sh"
    remote "chmod +x '$GAMEDIR/pocketfedi' '$SH_DIR/pocketfedi.sh'; ls -la '$GAMEDIR'"
    ;;
  selftest)
    detect_dirs
    remote "cd '$GAMEDIR' && ./pocketfedi --base . --test"
    ;;
  net)
    detect_dirs
    for url in https://mastodon.social/api/v1/instance https://public.api.bsky.app/xrpc/_health \
               https://lemmy.world/api/v3/site; do
      echo "== $url"
      remote "cd '$GAMEDIR' && ./pocketfedi --base . --fetch '$url' | head -c 400; echo" || true
    done
    ;;
  demo)
    run_remote demo --demo --fullscreen --font-size 19 --shots shots --script "'$DEMO_SCRIPT'"
    ;;
  live)
    run_remote live --fullscreen --shots shots \
      --script "'$LIVE_SCRIPT'"
    ;;
  run)
    run_remote run "$@"
    ;;
  video)
    VT=$ROOT/tools/videotest
    [ -f "$VT/clip480.mp4" ] || VT=$(dirname "$0")/../tools/videotest
    mkdir -p "$OUT/video"
    remote "rm -rf /tmp/pfvideo && mkdir -p /tmp/pfvideo"
    tar -C "$VT" -cf - clip360.mp4 clip480.mp4 clip720.mp4 | remote "tar -C /tmp/pfvideo -xf -"
    {
    echo "== ffmpeg"
    remote 'ffmpeg -hide_banner -version 2>&1 | head -2; echo "-- hwaccels"; ffmpeg -hide_banner -hwaccels 2>&1 | tail -n +2
            echo "-- decoders"; ffmpeg -hide_banner -decoders 2>&1 | grep -iE " (h264|hevc|vp8|vp9|av1|aac|mp3|opus)|cedar|v4l2|sunxi"
            echo "-- protocols"; ffmpeg -hide_banner -protocols 2>&1 | grep -E "^ +(https|tls|hls|crypto)$" | tr -s " " | tr "\n" " "; echo'
    for c in clip360 clip480 clip720; do
      echo "== software decode $c (4 threads)"
      remote "ffmpeg -hide_banner -benchmark -threads 4 -i /tmp/pfvideo/$c.mp4 -an -f null - 2>&1 | grep -E 'frame=|bench:' | tail -2" || true
    done
    echo "== mpv"
    remote 'mpv --version 2>&1 | head -3; echo "-- vo"; mpv --vo=help 2>&1 | tail -n +2 | head -20
            echo "-- ao"; mpv --ao=help 2>&1 | tail -n +2 | head -10; echo "-- hwdec"; mpv --hwdec=help 2>&1 | head -25'
    for hw in no auto; do
      for c in clip480 clip720; do
        echo "== mpv decode only, hwdec=$hw, $c"
        remote "s=\$(date +%s); mpv --no-config --no-audio --vo=null --untimed --hwdec=$hw --msg-level=all=info,vd=v \
                /tmp/pfvideo/$c.mp4 2>&1 | grep -iE 'hardware|hwdec|using|error|fail' | head -5;
                e=\$(date +%s); echo \"time for 15 s of video: \$((e - s)) s\"" || true
      done
    done
    echo "== on-screen playback, 5 s each (watch the device; sound should play)"
    for c in clip360 clip480 clip720; do
      echo "-- $c"
      remote "mpv --no-config --fs --length=5 --hwdec=auto --log-file=/tmp/pfvideo/$c.log /tmp/pfvideo/$c.mp4 >/dev/null 2>&1; echo exit \$?;
              grep -iE 'VO:|AO:|Using hardware|hwdec|dropped|error|fail|drm|sdl|gpu' /tmp/pfvideo/$c.log | head -12" || true
    done
    echo "== HTTPS stream through mpv/ffmpeg (5 s, no picture)"
    remote "mpv --no-config --vo=null --ao=null --length=5 --msg-level=all=warn \
            'https://test-videos.co.uk/vids/bigbuckbunny/mp4/h264/360/Big_Buck_Bunny_360_10s_1MB.mp4' 2>&1 | head -5; echo exit \$?" || true
    } 2>&1 | tee "$OUT/video/video.txt"
    remote "rm -rf /tmp/pfvideo"
    ;;
  log)
    detect_dirs
    remote "cat '$GAMEDIR/log.txt'"
    ;;
  all)
    "$0" "$HOST" deploy
    "$0" "$HOST" probe
    "$0" "$HOST" selftest
    "$0" "$HOST" net
    "$0" "$HOST" demo
    ;;
  *)
    echo "Unknown command $CMD" >&2
    exit 2
    ;;
esac
