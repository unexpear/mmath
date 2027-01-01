#!/usr/bin/env bash
# Linux x86-64 release builder for MMathEn 0.1.0.
# The checkout is mounted read-only at /src. Builds stay under a fresh private
# directory. Ubuntu and Arch package managers only run inside Bubblewrap.
set -euo pipefail
usage() {
  cat <<'USAGE'
Usage
  linux-release.sh [--binary-only] [SOURCE_DIR]
  linux-release.sh --prepare SOURCE_DIR [BASE_PACKAGE_DIR]
  linux-release.sh --full SOURCE_DIR [BASE_PACKAGE_DIR]

The default builds the standalone executable. --prepare also stages the
four package trees and verification scripts. --full packages and verifies
them immediately. The new revision increments the revision in the base
SHA256SUMS. Pass a trusted previous Linux release directory for BASE_PACKAGE_DIR
or use the default SOURCE_DIR/build-linux.

Run on x86-64 Linux with unprivileged Bubblewrap, curl, python3, GNU tar and
coreutils, xz, gzip and HTTPS access to Ubuntu, GitHub and PyPI. Packaging
also uses Arch bootstrap, zstd, desktop-file-validate, ostree, flatpak and
the preinstalled org.freedesktop.{Sdk,Platform}//25.08 runtimes.

Set TMPDIR to a writable filesystem with at least 4 GiB free. This script
prints its output path on startup and leaves all files there for inspection.
Run the generated rebuild script after source changes. After --prepare,
run package followed by validate from the same directory. Verification
uses synthetic SDL signals, dummy drivers and private Xvfb displays.

Pinned inputs include the bootstrap archives, SDL, ImGui and CMake. The
Ubuntu apt repository can update the compiler and system libraries. The
build records package versions under verify. Archive and Flatpak timestamps
can differ from previous builds.
USAGE
}
mode=--binary-only
case "${1:-}" in
  -h|--help) usage; exit 0 ;;
  --binary-only|--prepare|--full) mode=$1; shift ;;
  -*) usage >&2; exit 2 ;;
