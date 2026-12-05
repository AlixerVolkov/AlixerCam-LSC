"""Loopback persistent MQTT session protocol tests, no physical actuators."""
import pathlib, socket, ssl, subprocess, sys, tempfile, threading, signal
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
def send(c,t,b):
    assert len(b)<128
    c.sendall(bytes((t,len(b)))+b)
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp); key=d/"key.pem"; cert=d/"cert.pem"; pw=d/"pw"
    pw.write_bytes(b"fixture-password")
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert,key)
    for case in ("session","subscribe_denied","bad_topic"):
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0)); sock.listen(1); sock.settimeout(10)
            p=subprocess.Popen([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture-user",str(pw),"test/status","test/cmd"],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            try:
                raw,_=sock.accept()
                with raw:
                    raw.settimeout(12)
                    with ctx.wrap_socket(raw,server_side=True) as c:
                        assert packet(c)==(0x10,b"\x00\x04MQTT\x04\xe6\x00\x0f"+field(b"test-client")+field(b"test/status")+field(b"OFF")+field(b"fixture-user")+field(b"fixture-password"))
                        send(c,0x20,b"\x00\x00")
                        assert packet(c)==(0x82,b"\x00\x01"+field(b"test/cmd")+b"\x01")
                        send(c,0x90,b"\x00\x01"+(b"\x80" if case=="subscribe_denied" else b"\x01"))
                        if case!="subscribe_denied":
                            assert packet(c)==(0x31,field(b"test/status")+b"ON")
                            if case=="bad_topic":
                                send(c,0x32,field(b"other/cmd")+b"\x00\x02ON")
                            else:
                                send(c,0x32,field(b"test/cmd")+b"\x00\x02ON")
                                assert packet(c)==(0x40,b"\x00\x02")
                                send(c,0x33,field(b"test/cmd")+b"\x00\x03ON")
                                assert packet(c)==(0x40,b"\x00\x03")
                                assert packet(c)==(0xc0,b"")
                                send(c,0xd0,b"")
                                p.send_signal(signal.SIGTERM)
                                assert packet(c)==(0x31,field(b"test/status")+b"OFF")
                                assert packet(c)==(0xe0,b"")
                out,err=p.communicate(timeout=15)
                assert (p.returncode==0)==(case=="session"),(case,p.returncode,out,err)
                if case=="session": assert out.count("no actuator action")==2,out
                print("PASS",case)
            finally:
                if p.poll() is None: p.kill(); p.communicate()
