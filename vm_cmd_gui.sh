# Start (or restart) the graphical UI on the QNX VM.
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
echo "### system"; uname -a; date
# lantern_gui closes its sound device when asked to stop; give it a moment
# (the caregiver station, if one is open, is left alone)
for p in lantern_gui sw-vsync; do P=$(pid_of $p); [ -n "$P" ] && kill $P; done
for i in 1 2 3; do [ -z "$(pid_of lantern_gui)" ] && break; sleep 1; done
P=$(pid_of lantern_gui); [ -n "$P" ] && kill -9 $P
sleep 1
# newer programs copied over by gui_push.bat: stop the servers, swap them in
if ls $B/*.new > /dev/null 2>&1; then
  echo "### installing new programs"
  for p in lantern_watch lantern_alertd lantern_scored; do P=$(pid_of $p); [ -n "$P" ] && kill -9 $P; done
  sleep 1
  for f in $B/*.new; do mv -f $f ${f%.new}; done
  chmod 755 $B/*
fi
echo "### files"; ls -l $B /data/lantern/assets
if [ -z "$(pid_of lantern_watch)" ]; then
  echo "### starting the servers"
  $B/lantern_watch > /data/lantern/watch.log 2>&1 < /dev/null &
  sleep 2
fi
echo "### registered names"; ls /dev/name/local/

# QNX Sound (optional): see snd_up.sh, which gui_push.bat and gui_vm.bat copy over
[ -f /data/lantern/bin/snd_up.sh ] && . /data/lantern/bin/snd_up.sh
export TZ=CST-8
echo "### starting lantern_gui"
nohup $B/lantern_gui > /data/lantern/gui.log 2>&1 < /dev/null &
sleep 5
echo "### processes"; pidin -F "%a %b %p %J %n" | grep lantern
echo "### gui log"; cat /data/lantern/gui.log
echo "### cpu"; pidin -F "%a %b %N %J %H" | grep lantern_gui | head -3
echo "### end"