esac
(( $# <= 2 )) || { usage >&2; exit 2; }
repo=$(realpath "${1:-.}")
[[ -f "$repo/app/spectrum_app.cpp" && -f "$repo/CMakeLists.txt" ]] || { echo "Missing MMathEn source tree in $repo" >&2; exit 2; }
[[ $(uname -sm) == 'Linux x86_64' ]] || { echo 'Requires Linux x86-64.' >&2; exit 2; }
tools=(bwrap curl sha256sum tar gzip xz python3)
if [[ $mode != --binary-only ]]; then
  base=$(realpath "${2:-$repo/build-linux}")
  tools+=(zstd ostree flatpak desktop-file-validate)
  [[ -f "$base/SHA256SUMS" ]] || { echo "Missing base release checksums in $base" >&2; exit 2; }
  old=$(sed -nE 's/^[a-f0-9]{64}  mmathen_0\.1\.0-([0-9]+)_amd64\.deb$/\1/p' "$base/SHA256SUMS")
  [[ $old =~ ^[1-9][0-9]*$ ]] || { echo 'Expected one 0.1.0 Debian package in SHA256SUMS.' >&2; exit 2; }
  new=$((old+1))
  (cd "$base" && sha256sum -c SHA256SUMS)
fi
for tool in "${tools[@]}"; do command -v "$tool" >/dev/null || { echo "Missing $tool." >&2; exit 2; }; done
if [[ $mode != --binary-only ]]; then
  for runtime in Platform Sdk; do flatpak info --show-ref "org.freedesktop.$runtime//25.08"; done
fi
w=$(mktemp -d "${TMPDIR:-/tmp}/mmath-linux.XXXXXXXX")
w=$(realpath "$w")
r=$w/release
mkdir -p "$r"/{packages,verify}
printf 'Release directory: %s\n' "$r"
printf '%s\n' "$repo" >"$r/repo"
cd "$w"
get_source() {
  local dest=$1 url=$2 hash=$3
  curl -fLsS --retry 3 "$url" -o "$dest.tar.gz"
  echo "$hash  $dest.tar.gz" | sha256sum -c
  mkdir "$dest"
  tar --no-same-owner --strip-components=1 -C "$dest" -xzf "$dest.tar.gz"
}
get_source sdl https://codeload.github.com/libsdl-org/SDL/tar.gz/fa2c02bb6e21974a89ea9824bc53c9932abe5f9c d246967187a4f37cc850608dbaf5cff9d1df4d731259903d25539755cdfcc657
get_source imgui https://codeload.github.com/ocornut/imgui/tar.gz/f1cc2ae15e53a861a874c3034aae6798fde194ab f30be7f3e2136615b1848a9afb72f6dfd8a60820ddf1c1a85997bf3b722e7cfc


python3 - "$r/packages" <<'PY'
import urllib.request,json,sys,hashlib,zipfile,io
from pathlib import Path
root=Path(sys.argv[1])
wheel=next(rec for rec in json.load(urllib.request.urlopen('https://pypi.org/pypi/cmake/3.31.6/json'))['urls'] if 'manylinux' in rec['filename'] and 'x86_64' in rec['filename'])
b=urllib.request.urlopen(wheel['url']).read()
assert hashlib.sha256(b).hexdigest()==wheel['digests']['sha256']=='2297e9591307d9c61e557efe737bcf4d7c13a30f1f860732f684a204fee24dca'
with zipfile.ZipFile(io.BytesIO(b)) as z: z.extractall(root)
for f in (root/'cmake/data/bin').iterdir(): f.chmod(0o755)
print(wheel['filename'],wheel['digests']['sha256'])
PY

cd "$r"
mkdir -p jammy
if [[ $mode != --binary-only ]]; then mkdir -p utest/root; fi
cat > ubuild <<'EOF'
#!/bin/bash
set -eu
r=$(dirname "$(realpath "$0")")
w=$(dirname "$r")
repo=$(cat "$r/repo")
exec bwrap --unshare-all --share-net --uid 0 --gid 0 --bind "$r/jammy" / --dev /dev --proc /proc --tmpfs /tmp --bind "$r/packages" /build --ro-bind "$repo" /src --ro-bind "$w/imgui" /imgui --ro-bind "$w/sdl" /sdl --ro-bind /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt --chdir /build --clearenv --setenv HOME /tmp --setenv DEBIAN_FRONTEND noninteractive --setenv PATH /usr/bin:/usr/sbin:/bin:/sbin --setenv LANG C.UTF-8 -- "$@"
EOF
cat > rebuild <<'EOF'
#!/bin/bash
set -euo pipefail
r=$(dirname "$(realpath "$0")")
cd "$r"
if [ ! -f packages/release/build.ninja ]; then
 ./ubuild ./cmake/data/bin/cmake -S /src -B /build/release -G Ninja -DCMAKE_C_COMPILER=/usr/bin/gcc-12 -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 -DMMATHEN_BUILD_APP=ON -DBUILD_TESTING=OFF -DMMATHEN_BUILD_EXAMPLES=OFF -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_SOURCE_DIR_SDL3=/sdl -DFETCHCONTENT_SOURCE_DIR_IMGUI=/imgui >verify/release.configure 2>&1 || { tail -45 verify/release.configure; exit 1; }
 grep -E 'Video drivers:|Audio drivers:' verify/release.configure
fi
./ubuild ./cmake/data/bin/cmake --build release --target mmathen_app -j6 >verify/release.rebuild 2>&1 || { tail -40 verify/release.rebuild; exit 1; }
tail -4 verify/release.rebuild
./ubuild strip --strip-unneeded -o mmathen.tmp release/mmathen_app
mv packages/mmathen.tmp packages/mmathen
sha256sum "$r/packages/mmathen"
EOF
chmod +x ubuild rebuild
url=https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release
name=ubuntu-base-22.04.5-base-amd64.tar.gz
curl -fLsS --retry 2 "$url/$name" > "$name"
echo "242cd8898b33ea806ef5f13b1076ed7c76f9f989d18384452f7166692438ff1a  $name" | sha256sum -c
tar -xf "$name" --no-same-owner -C jammy
if [[ $mode != --binary-only ]]; then tar -xf "$name" --no-same-owner -C utest/root; fi
cp --remove-destination /etc/resolv.conf jammy/etc/resolv.conf
printf 'deb https://archive.ubuntu.com/ubuntu jammy main universe\ndeb https://archive.ubuntu.com/ubuntu jammy-updates main universe\n' > "$r/jammy/etc/apt/sources.list"
printf 'APT::Sandbox::User "root";\nAcquire::Languages "none";\n' > "$r/jammy/etc/apt/apt.conf.d/99local"
./ubuild apt-get -o APT::Update::Error-Mode=any update >apt.log 2>&1 || { tail -15 apt.log; exit 1; }
./ubuild apt-get install -y --no-install-recommends g++-12 ninja-build pkg-config libasound2-dev libpulse-dev libpipewire-0.3-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxkbcommon-dev libxinerama-dev libegl-dev libgl-dev libgles-dev libdrm-dev libgbm-dev libudev-dev libdbus-1-dev libwayland-dev libdecor-0-dev wayland-protocols >dpkgs.log 2>&1 || { tail -21 dpkgs.log; exit 1; }
./rebuild

./ubuild dpkg-query -W > verify/release-toolchain.txt
if [[ $mode == --binary-only ]]; then exit 0; fi

mkdir -p "$r/arch"
cd "$r/arch"
name=archlinux-bootstrap-x86_64.tar.zst
for url in https://geo.mirror.pkgbuild.com/iso/2026.12.01 https://mirror.rackspace.com/archlinux/iso/2026.12.01 https://mirrors.kernel.org/archlinux/iso/2026.12.01 https://archive.archlinux.org/iso/2026.12.01; do
  if curl -fsSL "$url/$name" > "$name" && echo "9aae9261f3cbbbec396f73ca0173834f0f451e33679ad753f1a80a0dec7eeb0c  $name" | sha256sum -c; then break; fi
done
echo "9aae9261f3cbbbec396f73ca0173834f0f451e33679ad753f1a80a0dec7eeb0c  $name" | sha256sum -c
mkdir -p root.x86_64/etc/ca-certificates/extracted/cadir
tar --no-same-owner --no-overwrite-dir -xf "$name"


cd "$r"
mkdir -p utest/test arch/test/pkg arch/test/result
cp "$base"/mmathen_0.1.0-"$old"_amd64.deb utest/test/orig.deb
cp "$base"/mmathen-0.1.0-"$old"-x86_64.pkg.tar.zst arch/test/orig.pkg.tar.zst
tar -C packages -xf "$base"/MMathEn-0.1.0-linux-x86_64.tar.xz
cat > utest/sandbox <<'EOF'
#!/bin/bash
set -euo pipefail
base=$(dirname "$(realpath "$0")")
exec bwrap --unshare-all --die-with-parent --uid 0 --gid 0 --bind "$base/root" / --dev /dev --proc /proc --tmpfs /tmp --tmpfs /run --bind "$base/test" /test --chdir /test --clearenv --setenv PATH /usr/sbin:/usr/bin:/sbin:/bin --setenv HOME /tmp --setenv LC_ALL C.UTF-8 --setenv SDL_VIDEO_DRIVER dummy --setenv SDL_AUDIO_DRIVER dummy --setenv SDL_RENDER_DRIVER software --setenv SDL_FRAMEBUFFER_ACCELERATION 0 -- "$@"
EOF
sed -e 's,/root",/root.x86_64",' utest/sandbox > arch/sandbox
sed -e 's,--uid 0 --gid 0 --bind,--uid 1000 --gid 1000 --ro-bind,' arch/sandbox > arch/runapp
chmod +x utest/sandbox arch/sandbox arch/runapp
utest/sandbox dpkg-deb -R orig.deb deb
sed -i "s/Version: 0.1.0-$old/Version: 0.1.0-$new/" utest/test/deb/DEBIAN/control
head -2 utest/test/deb/DEBIAN/control
tar --no-same-owner --warning=no-unknown-keyword -xf arch/test/orig.pkg.tar.zst -C arch/test/pkg
sed -i "s/pkgver = 0.1.0-$old/pkgver = 0.1.0-$new/" arch/test/pkg/.PKGINFO
head -3 arch/test/pkg/.PKGINFO
cat > arch/test/offline.conf <<'EOF'
[options]
Architecture = auto
SigLevel = Required DatabaseOptional
LocalFileSigLevel = Optional
EOF
id=io.github.unexpear.MMathEn
flatpak build-init "$r/fpk" "$id" org.freedesktop.Sdk org.freedesktop.Platform 25.08
cp -a utest/test/deb/usr/. fpk/files/
apps=fpk/files/share/applications
icons=fpk/files/share/icons/hicolor/scalable/apps
mv "$icons/mmathen.svg" "$icons/$id.svg"
sed "s|^Icon=.*|Icon=$id|;s|^StartupWMClass=.*|StartupWMClass=$id|" "$apps/mmathen.desktop" > "$apps/$id.desktop"
rm -- "$apps/mmathen.desktop"
desktop-file-validate "$apps/$id.desktop" "utest/test/deb/usr/share/applications/mmathen.desktop"
flatpak build-finish "$r/fpk" --command=mmathen --socket=wayland --socket=fallback-x11 --share=ipc --device=dri --socket=pulseaudio --filesystem=xdg-music --env=SDL_APP_ID="$id" --env=SDL_APP_NAME=MMathEn
ls -lh arch/*zst


python3 - <<'PY'
from pathlib import Path
import textwrap
paragraphs=[
'Launch mmathen and choose Arrange, Play piano or Open tuner. To explore a recording, choose Play demo or open a WAV file. You can also drop a WAV file or a .mmusic score on the window.',
'Choose Help or press F1 in any view. Try searching for "no sound" or "shortcuts". Browse results with the up and down arrows. Some topics have a "Go to" button that opens the relevant controls. Press Esc to return to your work. For command-line options, run mmathen --help in a terminal.',
'Open Quick-start.pdf for a two-page introduction. The full guide is desktop-guide.md in the same folder. In the portable archive, look beside the app. On Ubuntu and Arch, open /usr/share/doc/mmathen/desktop-guide.md. Inside the Flatpak, the guide is at /app/share/doc/mmathen/desktop-guide.md.',
'In Music & tuner, choose an Instrument to open its controls. Choose Piano or Orchestra for a keyboard. The other choices are General music, Guitar, Bass, Ukulele, Violin, Viola, Cello, Mandolin, Mandola and Double bass.',
'Use Sound to try 80 choices, including 22 physical models. Under Section players, try Violin duo, Cello choir, Flute duo and Horn choir. Look under Mutes and felt for Felt piano, Muted strings, Muted trumpet and Damped harp. Under Small ensembles you can try ten combinations of recordings.',
'Under Low woodwinds, try Alto flute, English horn, Bass clarinet and Contrabassoon. They adapt existing flute, oboe, clarinet and bassoon recordings. Play the pitch you want to hear, even for a transposing instrument.',
'Full orchestra combines strings, woodwinds, brass and percussion. Open Section mix to adjust their levels. Choose Solo to hear one section or Reset mix to restore all four. Use "Hear mix" to preview the balance and "Stop" to end the preview.',
'Playing style adjusts touch and the time between notes in arpeggios and open string previews. Choose Pure tone for a steady tuning reference. See the instrument notice for recording credits.',
'Press Ctrl + to enlarge the text, Ctrl - to shrink it, or Ctrl 0 to restore the default size.',
'To practice scales, choose Piano or Orchestra in Music & tuner. Open Scale practice below the keyboard, then select Play up or Play down.',
'For strings, the fingerboard follows your tuning. Click a note to set the tuner target. Blue marks your choice. Green shows where you can play the note the tuner hears. Turn on "Play on click" to hear each note you select. "Hear open strings" plays the open strings one at a time.',
'Mandolin and Mandola have four pairs of strings called courses. Choose "Auto courses" and play one open course at a time. Tune each string in the pair separately. "Hear open courses" plays the four reference notes. Try Mandolin and Mandolin A-50 in Sound to compare two recorded instruments.',
'The Chord library includes Mandolin, Mandola, guitar in Standard E and ukulele in High G or Low G. Select a chord to see its fingering. "Hear chord" plays the notes together. "Arpeggio" plays them one at a time. With recorded sounds, "Strum" sweeps across the strings.',
'In Arrange, write notes and chords on 1 to 48 tracks over 1 to 128 bars. Choose Blank for one empty piano track or Orchestra for Northwind, a 20-track, 24-bar example. Use Add track to add an instrument or Duplicate to copy the current track.',
'Click a cell marked & to place a note between beats. Set Beats to 1/2 for an eighth note. Set Step entry to Beat or Eighth to advance after each piano click. Try Swell on a long horn note or Roll up on a harp chord. Open Passage to overwrite a destination with Copy bars, change the key with Transpose or vary touch across the selected bars with Shape dynamics. Set style changes each note in the passage. Rolls affect chords only.',
'Choose Play mix to listen or press Space to play and stop. To loop a passage, select the first and last bars in the Passage menu, turn on Play this range only and enable Loop.',
'Use the mixer to adjust the sound, level and pan of each track. Humanize varies timing and emphasis. Hall adds room ambience. Save and reopen a .mmusic project to keep editing. Export WAV saves the full score as 24-bit stereo audio at 48 kHz.',
'In Arrange, choose an instrument under Sound. Auto selects the lead by pitch and blends compatible sources. For a custom sound, choose Edit player, adjust a setting and press Use on track. First-Frost.mmusic demonstrates four small ensembles, swells and rolled chords.',
'Open Glass-Garden.mmusic to hear overlapping piano notes and a gradual slowdown. Under Passage, choose Shape tempo and set First BPM and Last BPM for all tracks. Use base tempo clears the selected tempo changes. Try Let ring on a piano arpeggio, Breath at the end of a wind phrase or Marcato on brass. These styles, Mutes and felt sounds and tempo changes require version 6 or later.',
'Open Willow-Dance.mmusic to hear the section players in a 14-track arrangement. Set Swing to 50% for even eighth notes or 67% for a triplet feel. Raising Swing up to 75% delays each & without moving the beats.',
'Try Vibrato on a long violin note, Tenuto to give a held note more weight or Spiccato for short, bouncing bow strokes. These styles, Section players and Swing above 50% require version 7 or later.',
'Open Ember-River.mmusic to hear the low woodwinds in a 16-track arrangement. To slide between two connected single notes within an octave, choose Portamento on the second note. Grace up starts a semitone below the note and Grace down starts a semitone above. These styles and Low woodwinds require score version 8. Older scores keep an earlier format when possible.',
'Try Copper-and-Cedar.mmusic to hear recorded and modeled parts together. Open Northwind.mmusic or River-Suite.mmusic to edit the example scores. Six-Lanterns.mmusic introduces the small ensembles. Harbor-Lights.mmusic combines them with Auto and custom players over 80 bars. The portable archive includes an arrangements folder beside the app. Ubuntu and Arch install the scores in /usr/share/doc/mmathen/arrangements. In the Flatpak, use /app/share/doc/mmathen/arrangements. Save a copy in your Music folder to keep your changes.']
guide='\n\n'.join(textwrap.fill(text,width=73,break_on_hyphens=False) for text in paragraphs)
commands='\n'.join('  mmathen --'+name for name in 'mandolin mandola double-bass orchestra arrange symphony help'.split())
for path in ('utest/test/deb/usr/share/doc/mmathen/README','arch/test/pkg/usr/share/doc/mmathen/README','fpk/files/share/doc/mmathen/README','packages/MMathEn/README.txt'):
    p=Path(path)
    s=p.read_text()
    start=s.index('Launch mmathen')
    s=s[:start]+guide+'\n\n'+s[s.index('Drag the waveform'):]
    s=s[:s.index('  mmathen --mandolin')]+commands+'\n'+s[s.index('  mmathen --tuner --calibration'):]
    assert s.count('Choose Help or press F1')==1 and s.count('  mmathen --help')==1
    assert s.count('  mmathen --symphony')==1 and s.count('  mmathen --arrange')==1 and s.count('  mmathen --orchestra')==1 and 'modeled mandolin' not in s
    p.write_text(s)
PY

cat >package <<'END_OF_FILE'
#!/bin/bash
set -euo pipefail
r=$(dirname "$(realpath "$0")")
cd "$r"
python3 package-notice.py | tee verify/embedded-voices.log
tree=utest/test/deb
a=arch/test/pkg
dest=packages
for d in "$tree/usr/bin" "$a/usr/bin" "$dest/MMathEn" fpk/files/bin; do install -m755 "$dest/mmathen" "$d/mmathen"; done
(cd "$tree" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
sed -i "s/^Installed-Size:.*/Installed-Size: $(du -sk "$tree/usr" | cut -f1)/" "$tree/DEBIAN/control"
deb=mmathen_0.1.0-@NEW@_amd64.deb
arch=mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst
(cd "$dest" && tar -cJf MMathEn-0.1.0-linux-x86_64.tar.xz --owner=0 --group=0 MMathEn) &
archive_pid=$!
trap 'wait "$archive_pid" || true' EXIT
utest/sandbox dpkg-deb --root-owner-group -Zxz --build deb "$deb"
cp "utest/test/$deb" "$dest/"
sed -i "s/^size = .*/size = $(du -sb "$a/usr" | cut -f1)/;s/^builddate = .*/builddate = $(date +%s)/" "$a/.PKGINFO"
arch/sandbox bash -ec 'set -o pipefail; cd pkg; bsdtar -cf - --format=mtree --options="!all,use-set,type,uid,gid,mode,time,size,sha256,md5,link" .PKGINFO usr | gzip -cn > .MTREE; bsdtar -caf ../mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst --no-xattrs .PKGINFO .MTREE usr'
cp "arch/test/$arch" "$dest/"
id=io.github.unexpear.MMathEn
repo=$(mktemp -d "$r/flatpak-export.XXXXXX")
flatpak build-export "$repo" "$r/fpk"
flatpak build-bundle "$repo" "$r/$dest/MMathEn-0.1.0-x86_64.flatpak" "$id" master
wait "$archive_pid"
trap - EXIT
(cd "$dest" && sha256sum mmathen MMathEn-* *.deb *.zst > SHA256SUMS && cat SHA256SUMS)
END_OF_FILE

cat >launch <<'END_OF_FILE'
#!/bin/bash
set -euo pipefail
exe=$1
f=$2
mkdir -p "$f"
echo 'Checking --help without a video or audio driver'
SDL_AUDIO_DRIVER=unavailable SDL_VIDEO_DRIVER=unavailable timeout 6s "$exe" --help >"$f/terminal-help.txt" 2>&1
short=$(SDL_AUDIO_DRIVER=unavailable SDL_VIDEO_DRIVER=unavailable timeout 6s "$exe" -h 2>&1)
test "$short" = "$(cat "$f/terminal-help.txt")"
for option in --help --mic --arrange --symphony --export --capture; do grep -Fq -- "$option" "$f/terminal-help.txt"; done
test_view() {
  local key=$1
  shift
  timeout 20s "$exe" --seconds 0.7 --capture "$f/$key.png" "$@"
  test -s "$f/$key.png"
  grep -qx saved=1 "$f/$key.png.txt"
  grep -qx audioDriver=dummy "$f/$key.png.txt"
  echo -n "$key passed   "
  grep -E '^(sourceMode|analysisFrames|rate|outputGain|status|tunerView)=' "$f/$key.png.txt" | paste -sd ' ' -
}
echo "SDL software renderer with dummy audio and video"
test_view analyzer
test_view graphic --preset 4
awk -F= '/^eqMaxDb=/{if ($2<1 || $2>18) exit 1; c++} END{if(c!=1) exit 1}' "$f/graphic.png.txt"
test_view repair --tab repair
timeout 20s "$exe" --seconds 1.6 --capture "$f/seek-end.png" --seek 1000
grep -qx saved=1 "$f/seek-end.png.txt"
echo 'Seeking to the final frame while looping, then allowing 0.6 s of playback'
grep -E '^(rate|trackSeconds|position|analysisFrames|clips)=' "$f/seek-end.png.txt"
awk -F= '/^rate=/{rate=$2} /^trackSeconds=/{duration=$2} /^position=/{pos=$2} END{if(!rate || pos<=0 || pos>=rate*duration/2) exit 1}' "$f/seek-end.png.txt"
test_view parametric --eqmode parametric
grep -qx eqSections=6 "$f/parametric.png.txt"
test_view dynamics --tab dyn --comp
test_view guitar --guitar
grep -qx tunerView=1 "$f/guitar.png.txt"
test_view piano --piano
test_view arrange --arrange --export "$f/arrangement.wav"
grep -qx 'arrangeView=1' "$f/arrange.png.txt"
grep -qx 'sourceMode=0' "$f/arrange.png.txt"
test -s "$f/arrangement.wav"
grep -qx 'tracks=4' "$f/arrange.png.txt"
grep -qx 'bars=4' "$f/arrange.png.txt"
test_view symphony --symphony --export "$f/symphony.wav"
for field in arrangeView=1 sourceMode=0 tracks=20 bars=24 bpm=104; do grep -qx "$field" "$f/symphony.png.txt"; done
test -s "$f/symphony.wav"
test_view mic --mic --mute
grep -qx outputMuted=1 "$f/mic.png.txt"
test_view calibration --tuner --calibration
test_view settings --tab set
test_view transform --tab fx
echo 'Checking WAV clip export and failed-overwrite protection'
td=$(mktemp -d "$f"/mmathen-export.XXXXXXXX)
test_view export-range --flat --export-range 0.5 1.75 --export "$td/segment.WAV"
test -f "$td/segment.WAV"
test "$(wc -c < "$td/segment.WAV")" -ge 360044
cp "$td/segment.WAV" "$f/clip.WAV"
sha256sum "$td/segment.WAV" > "$td/check"
rc=0
timeout 20s "$exe" --seconds 0.45 --capture "$f/invalid-range.png" --export-range 1.5 4.5 --export "$td/segment.WAV" || rc=$?
test "$rc" = 4
sha256sum --check "$td/check"
test -z "$(find "$td" -name '.mmathen-*' -print -quit)"
echo 'Range past the end of the source returned status 4 and preserved the existing file'
rm -- "$td/check" "$td/segment.WAV"
rmdir "$td"
echo 'Testing SDL disk audio with a synthetic 440 Hz float microphone input at -20 dBFS'
export SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_INPUT_FILE="$f/mic.raw" SDL_AUDIO_DISK_OUTPUT_FILE="$f/monitor.raw"
timeout 20s "$exe" --mic --tuner --seconds 1.15 --capture "$f/synthetic.png"
test -s "$f/monitor.raw"
test "$(tr -d '\000' < "$f/monitor.raw" | wc -c)" = 0
printf 'Monitor bytes %s, all zero while listening to the microphone\n' "$(wc -c < "$f/monitor.raw")"
grep -E '^(inputFrames|inputPeakDb|tuneHz|tuneVoiced|audioError|outputGain)=' "$f/synthetic.png.txt"
grep -qx 'tuneVoiced=1' "$f/synthetic.png.txt"
grep -qx 'outputGain=1.000000' "$f/synthetic.png.txt"
grep -qx 'audioError=' "$f/synthetic.png.txt"
awk -F= '/^tuneHz=/{if ($2<439 || $2>441) exit 1; c++} /^inputPeakDb=/{if ($2< -20.5 || $2> -19.5) exit 1; c++} END{if(c!=2) exit 1}' "$f/synthetic.png.txt"
echo 'Testing synthetic instrument input via the SDL disk driver'
check_pitch() {
  local instrument=$1 note=$2 hz=$3
  local file="$f/$instrument-$note"
  SDL_AUDIO_DISK_INPUT_FILE="$file.raw" timeout 20s "$exe" --mic "--$instrument" --seconds 1.15 --capture "$file.png"
  test -s "$f/monitor.raw"
  test "$(tr -d '\000' < "$f/monitor.raw" | wc -c)" = 0
  grep -qx 'tuneVoiced=1' "$file.png.txt"
  grep -qx 'audioDriver=disk' "$file.png.txt"
  grep -qx 'tunerView=1' "$file.png.txt"
  grep -qx 'audioError=' "$file.png.txt"
  grep -qx 'outputGain=1.000000' "$file.png.txt"
  awk -F= -v hz="$hz" -v ins="$instrument" -v note="$note" '/^tuneHz=/{err=1200*log($2/hz)/log(2); print ins, note, hz, "Hz expected,", $2, "Hz measured,", err, "cents error, no output"; if(err< -2 || err>2) exit 1; c++} /^inputPeakDb=/{if ($2< -20.5 || $2> -19.5) exit 1; c++} END{if(c!=2) exit 1}' "$file.png.txt"
}
check_pitch guitar E2 82.406889
check_pitch piano C4 261.625565

check_pitch bass E1 41.203445
check_pitch ukulele G4 391.995436
check_pitch violin E5 659.255114
check_pitch viola C3 130.812783
check_pitch cello C2 65.406391
check_pitch mandolin D4 293.664768
check_pitch orchestra C4 261.625565
check_pitch mandola C3 130.812783
check_pitch double-bass E1 41.203445
rc=0
SDL_AUDIO_DISK_INPUT_FILE="$f/unavailable.raw" timeout 20s "$exe" --mic --tuner --seconds .4 --capture "$f/unavailable.png" || rc=$?
test "$rc" = 3
grep -E '^(inputFrames|audioError)=' "$f/unavailable.png.txt"
grep -qx 'inputFrames=0' "$f/unavailable.png.txt"
grep -E -q '^audioError=.+' "$f/unavailable.png.txt"
printf 'Missing input rejected with status %s\n' "$rc"
END_OF_FILE

cat >targets.py <<'END_OF_FILE'
from pathlib import Path
import sys,math,array
cases = [
 ('guitar-E2',40,'Standard E',6),
 ('piano-C4',60,'Chromatic',0),
 ('bass-E1',28,'4-string standard',4),
 ('ukulele-G4',67,'High G',4),
 ('violin-E5',76,'Standard G D A E',1),
 ('viola-C3',48,'Standard C G D A',4),
 ('cello-C2',36,'Standard C G D A',4),
 ('mandolin-D4',62,'Standard G D A E',3),
 ('orchestra-C4',60,'Chromatic',0),
 ('mandola-C3',48,'Standard C G D A',4),
 ('double-bass-E1',28,'Standard E A D G',4)]
if sys.argv[1]=='--generate':
 for name,midi,tuning,string in cases:
  freq=440*2**((midi-69)/12)
  with open(name+'.raw','wb') as f:
   array.array('f',(.1 * math.sin(2*math.pi*freq*t/48000) for t in range(4*48000))).tofile(f)
 sys.exit(0)
voices = {'piano':'Grand piano','ukulele':'Tenor ukulele','guitar':'Steel guitar','bass':'Electric bass',
          'violin':'Solo violin','viola':'Viola section','cello':'Cello section','mandolin':'Mandolin',
          'orchestra':'Full orchestra','mandola':'Mandola','double-bass':'Double bass',
          'General music':'Pure tone'}
for d in sys.argv[1:]:
 checks=cases[:]
 if Path(d).name!='pretest': checks.append(('General music-A4',69,'Chromatic',0))
 for name,midi,tuning,string in checks:
  expected=440*2**((midi-69)/12)
  instrument,note=name.rsplit('-',1)
  p=Path(d)/('synthetic.png.txt' if name=='General music-A4' else name+'.png.txt')
  info=dict(line.split('=',1) for line in p.read_text().splitlines() if '=' in line)
  assert info['instrument'].lower()==instrument.lower().replace('-',' '),(name,info.get('instrument'))
  assert info['previewVoice']==voices[instrument],(name,info.get('previewVoice'))
  assert info['tuning']==tuning,(name,info.get('tuning'))
  assert int(info['targetString'])==string,(name,info.get('targetString'))
  assert abs(float(info['targetHz'])-expected)<.001,(name,info.get('targetHz'))
  deviation=1200*math.log2(float(info['tuneHz'])/expected)
  assert abs(float(info['targetCents'])-deviation)<.1,(name,info.get('targetCents'),deviation)
  assert info['saved']=='1' and int(info['inputFrames'])>0 and info['audioError']=='',name
  print(d,info['instrument'],note,tuning,'string',string,'target',info['targetHz'],'Hz','deviation',info['targetCents'],'cents')
END_OF_FILE

cat >offset.py <<'END_OF_FILE'
from pathlib import Path
import math,os,sys,array,subprocess,tempfile
exe=Path(sys.argv[1]).resolve()
cases = [
 ('bass',28,17,4),
 ('ukulele',67,-22,4),
 ('violin',76,5,1),
 ('cello',36,-4,4),
 ('orchestra',67,12,0),
 ('mandola',48,-13,4),
 ('double-bass',28,10,4)]
with tempfile.TemporaryDirectory(dir='pretest') as d:
 for ins,midi,offset,string in cases:
  expected=440*2**((midi-69)/12)
  freq=expected*2**(offset/1200)
  src=Path(d)/(ins+'.raw')
  dst=Path(d)/(ins+'.pcm')
  cap=Path(d)/(ins+'.png')
  with src.open('wb') as f:
   array.array('f',(.1 * math.sin(2*math.pi*freq*t/48000) for t in range(4*48000))).tofile(f)
  env=dict(os.environ,SDL_VIDEO_DRIVER='dummy',SDL_RENDER_DRIVER='software',SDL_FRAMEBUFFER_ACCELERATION='0',SDL_AUDIO_DRIVER='disk',SDL_AUDIO_DISK_INPUT_FILE=str(src),SDL_AUDIO_DISK_OUTPUT_FILE=str(dst))
  call=subprocess.run([exe,'--mic','--'+ins,'--seconds','1.15','--capture',cap],env=env,timeout=20,text=True,capture_output=True)
  assert call.returncode==0 and 'runtime error:' not in call.stderr and 'AddressSanitizer' not in call.stderr,(call.returncode,call.stderr)
  p=cap.with_suffix('.png.txt')
  info=dict(line.split('=',1) for line in p.read_text().splitlines() if '=' in line)
  assert info['instrument'].lower()==ins.replace('-',' ') and int(info['targetString'])==string,(ins,info)
  assert abs(float(info['targetHz'])-expected)<.001,(ins,info.get('targetHz'))
  deviation=1200*math.log2(float(info['tuneHz'])/expected)
  assert abs(float(info['targetCents'])-deviation)<.1 and abs(deviation-offset)<.5,(ins,info.get('targetCents'),deviation)
  assert info['saved']=='1' and int(info['inputFrames'])>0 and info['audioError']=='' and info['tuneVoiced']=='1',ins
  assert dst.stat().st_size and not any(dst.read_bytes()),ins
  print(info['instrument'],'string',string,'target',info['targetHz'],'Hz','input',round(freq,6),'Hz','expected deviation',offset,'cents','measured',info['targetCents'],'cents, silent monitor')
END_OF_FILE

cat >validate <<'END_OF_FILE'
#!/bin/bash
set -euo pipefail
r=$(dirname "$(realpath "$0")")
cd "$r"
hash=$(sha256sum packages/mmathen | cut -d' ' -f1)
mkdir -p preview/{ubuntu,arch,portable,flatpak}
mkdir -p verify/ubuntu verify/arch verify/flatpak verify/portable
for d in utest/test/tmp arch/test/result verify/portable verify/flatpak; do mkdir -p "$d"; cp mic.raw *-*.raw "$d/"; done
cp launch utest/test/launch
cp launch arch/test/launch
(
  cd utest
  ./sandbox bash -ec '
    . /etc/os-release
    echo "$PRETTY_NAME amd64 in isolated bwrap userspace"
    deb=mmathen_0.1.0-@NEW@_amd64.deb
    sha256sum orig.deb "$deb"
    dpkg-deb -I "$deb"
    dpkg --path-include="/usr/share/doc/mmathen/*" -i orig.deb
    dpkg -s mmathen | grep -x "Version: 0.1.0-@OLD@"
    dpkg --path-include="/usr/share/doc/mmathen/*" -i "$deb"
    dpkg -s mmathen | grep -x "Version: 0.1.0-@NEW@"
    (cd /; md5sum -c /var/lib/dpkg/info/mmathen.md5sums)
    sha256sum /usr/bin/mmathen
    ldd /usr/bin/mmathen
    cp /usr/share/doc/mmathen/desktop-guide.md /test/tmp/desktop-guide.md
    cp /usr/share/doc/mmathen/Quick-start.pdf /test/tmp/Quick-start.pdf
    cp /usr/bin/mmathen /test/tmp/MMathEn-from-deb
    bash ./launch /usr/bin/mmathen tmp
    dpkg --purge mmathen
    test ! -e /usr/bin/mmathen
    test ! -e /usr/share/doc/mmathen/desktop-guide.md
    test ! -e /usr/share/doc/mmathen/Quick-start.pdf
    test ! -e /usr/share/applications/mmathen.desktop
    test ! -e /usr/share/icons/hicolor/scalable/apps/mmathen.svg
    dpkg --path-include="/usr/share/doc/mmathen/*" -i "$deb"
    dpkg -s mmathen | grep -x "Version: 0.1.0-@NEW@"
    dpkg --purge mmathen
    test ! -e /usr/bin/mmathen
    test ! -e /usr/share/doc/mmathen/desktop-guide.md
    test ! -e /usr/share/doc/mmathen/Quick-start.pdf
    echo "$PRETTY_NAME passed clean install, upgrade, integrity checks, captures and package removal"
  '
  grep -q "$hash  /usr/bin/mmathen" ../verify/ubuntu/ubuntu-22.04.log
  cp test/tmp/MMathEn-from-deb ../preview/ubuntu/mmathen
  cp test/tmp/terminal-help.txt test/tmp/*.png.txt test/tmp/*.png ../verify/ubuntu/
) >verify/ubuntu/ubuntu-22.04.log 2>&1 &
u=$!
(
  cd arch
  echo '9aae9261f3cbbbec396f73ca0173834f0f451e33679ad753f1a80a0dec7eeb0c  archlinux-bootstrap-x86_64.tar.zst' | sha256sum -c
  ./sandbox bash -ec '
    . /etc/os-release
    echo "$PRETTY_NAME x86_64 bootstrap $IMAGE_VERSION under bwrap"
    pkg=mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst
    sha256sum orig.pkg.tar.zst "$pkg"
    pacman --config /test/offline.conf -Q pacman glibc libstdc++ libgcc
    pacman --config /test/offline.conf -Qip "$pkg"
    pacman --config /test/offline.conf -U --noconfirm orig.pkg.tar.zst
    pacman --config /test/offline.conf -Q mmathen | grep -x "mmathen 0.1.0-@OLD@"
    pacman --config /test/offline.conf -U --noconfirm "$pkg"
    pacman --config /test/offline.conf -Q mmathen | grep -x "mmathen 0.1.0-@NEW@"
    pacman --config /test/offline.conf -Qkk mmathen
    cp /usr/share/doc/mmathen/desktop-guide.md /test/result/desktop-guide.md
    cp /usr/share/doc/mmathen/Quick-start.pdf /test/result/Quick-start.pdf
    sha256sum /usr/bin/mmathen
  '
  ./runapp bash -ec 'id; ldd /usr/bin/mmathen; cp /usr/bin/mmathen /test/result/MMathEn-from-arch; bash ./launch /usr/bin/mmathen result'
  ./sandbox bash -ec '
    pacman --config /test/offline.conf -Qkk mmathen
    pacman --config /test/offline.conf -R --noconfirm mmathen
    test ! -e /usr/bin/mmathen
    test ! -e /usr/share/doc/mmathen/desktop-guide.md
    test ! -e /usr/share/doc/mmathen/Quick-start.pdf
    test ! -e /usr/share/applications/mmathen.desktop
    test ! -e /usr/share/licenses/mmathen
    pacman --config /test/offline.conf -U --noconfirm mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst
    pacman --config /test/offline.conf -Q mmathen | grep -x "mmathen 0.1.0-@NEW@"
    pacman --config /test/offline.conf -R --noconfirm mmathen
    test ! -e /usr/bin/mmathen
    test ! -e /usr/share/doc/mmathen/desktop-guide.md
    test ! -e /usr/share/doc/mmathen/Quick-start.pdf
    echo "Arch Linux passed clean install, upgrade, integrity checks, captures and package removal"
  '
  grep -q "$hash  /usr/bin/mmathen" ../verify/arch/arch-linux.log
  cp test/result/MMathEn-from-arch ../preview/arch/mmathen
  cp test/result/terminal-help.txt test/result/*.png.txt test/result/*.png ../verify/arch/
) >verify/arch/arch-linux.log 2>&1 &
a=$!
(
  f=$(mktemp -d "$r/flatpak-check.XXXXXX")
  ostree --repo="$f/repo" init --mode=archive-z2
  flatpak build-import-bundle "$f/repo" "$r/packages/MMathEn-0.1.0-x86_64.flatpak"
  ostree --repo="$f/repo" fsck
  ostree --repo="$f/repo" checkout --user-mode app/io.github.unexpear.MMathEn/x86_64/master "$f/runtime"
  cmp packages/mmathen "$f/runtime/files/bin/mmathen"
  cp "$f/runtime/files/bin/mmathen" preview/flatpak/mmathen
  cmp fpk/files/share/doc/mmathen/copyright "$f/runtime/files/share/doc/mmathen/copyright"
  cmp packages/MMathEn/desktop-guide.md "$f/runtime/files/share/doc/mmathen/desktop-guide.md"
  cmp packages/MMathEn/Quick-start.pdf "$f/runtime/files/share/doc/mmathen/Quick-start.pdf"
  cmp fpk/files/share/doc/mmathen/README "$f/runtime/files/share/doc/mmathen/README"
  for score in packages/MMathEn/arrangements/*.mmusic; do
    cmp "$score" "$f/runtime/files/share/doc/mmathen/arrangements/${score##*/}"
  done
  sha256sum "$f/runtime/files/bin/mmathen"
  mkdir -p "$f/runtime/var/"{tmp,lib}
  flatpak build --runtime --readonly --filesystem="$r/verify/flatpak" --env=SDL_VIDEO_DRIVER=dummy --env=SDL_AUDIO_DRIVER=dummy --env=SDL_RENDER_DRIVER=software --env=SDL_FRAMEBUFFER_ACCELERATION=0 "$f/runtime" bash -s -- /app/bin/mmathen "$r/verify/flatpak" < launch
  echo 'Flatpak import, runtime and launch checks passed'
) >verify/flatpak/verify.log 2>&1 &
f=$!
(
  d=$(mktemp -d "$r/portable-check.XXXXXX")
  tar -xf packages/MMathEn-0.1.0-linux-x86_64.tar.xz -C "$d"
  cmp packages/mmathen "$d/MMathEn/mmathen"
  cp "$d/MMathEn/mmathen" preview/portable/mmathen
  cmp packages/MMathEn/NOTICE.txt "$d/MMathEn/NOTICE.txt"
  cmp packages/MMathEn/desktop-guide.md "$d/MMathEn/desktop-guide.md"
  cmp packages/MMathEn/Quick-start.pdf "$d/MMathEn/Quick-start.pdf"
  cmp packages/MMathEn/README.txt "$d/MMathEn/README.txt"
  for score in packages/MMathEn/arrangements/*.mmusic; do
    cmp "$score" "$d/MMathEn/arrangements/${score##*/}"
  done
  sha256sum "$d/MMathEn/mmathen"
  env SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy SDL_RENDER_DRIVER=software SDL_FRAMEBUFFER_ACCELERATION=0 bash ./launch "$d/MMathEn/mmathen" "$r/verify/portable"
  echo 'Portable archive checks passed'
) > verify/portable/verify.log 2>&1 &
p=$!
failed=0
for i in "$u" "$a" "$f" "$p"; do wait "$i" || failed=1; done
for file in verify/*/*.log; do tail -1 "$file"; done
if test $failed = 1; then for file in verify/*/*.log; do tail -8 "$file"; done; exit 1; fi
for doc in desktop-guide.md Quick-start.pdf; do
  manual="$(cat repo)/docs/$doc"
  for file in utest/test/tmp/"$doc" arch/test/result/"$doc" packages/MMathEn/"$doc"; do
    cmp "$manual" "$file"
  done
  sha256sum "$manual"
