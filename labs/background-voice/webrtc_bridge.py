"""TPC BG4 synthetic WebRTC bridge. Two local aiortc peers; no STUN/TURN, mic, Discord or public service."""
import argparse
import asyncio
import ipaddress
import struct
import time
from fractions import Fraction

import av
from aiortc import MediaStreamTrack, RTCConfiguration, RTCPeerConnection, RTCRtpSender

HEADER = struct.Struct("<4sIII")
SAMPLES = 320
SIZE = HEADER.size + SAMPLES * 2

class Bridge(asyncio.DatagramProtocol):
    def __init__(self):
        self.queue = asyncio.Queue(maxsize=12)
        self.client = None
        self.nonce = None
        self.last = 0.0
        self.in_count = self.out_count = self.dropped = 0
        self.transport = None

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        if len(data) != SIZE:
            return
        magic, n0, n1, seq = HEADER.unpack_from(data)
        if magic != b"TPC4":
            return
        now = time.monotonic()
        if self.client is None:
            self.client, self.nonce = addr, (n0, n1)
        if addr != self.client or (n0, n1) != self.nonce:
            return
        self.last = now
        self.in_count += 1
        self.transport.sendto(HEADER.pack(b"TPA4", n0, n1, seq), addr)
        if self.queue.full():
            self.queue.get_nowait()
            self.dropped += 1
        self.queue.put_nowait(data[HEADER.size:])

    def output(self, pcm):
        if self.client is not None and len(pcm) == SAMPLES * 2 and time.monotonic() - self.last < 5:
            packet = HEADER.pack(b"TPR4", *self.nonce, self.out_count) + pcm
            self.transport.sendto(packet, self.client)
            self.out_count += 1

class TestTrack(MediaStreamTrack):
    kind = "audio"
    def __init__(self, bridge):
        super().__init__()
        self.bridge = bridge
        self.pts = 0

    async def recv(self):
        data = await self.bridge.queue.get()
        frame = av.AudioFrame(format="s16", layout="mono", samples=SAMPLES)
        frame.planes[0].update(data)
        frame.sample_rate = 16000
        frame.pts = self.pts
        frame.time_base = Fraction(1, 16000)
        self.pts += SAMPLES
        return frame

async def start_bridge(ip, port):
    loop = asyncio.get_running_loop()
    transport, bridge = await loop.create_datagram_endpoint(Bridge, local_addr=(ip, port))
    a = RTCPeerConnection(RTCConfiguration(iceServers=[]))
    b = RTCPeerConnection(RTCConfiguration(iceServers=[]))
    tasks = set()
    a.addTrack(TestTrack(bridge))
    codecs = [c for c in RTCRtpSender.getCapabilities("audio").codecs if c.mimeType.lower() == "audio/opus"]
    if not codecs:
        raise RuntimeError("Opus missing")
    a.getTransceivers()[0].setCodecPreferences(codecs)
    @b.on("track")
    def on_track(track):
        async def consume():
            resampler = av.AudioResampler(format="s16", layout="mono", rate=16000, frame_size=SAMPLES)
            while True:
                frame = await track.recv()
                for out in resampler.resample(frame):
                    bridge.output(bytes(out.planes[0])[:SAMPLES * 2])
        task = asyncio.create_task(consume())
        tasks.add(task)
    await a.setLocalDescription(await a.createOffer())
    await b.setRemoteDescription(a.localDescription)
    b.getTransceivers()[0].setCodecPreferences(codecs)
    await b.setLocalDescription(await b.createAnswer())
    await a.setRemoteDescription(b.localDescription)
    deadline = loop.time() + 15
    while a.connectionState != "connected" or b.connectionState != "connected":
        if loop.time() > deadline or "failed" in (a.connectionState,b.connectionState):
            raise RuntimeError("Local WebRTC connection failed")
        await asyncio.sleep(.1)
    print("WebRTC connected (two local peers, Opus).", flush=True)
    return transport, bridge, a, b, tasks

async def main(args):
    ip = ipaddress.ip_address(args.bind)
    if not isinstance(ip, ipaddress.IPv4Address) or not (ip.is_loopback if args.self_test else any(ip in ipaddress.ip_network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16"))):
        raise SystemExit("Choose a private LAN IPv4 address; 127.0.0.1 only for self-test.")
    transport, bridge, a, b, tasks = await start_bridge(str(ip), args.port)
    try:
        if args.self_test:
            # Send real non-silent synthetic PCM through ICE/DTLS/SRTP/Opus.
            class Client(asyncio.DatagramProtocol):
                def __init__(self): self.ack=0; self.rx=0; self.signal=0
                def datagram_received(self, data, addr):
                    if len(data)==16 and data[:4]==b"TPA4": self.ack+=1
                    if len(data)==SIZE and data[:4]==b"TPR4":
                        self.rx+=1
                        self.signal=max(self.signal,max(abs(x) for x in struct.unpack_from("<320h",data,16)))
            loop=asyncio.get_running_loop()
            ct, client=await loop.create_datagram_endpoint(Client,remote_addr=transport.get_extra_info("sockname"))
            try:
                pcm=struct.pack("<320h", *[int((min(i%40,40-i%40)-10)*140) for i in range(320)])
                for i in range(120):
                    ct.sendto(HEADER.pack(b"TPC4",123,456,i)+pcm)
                    await asyncio.sleep(.02)
                await asyncio.sleep(.5)
                print(f"SELFTEST ack={client.ack} rx={client.rx} peak={client.signal}")
                if client.ack<110 or client.rx<80 or client.signal<100:
                    raise RuntimeError("WebRTC media self-test failed")
            finally: ct.close()
        else:
            print(f"Vita bridge ready at {ip}:{args.port}. START in BG4. Ctrl+C to stop.", flush=True)
            stop=time.monotonic()+600
            while time.monotonic()<stop:
                await asyncio.sleep(2)
                print(f"UDP in={bridge.in_count} WebRTC returned={bridge.out_count} queue_drops={bridge.dropped}",flush=True)
                if bridge.client and time.monotonic()-bridge.last>15:
                    break
    finally:
        for task in tasks: task.cancel()
        await asyncio.gather(*tasks,return_exceptions=True)
        await a.close()
        await b.close()
        transport.close()

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--bind",default="127.0.0.1")
    p.add_argument("--port",type=int,default=8765)
    p.add_argument("--self-test",action="store_true")
    try: asyncio.run(main(p.parse_args()))
    except KeyboardInterrupt: pass
