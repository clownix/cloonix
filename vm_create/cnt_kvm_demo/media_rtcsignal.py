#!/usr/bin/python3
"""rtcsignal - the signalling of the webrtc demo of cloonix.

    rtcsignal [port]           8443 by default

Two peers connect to its port over TCP; each line one sends, an offer, an
answer or a candidate in JSON, goes to the other, and each pair of
connections is a call of its own. A browser does the same through a
websocket of its page: WebRTC leaves the signalling to the application,
and only the SDP and the candidates it carries are of the standard.
"""
import asyncio
import sys

WAITING = []


async def forward(reader, writer, name):
    while True:
        line = await reader.readline()
        if not line:
            break
        writer.write(line)
        await writer.drain()
        print("rtcsignal: %s %d bytes" % (name, len(line)), flush=True)
    writer.close()


async def peer(reader, writer):
    who = writer.get_extra_info("peername")
    print("rtcsignal: a peer from %s:%d" % who, flush=True)
    if not WAITING:
        WAITING.append((reader, writer, who))
        return
    r1, w1, who1 = WAITING.pop()
    print("rtcsignal: a call between %s and %s" % (who1[0], who[0]),
          flush=True)
    await asyncio.gather(forward(r1, writer, "%s to %s" % (who1[0], who[0])),
                         forward(reader, w1, "%s to %s" % (who[0], who1[0])))


async def main(port):
    server = await asyncio.start_server(peer, "0.0.0.0", port)
    print("rtcsignal: listening on tcp %d" % port, flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main(int(sys.argv[1]) if len(sys.argv) > 1 else 8443))
