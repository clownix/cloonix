.. image:: /svg/toy_asterisk.svg
   :align: center
   :width: 100%

Asterisk is a telephone exchange in software, begun by Mark Spencer in 1999. Debian trixie has no package of it: the toy
carries an Asterisk 22 compiled for cloonix, with the modules that the demos load and the english prompts. The phones are
baresip, and SIPp for the calls by hundreds. Each demo plays a page of the documentation of Asterisk, SIPp or Kamailio,
and checks at its end that it worked::

    hello_world.py      Hello World: a phone registers with its password, the
                        challenge 401 between, dials 100 and hears hello-world
    secure_calling.py   Secure Calling Tutorial: SIP over TLS on 5061, the voice
                        in SRTP keyed by SDES, a call in clear RTP refused (488)
    nat.py              Configuring res_pjsip to work through NAT: one-way audio
                        behind an nftables masquerade, then rtp_symmetric
    voicemail.py        Voicemail: a message on no answer, the NOTIFY with
                        Messages-Waiting, the mailbox opened by a password in DTMF
    confbridge.py       ConfBridge: eight phones, eight tones, each found again by
                        its frequency in the recording of the conference
    queues.py           Building Queues: four callers and two agents, music on hold
                        as early media for the callers who wait
    transfers.py        Feature Code Call Transfers and Call Parking: #1 for a
                        blind transfer, a call parked on 701 and taken back
    iax2.py             IAX2: two switches joined by a trunk, signalling and voice
                        in UDP 4569 only
    paging.py           Paging and Intercom: one multicast stream that every phone
                        of the lan receives
    ami.py              Asterisk Manager Interface (AMI): a login, an Originate and
                        the events of the call, over TCP 5038
    codecs.py           Codecs and transcoding: G.722, G.711 and GSM in one call,
                        the bytes each costs on the wire
    voice_quality.py    RTCP and the jitter buffer: the loss and the jitter of an
                        a2b measured by RTCP, the jitter absorbed by JITTERBUFFER
    load.py             SIPp: 300 calls with voice, 60 at once, through the switch
    load_balancing.py   Kamailio Dispatcher: three switches behind one proxy, one
                        drained, no call lost

The password of every phone is *cloonix*. The voicemail of 6001 is dialed by ``*98`` and opens with *1234#*. The user of the
manager interface is *demo*, password *cloonix*.

Webshark decodes the calls: SIP and its SDP, the voice in RTP, the keys typed, the RTCP reports, IAX2, and the AMI as
lines of text. Its filters are in the chapter `The web canvas <../../../build-user/doc/webgui.html>`_.
