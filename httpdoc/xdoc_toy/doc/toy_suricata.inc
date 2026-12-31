.. image:: /svg/toy_suricata.svg
   :align: center
   :width: 100%

A network sensor reads the packets, rebuilds the flows and matches them
against rules that describe known traffic: an attack, a scan, a forbidden
protocol. Beside the path, as an IDS, it reads a copy and writes alerts;
in the path, as an IPS, it can drop what a rule names. It writes its alerts
as JSON lines in *eve.json*.

The Open Information Security Foundation released Suricata in 2010,
multi-threaded from the start. Its rules are close to those of Snort, which
Martin Roesch wrote in 1998.

The toy carries *security/suricata.py* and plays 7 examples of the Suricata
User Guide on containers: the alert of the quickstart, the format of a
rule, rules of one's own, thresholds, datasets, an SSH blacklist kept with
xbits, and the IPS mode of AF_PACKET between two interfaces.