done
for file in verify/{ubuntu,arch,portable,flatpak}/terminal-help.txt; do test -s "$file"; cmp verify/ubuntu/terminal-help.txt "$file"; done
echo "Both offline guides in all four packages match the original files. All four packages returned identical -h and --help output without display or audio access."
./preview-check >verify/preview.log 2>&1 &
preview_pid=$!
trap 'wait "$preview_pid" || true' EXIT
python3 - <<'PY'
import struct,zlib,wave
from pathlib import Path
for i in ('utest/test/tmp/clip.WAV','arch/test/result/clip.WAV','verify/flatpak/clip.WAV','verify/portable/clip.WAV'):
 with wave.open(i,'rb') as clip:
  assert (clip.getnframes(),clip.getframerate(),clip.getnchannels(),clip.getsampwidth())==(60000,48000,2,3),i
  print(i,clip.getnframes(),'frames',clip.getnframes()/clip.getframerate(),'s 24-bit stereo')
  assert len(clip.readframes(60000))==360000
import hashlib,math
reference=None
for folder in ('utest/test/tmp','arch/test/result','verify/flatpak','verify/portable'):
 path=Path(folder)/'arrangement.wav'
 with wave.open(str(path),'rb') as score:
  frames=score.getnframes()
  assert (score.getframerate(),score.getnchannels(),score.getsampwidth())==(48000,2,3),path
  assert frames==round(48000*16*60/112),(path,frames)
  raw=score.readframes(frames)
  assert len(raw)==frames*6
  pcm=[int.from_bytes(raw[i:i+3],'little',signed=True) for i in range(0,len(raw),3)]
  peak=max(map(abs,pcm))
  assert 4096<peak<8388607 and pcm[::2]!=pcm[1::2],path
  for channel in range(2):
   for beat in range(16):
    section=pcm[2*round(frames*beat/16)+channel:2*round(frames*(beat+1)/16):2]
    assert max(map(abs,section))>100,(path,beat,channel)
  if reference is None: reference=pcm
  drift=max(abs(a-b) for a,b in zip(pcm,reference))
  assert drift<=2,(path,drift)
  print(path,'arrangement',frames,'frames, stereo 48 kHz 24-bit, peak',round(20*math.log10(peak/8388608),2),'dBFS, maximum difference',drift,'PCM steps, SHA256',hashlib.sha256(raw).hexdigest())
