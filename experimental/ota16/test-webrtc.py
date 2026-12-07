#!/usr/bin/env python3
"""Exercise the actual production protocol code, with synthetic media only."""
import asyncio, ctypes, http.server, importlib.metadata, json, os, pathlib, signal
import subprocess, sys, tempfile, threading, time, urllib.parse, urllib.request
from importlib.util import find_spec
from onvif import ONVIFCamera
from zeep.exceptions import Fault

HERE=pathlib.Path(__file__).resolve().parent
src=pathlib.Path.cwd()
with tempfile.TemporaryDirectory(prefix="lsc-protocol-") as tmp:
    work=pathlib.Path(tmp)
    flag=work/"speaker-enable"
    flag.write_text("1\n");flag.chmod(0o600)
    # Test-only modifications: loopback bind and isolated owner-checked flag.
    s=(src/"src/rtsp_server.c").read_text()
    old='"/etc/config/alixer-speaker-enable"'
    assert s.count(old)==1
    s=s.replace(old,json.dumps(str(flag)))
    assert s.count("s.st_uid==0")==1
    s=s.replace("s.st_uid==0","s.st_uid==geteuid()")
    assert s.count("addr.sin_addr.s_addr = htonl(INADDR_ANY);")==1
    s=s.replace("addr.sin_addr.s_addr = htonl(INADDR_ANY);","addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);")
    (work/"rtsp-fixture.c").write_text(s)
    libfile=work/"fixture.so"
    subprocess.run(["gcc","-D_GNU_SOURCE","-std=gnu99","-O2","-shared","-fPIC","-pthread","-Wl,--no-undefined","-Iinclude",
        str(HERE.parent/"ota14"/"protocol-fixture.c"),str(work/"rtsp-fixture.c"),"src/onvif.c","src/onvif_ptz.c","src/auth.c","src/onvif_auth.c","-lm","-o",str(libfile)],check=True)
    lib=ctypes.CDLL(str(libfile))
    lib.fixture_returned.restype=ctypes.c_uint64
    lib.onvif_dispatch.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.c_char_p,ctypes.c_char_p,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
    assert lib.fixture_start()==0
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            n=int(self.headers.get("Content-Length","0"))
            if n>16384:self.send_error(400);return
            b=self.rfile.read(n);o=ctypes.create_string_buffer(16384);size=ctypes.c_size_t()
            path=urllib.parse.urlsplit(self.path).path
            rc=lib.onvif_dispatch(path.encode(),b"",b,b"127.0.0.1:18080",o,len(o),ctypes.byref(size))
            if rc or not size.value:self.send_error(500);return
            data=o.raw[:size.value]
            if self.server.legacy:
                data=data.replace(b"DefaultAbsolutePantTiltPositionSpace",b"DefaultAbsolutePanTiltPositionSpace")
            self.send_response(200);self.send_header("Content-Type","application/soap+xml; charset=utf-8");self.send_header("Content-Length",str(len(data)));self.end_headers();self.wfile.write(data)
        def log_message(self,*a):pass
    server=http.server.HTTPServer(("127.0.0.1",18080),Handler)
    server.legacy=False
    th=threading.Thread(target=server.serve_forever,daemon=True);th.start()
    async def verify_onvif():
        print("onvif-zeep-async",importlib.metadata.version("onvif-zeep-async"),flush=True)
        async def test(legacy):
            server.legacy=legacy
            cam=ONVIFCamera("127.0.0.1",18080,"fixture","fixture-pass-14",
                wsdl_dir=str(pathlib.Path(find_spec("onvif").origin).parent/"wsdl"),
                encrypt=True,adjust_time=False,no_cache=True)
            try:
                await cam.update_xaddrs()
                cam.get_definition("ptz")
                media=await cam.create_media_service()
                profiles=await media.GetProfiles()
                valid=[p for p in profiles if p.VideoEncoderConfiguration and p.PTZConfiguration
                    and (p.PTZConfiguration.DefaultContinuousPanTiltVelocitySpace is not None
                         or p.PTZConfiguration.DefaultContinuousZoomVelocitySpace is not None)]
                if legacy:
                    print("OTA13 XML accepted profiles:",len(valid),flush=True)
                    return len(valid)
                assert [p.token for p in valid]==["main","sub"],repr(profiles)
                ptz=await cam.create_ptz_service()
                p=valid[0]
                req=ptz.create_type("GetConfigurationOptions");req.ConfigurationToken=p.PTZConfiguration.token
                options=await ptz.GetConfigurationOptions(req)
                assert options.Spaces.ContinuousPanTiltVelocitySpace
                assert options.Spaces.ContinuousPanTiltVelocitySpace[0].URI==p.PTZConfiguration.DefaultContinuousPanTiltVelocitySpace
                req=ptz.create_type("GetStatus");req.ProfileToken=p.token
                status=await ptz.GetStatus(req)
                assert status.MoveStatus.PanTilt=="UNKNOWN" and status.Error=="Calibration required"
                await ptz.GetPresets({"ProfileToken":p.token})
                try:
                    await ptz.ContinuousMove({"ProfileToken":p.token,"Velocity":{"PanTilt":{"x":0.1,"y":0.0}}})
                except Fault:
                    pass
                else:
                    raise AssertionError("Uncalibrated movement was not rejected")
                print("PASS actual ONVIF client: capabilities, Frigate profile filter, PTZ options/status/presets, uncalibrated motion rejected",flush=True)
                return len(valid)
            finally:await cam.close()
        await test(False)
        try:
            n=await test(True)
            assert n==0,("Expected exact OTA13 regression",n)
            print("Legacy comparison:",n,"accepted profiles",flush=True)
        except Exception as e:
            print("Legacy XML rejected by real client:",type(e).__name__,flush=True)
        finally:server.legacy=False
    go=None;log=None
    try:
        asyncio.run(verify_onvif())
        # Exercise the exact go2rtc version running in the user's Frigate.
        if len(sys.argv)>1:
            goexe=str(pathlib.Path(sys.argv[1]).resolve())
            cfg=work/"go2rtc.yaml"
            from aioice.ice import get_host_addresses
            hosts=get_host_addresses(use_ipv4=True,use_ipv6=False)
            assert hosts,"CI runner has no non-loopback ICE address"
            ice_host=hosts[0]
            cfg.write_text('api:\n  listen: "127.0.0.1:11984"\nrtsp:\n  listen: "127.0.0.1:18555"\nwebrtc:\n  listen: "127.0.0.1:18556"\n  candidates: ["127.0.0.1:18556"]\n  ice_servers: []\nlog:\n  level: debug\nstreams:\n  fixture: "rtsp://fixture:fixture-pass-14@127.0.0.1:18554/main"\n  fixture_sub: "rtsp://fixture:fixture-pass-14@127.0.0.1:18554/sub#backchannel=0"\n'.replace("127.0.0.1:18556",ice_host+":18556"))
            log=open(work/"go2rtc.log","w+")
            go=subprocess.Popen([goexe,"-config",str(cfg)],stdout=log,stderr=subprocess.STDOUT)
            base="http://127.0.0.1:11984/api/streams"
            def request(params=None,method="GET"):
                url=base+("?"+urllib.parse.urlencode(params) if params else "")
                with urllib.request.urlopen(urllib.request.Request(url,method=method),timeout=10) as r:
                    b=r.read();return json.loads(b) if b else {}
            for i in range(50):
                try:request();break
                except Exception:time.sleep(.1)
            else:raise RuntimeError("go2rtc not ready")
            def probe(name):
                return request({"src":name,"video":"all","audio":"all","microphone":""})
            def medias(s):
                return [m for p in s.get("producers",[]) for m in p.get("medias",[])]
            main=medias(probe("fixture"));sub=medias(probe("fixture_sub"))
            print("go2rtc main",main,"sub",sub,flush=True)
            assert any("audio, sendonly, PCMU" in m for m in main),main
            assert not any("audio, sendonly" in m for m in sub),sub
            # Keep a video+audio restream client attached while opening a return.
            import socket
            sock=socket.create_connection(("127.0.0.1",18555),timeout=3)
            sock.settimeout(4)
            buf=b""
            def receive_response():
                global buf
                while True:
                    if buf.startswith(b"$") and len(buf)>=4:
                        n=4+int.from_bytes(buf[2:4],"big")
                        if len(buf)>=n:buf=buf[n:];continue
                    if buf.startswith(b"RTSP/") and b"\r\n\r\n" in buf:
                        h,bod=buf.split(b"\r\n\r\n",1)
                        n=0
                        for line in h.split(b"\r\n")[1:]:
                            if line.lower().startswith(b"content-length:"):n=int(line.split(b":",1)[1])
                        if len(bod)>=n:
                            buf=bod[n:];return h.decode(),bod[:n]
                    b=sock.recv(65536)
                    if not b:raise RuntimeError("restream socket closed")
                    buf+=b
            url="rtsp://127.0.0.1:18555/fixture"
            def rtsp(method,uri,cseq,headers=""):
                sock.sendall((f"{method} {uri} RTSP/1.0\r\nCSeq: {cseq}\r\n{headers}\r\n").encode())
                h,b=receive_response();assert "200 OK" in h,h;return h,b
            _,sdp=rtsp("DESCRIBE",url,1,"Accept: application/sdp\r\n")
            controls=[x.split(":",1)[1] for x in sdp.decode().splitlines() if x.startswith("a=control:") and x!="a=control:*"]
            assert len(controls)>=2,controls
            h,_=rtsp("SETUP",url+"/"+controls[0],2,"Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n")
            session=next(x.split(":",1)[1].strip().split(";")[0] for x in h.splitlines() if x.lower().startswith("session:"))
            rtsp("SETUP",url+"/"+controls[1],3,"Transport: RTP/AVP/TCP;unicast;interleaved=2-3\r\nSession: "+session+"\r\n")
            rtsp("PLAY",url,4,"Session: "+session+"\r\n")
            # Consume actual RTP continuously, including after audio injection.
            # go2rtc's downstream RTSP server need not answer GET_PARAMETER.
            counts=[0,0];errors=[];stop=threading.Event()
            def drain():
                global buf
                sock.settimeout(.5)
                try:
                    while not stop.is_set():
                        while len(buf)>=4:
                            if buf[0]!=36:raise AssertionError("Corrupt interleaved restream frame")
                            n=4+int.from_bytes(buf[2:4],"big")
                            if len(buf)<n:break
                            ch=buf[1]
                            if ch in (0,2):counts[ch//2]+=1
                            buf=buf[n:]
                        try:b=sock.recv(65536)
                        except TimeoutError:continue
                        if not b:raise RuntimeError("restream socket closed")
                        buf+=b
                except Exception as e:
                    if not stop.is_set():errors.append(e)
            reader=threading.Thread(target=drain,daemon=True);reader.start()
            try:
                deadline=time.monotonic()+5
                while min(counts)<5 and time.monotonic()<deadline and not errors:time.sleep(.05)
                assert min(counts)>=5 and not errors,(counts,errors)
                # Match Frigate: repeat microphone capability probes during a persistent recorder.
                for attempt in range(5):
                    m=medias(probe("fixture"))
                    print("active capability probe",attempt+1,m,flush=True)
                    assert any("audio, sendonly, PCMU" in v for v in m),("return track lost",attempt+1,m)
                print("PASS five repeated go2rtc probes with active recording",flush=True)
                before=lib.fixture_returned();old_counts=counts[:]
                request({"dst":"fixture","src":"rtsp://fixture:fixture-pass-14@127.0.0.1:18554/sub#backchannel=0&media=audio"},"POST")
                deadline=time.monotonic()+8
                while time.monotonic()<deadline and not errors:
                    if lib.fixture_returned()>=before+3200 and all(counts[i]>=old_counts[i]+5 for i in range(2)):break
                    time.sleep(.1)
                received=lib.fixture_returned()-before
                assert received>=3200 and not errors,(received,errors)
                assert all(counts[i]>=old_counts[i]+5 for i in range(2)),(counts,old_counts)
                for attempt in range(3):
                    m=medias(probe("fixture"))
                    assert any("audio, sendonly, PCMU" in v for v in m),("return track lost after talkback",attempt+1,m)
                print("PASS repeated capability probes after talkback",flush=True)
                # Stop the synthetic RTSP talk source before testing the browser-equivalent
                # path. Its silence is never sent to real hardware; fixture uses RAM only.
                request({"dst":"fixture","src":""},"POST")
                time.sleep(2)
                quiet=lib.fixture_returned();time.sleep(.4);assert lib.fixture_returned()==quiet,"previous talk source still active"
                from aiortc import RTCPeerConnection, RTCConfiguration, RTCSessionDescription, RTCRtpSender, AudioStreamTrack
                from av import AudioFrame
                from fractions import Fraction
                class Silence(AudioStreamTrack):
                    def __init__(self):
                        super().__init__();self.pts=0;self.started=time.monotonic()
                    async def recv(self):
                        delay=self.started+self.pts/8000-time.monotonic()
                        if delay>0:await asyncio.sleep(delay)
                        f=AudioFrame(format="s16",layout="mono",samples=160)
                        for plane in f.planes:plane.update(bytes(plane.buffer_size))
                        f.sample_rate=8000;f.pts=self.pts;f.time_base=Fraction(1,8000);self.pts+=160
                        return f
                async def web_rtc():
                    pc=RTCPeerConnection(RTCConfiguration(iceServers=[]))
                    audio=pc.addTransceiver(Silence(),direction="sendrecv")
                    caps=[c for c in RTCRtpSender.getCapabilities("audio").codecs if c.mimeType.lower()=="audio/pcmu"]
                    assert caps
                    audio.setCodecPreferences(caps)
                    pc.addTransceiver("video",direction="recvonly")
                    tasks=[];incoming=[0]
                    @pc.on("track")
                    def got_track(track):
                        async def consume():
                            try:
                                while True:
                                    await track.recv()
                                    if track.kind=="audio":incoming[0]+=1
                            except Exception:pass
                        tasks.append(asyncio.create_task(consume()))
                    try:
                        await pc.setLocalDescription(await pc.createOffer())
                        def exchange():
                            req=urllib.request.Request("http://127.0.0.1:11984/api/webrtc?src=fixture",
                                data=pc.localDescription.sdp.encode(),headers={"Content-Type":"application/sdp"},method="POST")
                            with urllib.request.urlopen(req,timeout=12) as res:return res.read().decode()
                        answer=await asyncio.to_thread(exchange)
                        assert "m=audio " in answer and "a=sendrecv" in answer,answer
                        await pc.setRemoteDescription(RTCSessionDescription(sdp=answer,type="answer"))
                        deadline=time.monotonic()+12
                        while pc.connectionState!="connected" and time.monotonic()<deadline:await asyncio.sleep(.1)
                        assert pc.connectionState=="connected",pc.connectionState
                        before_rtc=lib.fixture_returned()
                        until=time.monotonic()+8
                        while time.monotonic()<until:
                            if lib.fixture_returned()>=before_rtc+3200 and incoming[0]>=5:break
                            await asyncio.sleep(.1)
                        received_rtc=lib.fixture_returned()-before_rtc
                        assert received_rtc>=3200 and incoming[0]>=5,(received_rtc,incoming[0],pc.connectionState)
                        print("PASS real WebRTC ICE/DTLS and PCMU bidirectional audio:",received_rtc,"bytes to fixture,",incoming[0],"decoded incoming frames",flush=True)
                    finally:
                        await pc.close()
                        for task in tasks:task.cancel()
                asyncio.run(web_rtc())
                print("PASS actual go2rtc 1.9.14: PCMU backchannel negotiated and",received,"synthetic bytes reached speaker queue; video/audio packets continued",counts[0]-old_counts[0],counts[1]-old_counts[1],flush=True)
            finally:
                stop.set();sock.close();reader.join(timeout=2)
    except Exception:
        if log:
            log.flush();log.seek(0)
            print(log.read()[-12000:],file=sys.stderr)
        raise
    finally:
        if go:
            go.terminate()
            try:go.wait(timeout=5)
            except subprocess.TimeoutExpired:go.kill();go.wait()
        if log:log.close()
        server.shutdown();server.server_close()
        start=time.monotonic();lib.fixture_stop()
        assert time.monotonic()-start<10
        print("PASS RTSP shutdown drains connected sockets",flush=True)
