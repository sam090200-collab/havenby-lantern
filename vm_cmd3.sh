echo "### after reset"; date; uname -a
echo "### files"; ls -l /data/lantern
echo "### watch.log"; cat /data/lantern/watch.log
echo "### lantern.journal"; cat /data/lantern/lantern.journal
echo "### alerts.journal"; cat /data/lantern/alerts.journal
echo "### cpus and clock"; pidin info 2>&1 | head -12
echo "### sshd and shell priority"; pidin -F "%a %b %p %J %n" | grep -e sshd -e "sh$" -e io-sock -e devb | head -12
echo "### end"