reference=None
for folder in ('utest/test/tmp','arch/test/result','verify/flatpak','verify/portable'):
 path=Path(folder)/'symphony.wav'
 with wave.open(str(path),'rb') as score:
  frames=score.getnframes()
  assert (score.getframerate(),score.getnchannels(),score.getsampwidth())==(48000,2,3),path
  assert frames==round(48000*96*60/104),(path,frames)
  raw=score.readframes(frames)
  assert len(raw)==frames*6
  # Expand 24-bit little-endian samples into signed, left-aligned 32-bit integers.
  buf=bytearray(frames*8)
  for i in range(3): buf[i+1::4]=raw[i::3]
  pcm=memoryview(buf).cast('i')
  peak=max(map(abs,pcm))>>8
  assert 4096<peak<8388607 and raw[2::6]!=raw[5::6],path
  for channel in range(2):
   for bar in range(24):
    section=pcm[2*round(frames*bar/24)+channel:2*round(frames*(bar+1)/24):2]
    assert max(map(abs,section))>(100<<8),(path,bar,channel)
  if reference is None: reference=pcm
  drift=0 if reference==pcm else max(abs(a-b) for a,b in zip(pcm,reference))>>8
  assert drift<=2,(path,drift)
  print(path,'symphony, 20 tracks, 24 bars,',frames,'frames, stereo 48 kHz 24-bit, peak',round(20*math.log10(peak/8388608),2),'dBFS, maximum difference',drift,'PCM steps, SHA256',hashlib.sha256(raw).hexdigest())
