# A clean, lived-in lantern for filming: empty journals, then about two
# weeks of ordinary history (nothing that raises an alert), then the servers
# and the graphical UI. Used by fresh.bat.
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
# the UI first, gently, so it closes its sound device; the caregiver station stays
P=$(pid_of lantern_gui); [ -n "$P" ] && kill $P
for i in 1 2 3; do [ -z "$(pid_of lantern_gui)" ] && break; sleep 1; done
for p in lantern_gui lantern_watch lantern_alertd lantern_scored; do
  P=$(pid_of $p); [ -n "$P" ] && kill -9 $P
done
sleep 1
rm -f /data/lantern/*.journal /data/lantern/watch.log /data/lantern/summary.txt /data/lantern/lantern_summary.txt
$B/lantern_watch > /data/lantern/watch.log 2>&1 < /dev/null &
sleep 2
echo "### seeding history"
d=-12
for m in 3 4 4 3 2 3 4 3 4 4 3; do
  $B/lantern_ui --day $d mood $m > /dev/null
  d=$((d + 1))
done
$B/lantern_ui --day -14 phq9 110100000 > /dev/null
$B/lantern_ui --day -7 phq9 111100100 > /dev/null
$B/lantern_ui --day -7 gad7 1101000 > /dev/null
$B/lantern_ui history
echo "### alerts on record (should be none)"
LD_LIBRARY_PATH=/data/lantern/snd:$LD_LIBRARY_PATH $B/lantern_carer list
