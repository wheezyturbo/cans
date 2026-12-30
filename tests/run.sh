#!/bin/sh
# Drives cans in a real terminal (tmux) against a simulated headset.
# usage: tests/run.sh [path/to/cans]        needs tmux and python3
bin=$(realpath "${1:-$(dirname "$0")/../cans}")
cd "$(dirname "$0")" || exit 1

rt=$(mktemp -d)
port=$((20000 + $$ % 10000))
log=$rt/log
export XDG_RUNTIME_DIR="$rt" LC_ALL="${CANS_LOCALE:-C.UTF-8}" ASAN_OPTIONS=detect_leaks=0
fails=0 n=0 server=

headset() { python3 headset.py "$port" "$log" 2>>"$rt/headset.err" & server=$!; }
trap 'exit 1' HUP INT TERM PIPE
trap 'tmux -S "$rt/tmux" kill-server 2>/dev/null; kill $server 2>/dev/null; rm -rf "$rt"' EXIT

screen() { tmux -S "$rt/tmux" capture-pane -p -t cans; }
keys()   { tmux -S "$rt/tmux" send-keys -t cans "$@"; sleep 0.05; }
click()  { # button column row, counted from 1; then let go
	tmux -S "$rt/tmux" send-keys -t cans -l "$(printf '\033[<%d;%d;%dM\033[<%d;%d;%dm' "$1" "$2" "$3" "$1" "$2" "$3")"
	sleep 0.05
}
event()  { python3 headset.py "$port" -c "$1"; }
c()      { "$bin" "$@"; }                          # goes to the open panel
direct() { "$bin" -a "tcp:$port" "$@"; }           # opens its own connection
shows()  { screen | grep -q -- "$1"; }
hides()  { ! screen | grep -q -- "$1"; }
got()    { grep -qx -- "$1" "$log"; }              # the headset received this
is()     { want=$1; shift; [ "$("$@" 2>&1)" = "$want" ]; }

# t description command...   passes as soon as the command does, within 10 s
t() {
	what=$1 i=0
	shift
	n=$((n + 1))
	until "$@" 2>/dev/null; do
		i=$((i + 1))
		if [ $i -ge 50 ]; then
			echo "FAIL $what"
			screen
			tail -5 "$log"
			fails=$((fails + 1))
			return
		fi
		sleep 0.2
	done
	echo "ok   $what"
}
launch() {
	tmux -S "$rt/tmux" -f /dev/null new-session -d -s cans -x "$1" -y "$2" \
		"'$bin' -a tcp:$port 2>'$rt/err'; echo exit \$? >>'$rt/err'; sleep 600"
	tmux -S "$rt/tmux" set -g status off
}
exited() { grep -q '^exit 0$' "$rt/err"; }
clean()  { ! grep -E 'runtime error|Sanitizer' "$rt/err" && ! grep ERROR "$log" && ! [ -s "$rt/headset.err" ]; }

is "cans: No test headset on port $port" direct mode || { echo "port $port is taken"; exit 1; }
headset
sleep 0.5

# from the shell, without a panel
t "status bar line" is "82% nc" direct -s
direct mode ambient
t "a setting is kept" is ambient direct mode
direct multipoint off
t "a setting that disconnects is kept" is off direct multipoint
t "and was confirmed" got "1 98 00 07 01"
direct multipoint on
t "bad value" is "cans: Expected a number from 0 to 30" direct volume 31
t "bad command" is "cans: No command called sing" direct sing
direct mode nc

# the panel
launch 120 34
t "connects" shows "WH-CH720N   LDAC · firmware 1.0.8"
t "track" shows "Teardrop  Massive Attack"
keys j 5 l
t "ambient level" got "1 68 17 01 01 00 00 13"
keys o
t "off" got "1 68 17 01 00 00 00 13"
keys a
t "ambient" got "1 68 17 01 01 01 00 13"
keys v
t "voices" got "1 68 17 01 01 01 01 13"
keys n
keys g g '}' j j '3' h
t "equalizer band" got "1 58 00 a0 06 0e 08 0a 09 0c 0d"
keys =
t "band back to 0" got "1 58 00 a0 06 0e 0a 0a 09 0c 0d"
c eq bass
t "preset from the shell, through the panel" shows "‹ Bass boost ›"
keys : "eq 1 2 3 4 5 -6" Enter
t "every band" got "1 58 00 a0 06 0b 0c 0d 0e 0f 04"
keys : "bass 11" Enter
t "error is shown" shows "Expected a number from -10 to 10"
keys p
t "pause" got "1 a4 01 00 01"
keys '>'
t "next" shows "Next song"
event "track 夜に駆ける|x|YOASOBI"
t "wide characters" shows "夜に駆ける  YOASOBI"
event "battery 9"
t "battery" shows " 9%"
event "volume 7"
t "volume from the headset" is 7 c volume
event button
t "its button" is ambient c mode

# devices
keys G k k k k k k k
keys : "connect Living" Enter
t "connect a device" got "2 3c 02 01 41 41 3a 42 42 3a 43 43 3a 30 30 3a 30 30 3a 30 33"
line=$(screen | grep -n "Living room" | head -1 | cut -d: -f1)
click 0 70 "$line"
t "click disconnects it" got "2 3c 02 00 41 41 3a 42 42 3a 43 43 3a 30 30 3a 30 30 3a 30 33"
keys x
t "forget asks first" shows "forget Living room TV?"
keys n
t "no means no" shows "Living room TV"
keys x
t "asks again" shows "forget Living room TV?"
keys y
t "forgotten" hides "Living room TV"

# questions the headset asks
keys : "multipoint off" Enter
t "it asks" shows "will disconnect for a moment"
keys y
t "yes reconnects" shows "‹ 15 min ›"
t "and it changed" is off c multipoint

# mouse
line=$(screen | grep -n "Volume  " | head -1 | cut -d: -f1)
click 0 110 "$line"
t "click on a slider" is 30 c volume
click 65 100 "$line"
t "wheel on a slider" is 29 c volume

# trouble
event drop
t "reconnects after a drop" is 29 c volume
event mute
c volume 3 >"$rt/out" 2>&1
t "no answer is an error" grep -q "cans: " "$rt/out"
event drop
kill $server
t "headset gone" shows "trying again"
headset
t "headset back" shows "WH-CH720N"

for size in "70 24" "38 9" "10 3" "1 1" "250 60"; do
	# shellcheck disable=SC2086
	set -- $size
	tmux -S "$rt/tmux" resize-window -t cans -x "$1" -y "$2"
	keys j k G g g
done
tmux -S "$rt/tmux" resize-window -t cans -x 120 -y 34
t "survives resizing" shows "Equalizer"
keys '?'
t "help" shows "noise cancelling, ambient, off"
keys '?' q
t "quits" exited
t "no socket left behind" test ! -e "$rt/cans.sock"
t "nothing complained" clean

echo "$((n - fails)) of $n passed"
[ $fails = 0 ]
