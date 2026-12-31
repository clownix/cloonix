# after the files: the certificate of this machine, made once, and the client
# compiled, which halves its start; not its config, it holds the passwords
C=/usr/libexec/cloonix/cloonfs
# a directory that was there keeps its mode with some managers
chmod 1777 /var/lib/cloonix /usr/share/cloonix/demos /usr/share/cloonix/pcap
chmod 777 /var/lib/cloonix/bulk
sh ${C}/bin/make_cloonix_cert /usr/share/cloonix/cert || true
[ -s /usr/share/cloonix/cert/cloonix_key.pem ] && \
  chmod 644 /usr/share/cloonix/cert/cloonix_key.pem
python3 -m compileall -q -x cloonix_config ${C}/bin/cloonix_*.py || \
  echo "cloonix: the client is not compiled: slower, nothing else"
if grep -q "clown$" ${C}/etc/cloonix.cfg; then
  echo "cloonix: the passwords of the nets are the ones shipped, change them in"
  echo "/etc/cloonix/cloonix.cfg before opening a port to others"
fi
