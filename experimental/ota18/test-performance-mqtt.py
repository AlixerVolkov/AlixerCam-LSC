#!/usr/bin/env python3
"""Real TLS MQTT fixture for discovery + performance cadence, no physical camera."""
import json,os,pathlib,socket,ssl,subprocess,sys,time
exe=pathlib.Path(sys.argv[1]).resolve();d=pathlib.Path(sys.argv[2]).resolve()
cert=d/"cert.pem";key=d/"key.pem";pw=d/"pw";media=d/"state/performance-media"
assert cert.is_file() and key.is_file() and pw.is_file()
def exact(c,n):
    b=b""
    while len(b)<n:
        p=c.recv(n-len(b))
        if not p:raise EOFError()
        b+=p
    return b
def packet(c):
    typ=exact(c,1)[0];n=0;m=1
    for _ in range(4):
        b=exact(c,1)[0];n+=(b&127)*m
        if not b&128:return typ,exact(c,n)
        m*=128
    raise ValueError("invalid length")
def field(s):return len(s).to_bytes(2,"big")+s
def publish_parts(b):
    n=int.from_bytes(b[:2],"big");return b[2:2+n].decode(),b[2+n:]
def send(c,t,b):
    n=len(b);out=bytearray([t])
    while True:
        q=n%128;n//=128;out.append(q|(128 if n else 0))
        if not n:break
    c.sendall(bytes(out)+b)
worker=subprocess.Popen([sys.executable,"-c",'import ctypes,time; assert ctypes.CDLL(None).prctl(15,b"ipcd-lab",0,0,0)==0; time.sleep(60)'])
proc=None
try:
    for _ in range(30):
        if pathlib.Path(f"/proc/{worker.pid}/comm").read_text().strip()=="ipcd-lab":break
        time.sleep(.05)
    else:raise AssertionError("fixture process not named")
    start=int(time.monotonic())
    def update(stamp):
        dt=stamp-start;tmp=media.with_name("performance-media.test")
        tmp.write_text(f"v1 {stamp} {worker.pid} 1 {100+10*dt} {100000+125000*dt} 2 1 {50+5*dt} {50000+25000*dt} 3 2\n")
        tmp.chmod(0o600);os.replace(tmp,media)
    update(start)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0));sock.listen(1);sock.settimeout(10)
        env=dict(os.environ,LSC_LEGACY_ENABLE="1",LSC_CONTROL_ENABLE="0")
        proc=subprocess.Popen([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),
          "perf-fixture","fixture",str(pw),"perf/status/online","perf/cmd/ptz","perf-fixture"],
          env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        raw,_=sock.accept();raw.settimeout(12)
        with ctx.wrap_socket(raw,server_side=True) as c:
            assert packet(c)[0]==0x10;send(c,0x20,b"\0\0")
            assert packet(c)==(0x82,b"\0\1"+field(b"perf/cmd/ptz")+b"\1")
            send(c,0x90,b"\0\1\1")
            discoveries={};samples=[]
            until=time.monotonic()+15
            while len(samples)<2 and time.monotonic()<until:
                typ,b=packet(c)
                if typ==0xc0:send(c,0xd0,b"");continue
                if typ not in (0x30,0x31):continue
                topic,data=publish_parts(b)
                if topic.startswith("homeassistant/") and topic.endswith("/config"):
                    j=json.loads(data)
                    if j.get("state_topic")=="perf/status/performance":
                        assert typ==0x31
                        assert j["entity_category"]=="diagnostic" and j["expire_after"]==150
                        assert j["availability_topic"]=="perf/status/online"
                        discoveries[topic.split("/")[-2]]=j
                if topic=="perf/status/performance":
                    assert typ==0x30,"performance snapshots must not be retained"
                    samples.append(json.loads(data))
                    if len(samples)==1:
                        # Two distinct capture timestamps; no invented initial rate.
                        time.sleep(1.05);update(int(time.monotonic()))
            assert len(samples)==2,len(samples)
            required={"cpu_pct","load_1","load_5","load_15","cpu_media","rss_media","cpu_mqtt","rss_mqtt",
              "cpu_portal","rss_portal","cpu_recovery","rss_recovery","main_fps","main_kbps","sub_fps","sub_kbps",
              "main_push_fails","sub_push_fails","rtsp_connections"}
            assert required<=discoveries.keys(),required-discoveries.keys()
            for k in required:assert f"value_json.{k}" in discoveries[k]["value_template"]
            a,b=samples
            assert a["cpu_pct"] is None and a["main_fps"] is None
            assert 0<=b["cpu_pct"]<=100 and 0<=b["cpu_media"]<=100
            assert b["rss_mqtt"]>0 and b["rss_media"]>0
            assert b["main_fps"]==10 and b["main_kbps"]==1000
            assert b["sub_fps"]==5 and b["sub_kbps"]==200
            assert b["rtsp_connections"]==2 and b["main_push_fails"]==2
            print("PASS actual MQTT TLS discovery, 19 diagnostic sensors, non-retained JSON, two-window CPU and stream rates")
finally:
    if proc:
        proc.terminate()
        try:proc.communicate(timeout=6)
        except subprocess.TimeoutExpired:proc.kill();proc.communicate()
    worker.terminate();worker.wait(timeout=5)
    media.unlink(missing_ok=True)