files=[file for file in Path('verify').glob('*/*.png') if file.parent.name!='help']
assert len(files)==116, len(files)
for p in files:
 b=p.read_bytes()
 assert b[:8]==b'\x89PNG\r\n\x1a\n'
 width,height=struct.unpack('>II',b[16:24]); assert width>0 and height>0
 i=8; compressed=[]
 while i<len(b):
  n=struct.unpack('>I',b[i:i+4])[0]; chunk=b[i+4:i+8+n]
  assert zlib.crc32(chunk)==struct.unpack('>I',b[i+n+8:i+n+12])[0],p
  if chunk[:4]==b'IDAT': compressed.append(chunk[4:])
  i+=12+n
 assert chunk[:4]==b'IEND' and len(zlib.decompress(b''.join(compressed)))>width*height,p
print(len(files),'valid captures')
PY
# Headless compatibility check for scores originally written by revision 7.
python3 - <<'PY'
from pathlib import Path
import hashlib,math,os,subprocess,tempfile,wave
exe=Path('packages/mmathen').resolve()
with tempfile.TemporaryDirectory(dir='.') as d:
 d=Path(d).resolve()
 lines=['MMathEn-1 120 3 3']
 for n,voice in enumerate(('String ensemble','Bassoon','Full orchestra','Pure tone')):
  lines.append(f'"{voice}" 85 0 0')
  for i in range(16):
   pitch=(69 if i==11 else 0) if n==3 else 60
   lines.append(f'{pitch} -1 1 80')
 src=d/'Legacy score.mmusic'
 src.write_text('\n'.join(lines)+'\n')
 out=d/'Final mix.wav'
 env=dict(PATH='/usr/bin:/bin',LANG='C.UTF-8',HOME=str(d),TMPDIR=str(d),
          SDL_AUDIO_DRIVER='dummy',SDL_VIDEO_DRIVER='dummy',SDL_RENDER_DRIVER='software',
          SDL_FRAMEBUFFER_ACCELERATION='0')
 def export(path):
  return subprocess.run([exe,path.name,'--export',out.name,'--seconds','.45','--capture','view.png'],cwd=d,
    env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=18)
 r=export(src)
 assert r.returncode==0,(r.returncode,r.stderr)
 info=dict(row.split('=',1) for row in (d/'view.png.txt').read_text().splitlines() if '=' in row)
 assert (info['arrangeView'],info['sourceMode'],info['bars'],info['bpm'])==('1','0','3','120'),info
 with wave.open(str(out),'rb') as wav:
  assert wav.getparams()[:4]==(2,3,48000,288000),wav.getparams()
  raw=wav.readframes(288000)
 left=[int.from_bytes(raw[i:i+3],'little',signed=True) for i in range(0,len(raw),6)]
 tone=left[265200:284400]
 energy=abs(sum(v*complex(math.cos(i*math.tau*440/48000),math.sin(i*math.tau*440/48000)) for i,v in enumerate(tone)))*2/len(tone)
 assert max(map(abs,left[:240000]))<20 and energy>10000,energy
 sha=hashlib.sha256(out.read_bytes()).digest()
 broken=d/'Truncated.mmusic'
 broken.write_text('\n'.join(lines[:-1]))
 r=export(broken)
 assert r.returncode==4 and hashlib.sha256(out.read_bytes()).digest()==sha,(r.returncode,r.stderr)
 print('Legacy MMathEn-1 score passed. Three bars at 120 BPM, part 4 soloed, 440 Hz final beat, 288000 frames. Truncated score preserved the existing WAV.')
 # Exercise both size limits, including the very last offbeat of track 24.
 voices=('Violin section','Viola section','Cello section','Double bass','Pizzicato violins',
         'Pizzicato cellos','Pizzicato bass','Piccolo','Flute','Oboe','Clarinet','Bassoon',
         'Trumpet','French horn','Tenor trombone','Tuba','Timpani','Glockenspiel',
         'Xylophone','Marimba','Tubular bells','Concert harp','Grand piano','Pure tone')
 pitches=(69,60,48,40,69,48,40,84,76,69,65,53,65,60,55,41,48,84,72,65,65,65,60,69)
 lines=['MMathEn-2 120 64 -1 24 0 0']
 for i,(voice,pitch) in enumerate(zip(voices,pitches)):
  t=511 if i==23 else 16*i
  lines.extend([f'"{voice}" 80 {(-25,25)[i%2]} 0 1',f'{t} {pitch} -1 1 80 {i%5 if i<23 else 0}'])
 project=d/'Long project.mmusic'
 project.write_text('\n'.join(lines)+'\n')
 r=export(project)
 assert r.returncode==0,(r.returncode,r.stderr)
 info=dict(row.split('=',1) for row in (d/'view.png.txt').read_text().splitlines() if '=' in row)
 assert (info['arrangeView'],info['tracks'],info['bars'],info['bpm'])==('1','24','64','120'),info
 with wave.open(str(out),'rb') as wav:
  assert wav.getparams()[:4]==(2,3,48000,6144000),wav.getparams()
  for i in range(23):
   wav.setpos(i*16*12000)
   raw=wav.readframes(24000)
   assert max(abs(int.from_bytes(raw[j:j+3],'little',signed=True)) for j in range(0,len(raw),3))>1000,(i,voices[i])
  wav.setpos(510*12000)
  raw=wav.readframes(24000)
 left=[int.from_bytes(raw[i:i+3],'little',signed=True) for i in range(0,len(raw),6)]
 tone=left[13200:22800]
 energy=abs(sum(v*complex(math.cos(i*math.tau*440/48000),math.sin(i*math.tau*440/48000)) for i,v in enumerate(tone)))*2/len(tone)
 assert max(map(abs,left[:9600]))<20 and energy>10000,energy
 sha=hashlib.sha256(out.read_bytes()).digest()
 invalid=d/'Bad position.mmusic'
 invalid.write_text(project.read_text().replace('511 69','512 69'))
 r=export(invalid)
 assert r.returncode==4 and hashlib.sha256(out.read_bytes()).digest()==sha,(r.returncode,r.stderr)
 print('MMathEn-2 score passed. All 24 tracks audible across 64 bars and five playing styles. Track 24 plays 440 Hz on the final eighth note. Out-of-range tick preserved the existing WAV.')
 # The same offbeat moves later with Swing, but the next beat and bar stay fixed.
 short=d/'Eighth.mmusic'
 for header,first in [('MMathEn-2 120 1 -1 1 0 0\n"Pure tone" 75 0 0 1',12000),
                      ('MMathEn-7 120 1 -1 1 0 0 75\n0\n"Pure tone" 75 0 0 1 0',18000)]:
  short.write_text(header+'\n1 69 -1 0 90 0\n')
  r=export(short)
  assert r.returncode==0,(r.returncode,r.stderr)
  with wave.open(str(out),'rb') as wav:
   assert wav.getparams()[:4]==(2,3,48000,96000),wav.getparams()
   raw=wav.readframes(96000)
  left=[int.from_bytes(raw[i:i+3],'little',signed=True) for i in range(0,len(raw),6)]
  assert max(map(abs,left[:first]+left[24000:]))<20 and max(map(abs,left[first+2000:21000]))>10000
  print(header.split()[0],'isolated offbeat at 120 BPM stays within frames',first,'through 23999.')
