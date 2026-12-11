# The caregiver's end: what is waiting, marking as seen, and that both
# survive the alert server being killed. Run after vm_cmd.sh, which leaves
# four alerts in the journal and the servers stopped.
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
B=/data/lantern/bin
export LD_LIBRARY_PATH=/data/lantern/snd:$LD_LIBRARY_PATH
$B/lantern_watch > /data/lantern/watch.log 2>&1 < /dev/null &
sleep 2
echo "### C1 after a restart, every alert on record is still waiting"
$B/lantern_carer list
echo "### C2 a caregiver marks the two oldest as seen"
$B/lantern_carer seen
$B/lantern_carer seen
$B/lantern_carer list
echo "### C3 kill the alert server; what was seen stays seen"
kill -9 $(pid_of lantern_alertd)
sleep 1
$B/lantern_carer list
echo "### C4 a new high alert arrives"
$B/lantern_ui phq9 000000003
$B/lantern_carer list
echo "### C5 mark everything as seen"
$B/lantern_carer seen all
$B/lantern_carer list
echo "### watch.log"; cat /data/lantern/watch.log
echo "### alerts.journal"; cat /data/lantern/alerts.journal
for p in lantern_watch lantern_alertd lantern_scored; do P=$(pid_of $p); [ -n "$P" ] && kill -9 $P; done
echo "### end"
