# Start the graphical UI playing the demo script (after vm_cmd_fresh.sh).
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
P=$(pid_of lantern_gui); [ -n "$P" ] && kill $P && sleep 1
. /data/lantern/bin/snd_up.sh
export TZ=CST-8
nohup $B/lantern_gui --autopilot /data/lantern/autopilot.txt > /data/lantern/gui.log 2>&1 < /dev/null &
sleep 1
pidin -F "%a %N" | grep lantern_gui