PY
# Open each bundled example as an editable score and render the complete WAV.
for score in packages/MMathEn/arrangements/*.mmusic; do
  name=${score##*/}
  cmp "$(cat repo)/examples/arrangements/$name" "$score"
  utest/sandbox dpkg-deb --fsys-tarfile mmathen_0.1.0-@NEW@_amd64.deb | tar -Ox "./usr/share/doc/mmathen/arrangements/$name" | cmp - "$score"
  tar -Oxf packages/mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst "usr/share/doc/mmathen/arrangements/$name" | cmp - "$score"
done
python3 - <<'PY'
from pathlib import Path
import hashlib,math,os,subprocess,tempfile,wave
exe=Path('packages/mmathen').resolve()
expected={'Northwind.mmusic':(104,24,20),'River-Suite.mmusic':(84,64,24),
          'First-Frost.mmusic':(96,20,8),'Glass-Garden.mmusic':(100,24,12),
          'Willow-Dance.mmusic':(108,32,14),'Ember-River.mmusic':(96,32,16),
          'Harbor-Lights.mmusic':(120,80,32),'Six-Lanterns.mmusic':(132,20,6),
          'Copper-and-Cedar.mmusic':(112,8,6),'First-Light.mmusic':(104,4,4),'Orchard-Reel.mmusic':(149,4,4)}
