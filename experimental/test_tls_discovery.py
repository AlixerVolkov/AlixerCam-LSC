"""Verify read-only HA discovery and uptime on the same MQTT TLS session."""
import json, pathlib, socket, ssl, subprocess, sys, tempfile, signal
exe=pathlib.Path(sys.argv[1]).resolve()
def exact(c,n):
    b=b""
    while len(b)<n:
        x=c.recv(n-len(b))
        if not x: raise EOFError
        b+=x
    return b
def packet(c):
    t=exact(c,1)[0]; n=0; m=1
    for _ in range(4):
        b=exact(c,1)[0]; n+=(b&127)*m
        if not b&128: return t,exact(c,n)
        m*=128
    raise ValueError("invalid length")
def field(s): return len(s).to_bytes(2,"big")+s
def pub(c):
    t,b=packet(c); assert t==0x31
    n=int.from_bytes(b[:2],"big")
    return b[2:2+n].decode(),b[2+n:]
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp); key=d/"key.pem"; cert=d/"cert.pem"; pw=d/"pw"
    pw.write_bytes(b"fixture-password")
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert,key)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0)); sock.listen(1); sock.settimeout(10)
        args=[str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture-user",str(pw),"test/status/online","test/cmd","lsc_fixture"]
        bad=subprocess.run(args[:-1]+['bad"id'],capture_output=True,timeout=5)
        assert bad.returncode==2
        p=subprocess.Popen(args,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            raw,_=sock.accept()
            with raw:
                raw.settimeout(12)
                with ctx.wrap_socket(raw,server_side=True) as c:
                    assert packet(c)[0]==0x10
                    c.sendall(b"\x20\x02\x00\x00")
                    assert packet(c)==(0x82,b"\x00\x01"+field(b"test/cmd")+b"\x01")
                    c.sendall(b"\x90\x03\x00\x01\x01")
                    assert pub(c)==("test/status/online",b"ON")
                    topic,payload=pub(c)
                    assert topic=="homeassistant/sensor/lsc_fixture/uptime/config"
                    cfg=json.loads(payload)
                    assert cfg["unique_id"]=="lsc_fixture_uptime" and cfg["state_topic"]=="test/status/uptime"
                    assert cfg["availability_topic"]=="test/status/online" and cfg["device"]["identifiers"]==["lsc_fixture"]
                    topic,payload=pub(c)
                    assert topic=="test/status/uptime" and int(payload)>=0
                    topic,payload=pub(c)
                    assert topic=="homeassistant/sensor/lsc_fixture/memory_available/config"
                    cfg=json.loads(payload)
                    assert cfg["state_topic"]=="test/status/memory_available" and cfg["unit_of_measurement"]=="kB"
                    topic,payload=pub(c)
                    assert topic=="test/status/memory_available" and int(payload)>0
                    p.send_signal(signal.SIGTERM)
                    assert pub(c)==("test/status/online",b"OFF")
                    assert packet(c)==(0xe0,b"")
            out,err=p.communicate(timeout=10)
            assert p.returncode==0,(out,err)
            print("PASS HA discovery, uptime, availability in one TLS session")
        finally:
            if p.poll() is None: p.kill(); p.communicate()