scores=sorted(Path('packages/MMathEn/arrangements').glob('*.mmusic'))
assert [s.name for s in scores]==sorted(expected)
for src in scores:
 with tempfile.TemporaryDirectory(dir='.') as d:
  d=Path(d).resolve()
  env=dict(PATH='/usr/bin:/bin',LANG='C.UTF-8',HOME=str(d),TMPDIR=str(d),SDL_AUDIO_DRIVER='dummy',
           SDL_VIDEO_DRIVER='dummy',SDL_RENDER_DRIVER='software',SDL_FRAMEBUFFER_ACCELERATION='0')
  run=subprocess.run([exe,src.resolve(),'--seconds','.5','--capture','test.png','--export','render.wav'],
                     cwd=d,env=env,capture_output=True,timeout=80)
  assert run.returncode==0,(src,run.returncode,run.stderr)
  lines=src.read_text().splitlines()
  meta=lines[0].split()
  bpm,bars=map(int,meta[1:3])
  tracks=4 if meta[0]=='MMathEn-1' else int(meta[4])
  assert (bpm,bars,tracks)==expected[src.name],src
  if src.name in ('Willow-Dance.mmusic','Ember-River.mmusic'):
   version='MMathEn-7' if src.name=='Willow-Dance.mmusic' else 'MMathEn-8'
   assert meta[0]==version and len(meta)==8 and 50<=int(meta[7])<=75,meta
  info=dict(line.split('=',1) for line in (d/'test.png.txt').read_text().splitlines() if '=' in line)
  assert [int(info[k]) for k in ('arrangeView','bpm','bars','tracks')]==[1,bpm,bars,tracks],info
  with wave.open(str(d/'render.wav'),'rb') as music:
   tempo={}
   if meta[0] in ('MMathEn-6','MMathEn-7','MMathEn-8'):
    tempo=dict(map(int,line.split()) for line in lines[2:2+int(lines[1])])
   # Swing moves the offbeats within each beat and preserves the total duration.
   n=int(math.fsum(48000*30/tempo.get(t,bpm) for t in range(bars*8))+.5)
   assert music.getparams()[:4]==(2,3,48000,n),music.getparams()
   h=hashlib.sha256()
   peak=0
   for _ in range(0,n,48000):
    raw=music.readframes(48000)
    h.update(raw)
    pcm=bytearray(len(raw)//3*4)
    for i in range(3): pcm[i+1::4]=raw[i::3]
    peak=max(peak,max(map(abs,memoryview(pcm).cast('i')))>>8)
   assert 4096<peak<8388607,peak
  print(src.name,bars,'bars,',tracks,'tracks,',bpm,'BPM,',n,'stereo frames. PCM SHA256',h.hexdigest())
  if src.name=='Northwind.mmusic':
   with wave.open('verify/portable/symphony.wav','rb') as built:
    assert h.digest()==hashlib.sha256(built.readframes(n)).digest()
   print('Northwind.mmusic renders exactly the same PCM as the built-in orchestral example.')
PY
python3 targets.py verify/{portable,flatpak,ubuntu,arch}
python3 offset.py packages/mmathen
(cd packages; sha256sum -c SHA256SUMS)
for d in verify/portable verify/flatpak; do rm -- "$d/"*-*.raw "$d/mic.raw" "$d/monitor.raw" "$d/clip.WAV" "$d/arrangement.wav" "$d/symphony.wav"; done
cp packages/release/numerics.json verify/release-numerics.json
python3 "$(cat repo)/tools/real_audio/check_desktop_workflow.py" --exe "$r/packages/mmathen" >verify/workflow.log 2>&1 || { tail -30 verify/workflow.log; exit 1; }
tail -3 verify/workflow.log
utest/sandbox dpkg-deb --fsys-tarfile mmathen_0.1.0-@NEW@_amd64.deb | tar -Ox ./usr/share/doc/mmathen/README | cmp - utest/test/deb/usr/share/doc/mmathen/README
tar -Oxf packages/mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst usr/share/doc/mmathen/README | cmp - utest/test/deb/usr/share/doc/mmathen/README
utest/sandbox dpkg-deb --fsys-tarfile mmathen_0.1.0-@NEW@_amd64.deb | tar -Ox ./usr/share/doc/mmathen/copyright | cmp - packages/MMathEn/NOTICE.txt
tar -Oxf packages/mmathen-0.1.0-@NEW@-x86_64.pkg.tar.zst usr/share/licenses/mmathen/NOTICE | cmp - packages/MMathEn/NOTICE.txt
echo "Verified application and instrument notices in all four packages"
if ! wait "$preview_pid"; then cat verify/preview.log; exit 1; fi
trap - EXIT
cat verify/preview.log
END_OF_FILE

cat >preview-check <<'END_OF_FILE'
#!/bin/bash
# Replay the unpacked package executables on private virtual displays.
set -euo pipefail
r=$(dirname "$(realpath "$0")")
cd "$r"
if [[ ! -x jammy/usr/bin/Xvfb || ! -x jammy/usr/bin/xdotool ]]; then
  ./ubuild apt-get install -y --no-install-recommends xvfb xdotool >preview-install.log 2>&1 || { tail -20 preview-install.log; exit 1; }
fi
run_clicks() {
  local group=$1 folder
  shift
  awk -v g="$group" '$1==g {print $2,$3,$4,$5}' preview/plan >"$r/preview/$group/cases"
  folder=$r/preview/$group
  cmp packages/mmathen "$folder/mmathen"
  truncate -s 4M "$folder/zero.raw"
  bwrap --unshare-all --die-with-parent --uid 0 --gid 0 --ro-bind "$r/jammy" / \
    --dev /dev --proc /proc --tmpfs /tmp --tmpfs /run --bind "$folder" /tmp/test \
    --ro-bind "$r/preview-click" /tmp/click --chdir /tmp/test --clearenv \
    --setenv PATH /usr/sbin:/usr/bin:/sbin:/bin --setenv HOME /tmp --setenv LC_ALL C.UTF-8 \
    --setenv SDL_VIDEO_DRIVER x11 --setenv DISPLAY :77 --setenv SDL_AUDIO_DRIVER disk \
    --setenv SDL_RENDER_DRIVER software --setenv SDL_FRAMEBUFFER_ACCELERATION 0 \
    -- /bin/bash /tmp/click "$@"
}
python3 inspect-preview.py --plan >preview/plan
run_clicks ubuntu analyzer > preview/ubuntu/run.log 2>&1 & a=$!
run_clicks arch tuner > preview/arch/run.log 2>&1 & b=$!
run_clicks portable reference > preview/portable/run.log 2>&1 & c=$!
run_clicks flatpak arrange > preview/flatpak/run.log 2>&1 & d=$!
failed=0
for p in "$a" "$b" "$c" "$d"; do wait "$p" || failed=1; done
if (( failed )); then
 for log in preview/*/run.log; do echo "$log"; tail -20 "$log"; done
 exit 1
fi
mkdir -p verify/help
for group in ubuntu arch portable flatpak; do
  cp "preview/$group/help.png" "verify/help/$group.png"
  cp "preview/$group/help.png.txt" "verify/help/$group.png.txt"
  case "$group" in
    ubuntu) context='Analyzer, no sound' ;;
    arch) context='Music & tuner, shortcuts' ;;
    portable) context='Reference recordings, tremolo' ;;
    flatpak) context='Arrange, no sound' ;;
  esac
  printf '%s F1 and search (%s) passed. ' "$group" "$context"
  grep -E '^(helpOpen|helpTopic|helpResults)=' "verify/help/$group.png.txt" | paste -sd ' ' -
done
python3 inspect-preview.py
END_OF_FILE

cat >preview-click <<'END_OF_FILE'
#!/bin/bash
set -euo pipefail
Xvfb :77 -nolisten tcp -screen 0 1670x1050x24 -noreset >Xvfb.log 2>&1 &
xvfb=$!
trap 'kill "$xvfb" || true' EXIT
for _ in {1..40}; do
  if xdotool getdisplaygeometry >/dev/null 2>&1; then break; fi
  sleep .05
done
click() {
  xdotool mousemove --window "$win" "$1" "$2"
  sleep .16
  xdotool mousedown 1
  sleep .16
  xdotool mouseup 1
  sleep .16
}
# A mapped window can still be loading. Wait for SDL to process each
# distinct pointer move before sending the next one. This gives ImGui
# time to open the modal, focus search and enable SDL text input.
wait_for_ui() {
  local i
  for ((i=0; i<$1; ++i)); do
    ((++probe))
    xdotool mousemove --window "$win" "$probe" 59
    until grep -Fq " x=$probe y=59 " "$log"; do
      if ! kill -0 "$app" 2>/dev/null; then
        echo "Input stalled in $log at pointer move $probe"
        tail -15 "$log"
        exit 1
      fi
      sleep .02
    done
  done
}
focus_ui() {
  log=$1
  probe=50
  win=$(timeout 8s xdotool search --sync --onlyvisible --name 'MMathEn' | head -1)
  timeout 8s xdotool windowfocus --sync "$win"
  wait_for_ui 2
}
# Run one help lookup per extracted package, covering all four desktop views.
if [[ -n ${1:-} ]]; then
  view=$1
  args=()
  case "$view" in
    analyzer) query='no sound'; topic='No sound' ;;
    tuner) args=(--piano); query='shortcuts'; topic='Keyboard shortcuts' ;;
    reference) query='tremolo'; topic='Arranging notes' ;;
    arrange) args=(--arrange); query='no sound'; topic='No sound' ;;
    *) exit 2 ;;
  esac
  export SDL_AUDIO_DISK_INPUT_FILE=zero.raw SDL_AUDIO_DISK_OUTPUT_FILE=help-audio.raw
  SDL_EVENT_LOGGING=2 timeout 25s ./mmathen "${args[@]}" --seconds 12 --capture help.png >help.stdout 2>&1 &
  app=$!
  focus_ui help.stdout
  if [[ $view = reference ]]; then click 402 30; wait_for_ui 2; fi
  xdotool key --delay 90 F1
  wait_for_ui 4
  if [[ $view = tuner ]]; then
    xdotool type --delay 52 -- "no sound"
    wait_for_ui 3
    xdotool key --delay 90 ctrl+f
    wait_for_ui 4
  fi
  xdotool type --delay 52 -- "$query"
  if [[ $view = arrange ]]; then
    wait_for_ui 3
    xdotool key --delay 100 Down
    wait_for_ui 2
    xdotool key --delay 100 Up
  fi
  wait "$app" || { tail -15 help.stdout; exit 1; }
  grep -qx saved=1 help.png.txt
  grep -qx helpOpen=1 help.png.txt
  grep -Eq '^helpResults=[1-9][0-9]*$' help.png.txt
  grep -Fq "helpTopic=$topic" help.png.txt
  if [[ $view = arrange ]]; then grep -qx arrangeView=1 help.png.txt; grep -qx tick=0 help.png.txt; grep -qx track=0 help.png.txt; fi
  if [[ $view = tuner ]]; then grep -qx tunerView=1 help.png.txt; fi
  if [[ $view = reference ]]; then grep -q '^referenceReady=' help.png.txt; fi
fi
# Wait for the menu to open and for the note to decay before capture.
# A long list of keyboard events can consume several seconds on a busy host.
while read -r ins panel midi steps; do
  sec=10
  if (( steps < 0 )); then sec=13; fi
  # Two UI frames per step can take over half a second under load.
  # Keep enough time after the click for the full note and trailing silence.
  if (( steps > 0 )); then sec=$((13 + (2*steps+2)/3)); fi
  if [[ $ins = soft || $ins = slow ]]; then sec=12; fi
  export SDL_AUDIO_DISK_INPUT_FILE=zero.raw SDL_AUDIO_DISK_OUTPUT_FILE="$ins.raw"
  SDL_EVENT_LOGGING=2 timeout "$((sec+20))s" ./mmathen --mic "--$panel" --seconds "$sec" --capture "$ins.png" >"$ins.stdout" 2>&1 &
  app=$!
  focus_ui "$ins.stdout"
  case "$ins" in
    piano|orchestra) click 909 678 ;;
    scale-up|scale-down)
      click 943 865
      sleep .12
      xdotool mousemove --window "$win" 1090 725
      xdotool click --repeat 5 --delay 65 5
      sleep .15
      if [[ $ins = scale-up ]]; then click 1102 725; else click 1190 725; fi
      ;;
    strum) click 1025 241; click 988 618 ;;
    soft|slow)
      click 531 188
      wait_for_ui 3
      if [[ $ins = soft ]]; then click 558 219; else click 693 292; fi
      wait_for_ui 3
      xdotool key Escape
      wait_for_ui 2
      if [[ $ins = soft ]]; then click 908 678; else click 1161 678; fi
      ;;
    balance)
      click 666 186
      wait_for_ui 3
      click 758 389
      wait_for_ui 2
      click 821 536
      sleep .6
      click 896 536
      ;;
    guitar) click 1104 241; click 892 487 ;;
    ukulele|mandolin|mandola) click 1104 241; click 892 420 ;;
    violin|viola|cello|bass|double-bass) click 1009 241; click 892 420 ;;
    *)
      click 415 186
      wait_for_ui 3
      if [[ $ins = pure ]]; then
        xdotool key --delay 200 Up
        sleep .15
        xdotool key Return
      elif (( steps < 0 )); then
        # Scroll to the end and click the requested row. With keyboard
        # navigation alone, End can leave focus on a different visible row.
        xdotool key End
        wait_for_ui 5
        # Count from the last row. Low woodwinds, Section players and
        # Mutes and felt each have four rows and a 28 px heading.
        row=$((-steps-1))
        click 342 "$((662 - 23*row - 28*(row/4)))"
      else
        # ImGui may process a repeated key press and release in separate
        # frames. Avoid queuing a long run of arrows ahead of Play on click.
        for ((i=0; i<steps; ++i)); do
          xdotool key Down
          wait_for_ui 2
        done
        xdotool key Return
      fi
      wait_for_ui 3
      click 1004 241
      case "$midi" in
        48) click 1043 381 ;;
        55) click 1089 381 ;;
        60) click 875 626 ;;
        72) click 1155 626 ;;
        84) click 1427 626 ;;
      esac
      ;;
  esac
  wait "$app" || { tail -15 "$ins.stdout"; exit 1; }
  printf '%s ' "$ins"
  grep -E '^(instrument|tuning|previewVoice)=' "$ins.png.txt" | paste -sd ' ' -
done <cases
END_OF_FILE

cat >inspect-preview.py <<'END_OF_FILE'
#!/usr/bin/env python3
"""Check package instrument previews via isolated displays and SDL disk audio."""
from pathlib import Path
from math import sqrt,cos,pi,isfinite,log10
import array, hashlib, sys
# Use independent expectations for the Sound order, panel names and played notes.
# Each entry names the sample, test key, instrument panel and expected MIDI note.
sounds = [
    ('Pure tone','pure','piano',60),
    ('Grand piano','piano','piano',60),
    ('Full orchestra','orchestra','orchestra',60),
    ('String ensemble','strings','piano',60),
    ('Woodwind ensemble','winds','piano',60),
    ('Brass ensemble','brass','piano',60),
    ('Solo violin','violin','violin',55),
    ('Violin section','violins','piano',60),
    ('Viola section','viola','viola',48),
    ('Cello section','cello','cello',36),
    ('Double bass','double-bass','double-bass',28),
    ('Pizzicato violins','pizz-violins','piano',60),
    ('Pizzicato cellos','pizz-cellos','piano',60),
    ('Pizzicato bass','pizz-bass','piano',48),
    ('Piccolo','piccolo','piano',84),
    ('Flute','flute','piano',60),
    ('Oboe','oboe','piano',60),
    ('Clarinet','clarinet','piano',60),
    ('Bassoon','bassoon','piano',60),
    ('Trumpet','trumpet','piano',60),
    ('French horn','horn','piano',60),
    ('Tenor trombone','trombone','piano',60),
    ('Tuba','tuba','piano',48),
    ('Timpani','timpani','piano',48),
    ('Glockenspiel','glockenspiel','piano',84),
    ('Xylophone','xylophone','piano',72),
    ('Marimba','marimba','piano',60),
    ('Tubular bells','chimes','piano',72),
    ('Concert harp','harp','piano',60),
    ('Mandolin','mandolin','mandolin',55),
    ('Mandolin A-50','mandolin-a50','piano',55),
    ('Mandola','mandola','mandola',48),
    ('Steel guitar','guitar','guitar',40),
    ('Nylon guitar','nylon','piano',60),
    ('Electric bass','bass','bass',28),
    ('Tenor ukulele','ukulele','ukulele',67)]
last_sounds = [
    ('Felt piano','felt','piano',60),
    ('Muted strings','muted-strings','piano',60),
    ('Muted trumpet','muted-trumpet','piano',60),
    ('Damped harp','damped-harp','piano',60),
    ('Violin duo','violin-duo','piano',60),
    ('Cello choir','cello-choir','piano',60),
    ('Flute duo','flute-duo','piano',60),
    ('Horn choir','horn-choir','piano',60),
    ('Alto flute','alto-flute','piano',60),
    ('English horn','english-horn','piano',60),
    ('Bass clarinet','bass-clarinet','piano',48),
    ('Contrabassoon','contrabassoon','piano',48)]
extras = [
    ('Steel guitar','strum','guitar',45),
    ('Grand piano','soft','piano',60),
    ('Grand piano','slow','piano',60),
    ('Full orchestra','balance','orchestra',60),
    ('Grand piano','scale-up','piano',60),
    ('Full orchestra','scale-down','orchestra',72)]
cases=[]
groups=['ubuntu','arch','portable','flatpak']
for index,(voice,name,panel,midi) in enumerate(sounds+last_sounds+extras):
    steps=index-1 if panel=='piano' and index<len(sounds) else 0
    if len(sounds)<=index<len(sounds)+len(last_sounds):
        steps=index-len(sounds)-len(last_sounds)
    group=groups[index%len(groups)]
    cases.append((group,voice,name,panel,midi,steps))
if '--plan' in sys.argv:
    for group,_,name,panel,midi,steps in cases: print(group,name,panel,midi,steps)
    raise SystemExit(0)
fs=48000
versions={}
levels={}
for group,voice,name,panel,midi,steps in cases:
    path=Path('preview')/group/name
    info=dict(line.split('=',1) for line in path.with_suffix('.png.txt').read_text().splitlines() if '=' in line)
    assert info['previewVoice']==voice,(name,info.get('previewVoice'))
    assert info['instrument'].lower()==panel.replace('-',' ') and info['audioDriver']=='disk' and info['saved']=='1',name
    assert not info['audioError'] and int(info['inputFrames'])>0 and float(info['inputPeakDb'])<=-100,name
    samples=array.array('f',path.with_suffix('.raw').read_bytes())
    assert len(samples)%2==0 and all(isfinite(x) for x in samples),name
    peak=max(map(abs,samples)); assert .002<peak<1,(name,peak)
    left,right=samples[::2],samples[1::2]
    assert max(map(abs,left))>.002 and max(map(abs,right))>.002,name
    first=next(i for i,x in enumerate(left) if abs(x)>.001*peak)
    last=len(left)-next(i for i,x in enumerate(reversed(left)) if abs(x)>.001*peak)
    assert first>int(.15*fs) and last-first>.1*fs and len(left)-last>.08*fs,(name,first,last,len(left))
    sound=left[first:last]
    rms=sqrt(sum(x*x for x in sound)/len(sound))
    analysis=sound[int(.02*fs):int(.36*fs)]
    hz=440*2**((midi-69)/12)
    def power(freq):
        k=2*cos(2*pi*freq/fs)
        u=v=0.0
        for x in analysis:
            v,u=u,k*u-v+x
        return 4*(u*u+v*v-k*u*v)/(len(analysis)**2)
    def band(center):
        return max(power(center*2**(cents/1200)) for cents in range(-30,31,3))
    powers=[band(hz*k) for k in range(1,9)]
    relative=sqrt(sum(powers[1:])/sum(powers))
    assert sum(powers)>.01*rms*rms,(name,hz,powers,rms)
    print(f'{group:8} {name:9} {voice:18} expected {hz:7.2f} Hz, peak {20*log10(peak):6.2f} dBFS, RMS {20*log10(rms):6.2f} dBFS, duration {len(sound)/fs:.3f} s, relative overtone amplitude {relative:.4f}, silent before and after')
    if name.startswith('scale-'):
        seq=[60,62,64,65,67,69,71,72]
        if name=='scale-down': seq.reverse()
        assert 3.2<len(sound)/fs<3.9,(name,len(sound)/fs)
        for i,note in enumerate(seq):
            analysis=sound[round((.4*i+.04)*fs):round((.4*i+.27)*fs)]
            freq=440*2**((note-69)/12)
            harmonic=max(band(freq*k) for k in range(1,7))
            assert harmonic>1.e-6,(name,note,harmonic)
        print(name,'all eight notes detected with 400 ms spacing. Expected MIDI order',seq)
    levels[name]=rms
    if name=='pure': assert relative<.02
    if name=='slow': assert 2.24<len(sound)/fs<2.75, len(sound)/fs
    if name=="balance": assert .5<len(sound)/fs<1.5,len(sound)/fs
    versions[name]=hashlib.sha256(sound.tobytes()).hexdigest()
assert len(set(versions.values()))==len(cases),versions
assert levels['soft']<.8*levels['piano'],(levels['soft'],levels['piano'])
print(len(cases),'distinct virtual playback tests passed including',len(sounds)+len(last_sounds),'sounds, guitar strum, lighter touch, slower arpeggio, orchestral brass Solo with Hear mix and Stop, and ascending and descending scales.')
END_OF_FILE

cat >package-notice.py <<'END_OF_FILE'
from pathlib import Path
from hashlib import sha256
import array,sys
project=Path(Path('repo').read_text().strip())
bank=project/'app/samples/instruments.pcm'
notice=project/'app/samples/NOTICE.txt'
assert bank.stat().st_size>100_000 and notice.stat().st_size>100
data=bank.read_bytes()
expected=array.array('Q',data)
if sys.byteorder=='little': expected.byteswap()
exe=Path('packages/mmathen').read_bytes()
assert expected.tobytes() in exe,'Embedded samples did not match the source instrument bank'
print('Verified embedded sample bank',len(data),'bytes SHA256',sha256(data).hexdigest())
section=notice.read_bytes()
heading=section.splitlines()[0].strip()
assert heading and section.count(heading)==1
previous=b'MMathEn instrument recordings'
files=[Path(p) for p in ('packages/MMathEn/NOTICE.txt','utest/test/deb/usr/share/doc/mmathen/copyright',
       'arch/test/pkg/usr/share/licenses/mmathen/NOTICE','fpk/files/share/doc/mmathen/copyright')]
for target in files:
    base=target.read_bytes()
    for title in {heading,previous}:
        base=base.partition(b'\n\n'+title+b'\n')[0].rstrip()
    updated=base+b'\n\n'+section
    for name in ('LICENSE','THIRD_PARTY_NOTICES.md','SOURCES.md'):
        updated+=b'\n\n'+name.encode('ascii')+b'\n'+(project/name).read_bytes()
    assert updated.count(heading)==1 and updated.count(section)==1
    target.write_bytes(updated)
assert len({p.read_bytes() for p in files})==1
print('Verified exactly one instrument notice, SHA256',sha256(notice.read_bytes()).hexdigest())
# Stage the editable example scores beside each package's instructions.
quick=(project/'docs/Quick-start.pdf').read_bytes()
assert quick.startswith(b'%PDF-') and b'%%EOF' in quick[-1024:]
print('Quick-start.pdf',len(quick),'bytes SHA256',sha256(quick).hexdigest())
guide=(project/'docs/desktop-guide.md').read_bytes()
assert guide and 'MMathEn' in guide.decode('utf8')
print('Offline desktop guide',len(guide),'bytes SHA256',sha256(guide).hexdigest())
scores=sorted((project/'examples/arrangements').glob('*.mmusic'))
for base in ('packages/MMathEn','utest/test/deb/usr/share/doc/mmathen',
             'arch/test/pkg/usr/share/doc/mmathen','fpk/files/share/doc/mmathen'):
    for filename,payload in (('desktop-guide.md',guide),('Quick-start.pdf',quick),
                             *((name,(project/name).read_bytes()) for name in ('LICENSE','THIRD_PARTY_NOTICES.md','SOURCES.md'))):
        manual=Path(base)/filename
        if manual.is_symlink(): manual.unlink()
        manual.write_bytes(payload)
        manual.chmod(0o644)
    folder=Path(base)/'arrangements'
    folder.mkdir(exist_ok=True)
    for old in folder.glob('*.mmusic'):
        if old.name not in {s.name for s in scores}:
            old.unlink()
    for source in scores:
        assert source.is_file() and not source.is_symlink() and source.stat().st_size<=2*1024*1024
        target=folder/source.name
        if target.is_symlink(): target.unlink()
        target.write_bytes(source.read_bytes())
        target.chmod(0o644)
for source in scores: print('Staged example',source.name,'SHA256',sha256(source.read_bytes()).hexdigest())
END_OF_FILE

sed -i "s/@OLD@/$old/g;s/@NEW@/$new/g" package validate
chmod +x launch validate package preview-check preview-click
python3 targets.py --generate
python3 - <<'PY'
import math,array
with open('mic.raw','wb') as f:
    array.array('f',(.1*math.sin(2*math.pi*440*t/48000) for t in range(4*48000))).tofile(f)
PY
mkdir pretest
for script in launch package validate preview-check preview-click; do bash -n "$script"; done
if [[ $mode == --full ]]; then
  ./package
  ./validate | tee verify/checks.log
fi
printf 'Package directory: %s/packages\n' "$r"
printf 'Verification directory: %s/verify\n' "$r"
printf 'Incremental rebuild: %s/rebuild\n' "$r"
