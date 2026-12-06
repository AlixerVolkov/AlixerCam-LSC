"""Verify preflight only authenticates; no subscriptions, will or publishes."""
import pathlib, socket, ssl, subprocess, sys, tempfile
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
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp); key=d/"key.pem"; cert=d/"cert.pem"; pw=d/"pw"
    pw.write_bytes(b"fixture-password")
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert,key)
    for accepted in (True,False):
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0)); sock.listen(1); sock.settimeout(10)
            p=subprocess.Popen([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture-user",str(pw),"test/status","test/cmd","--check"],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            try:
                raw,_=sock.accept()
                with raw:
                    raw.settimeout(10)
                    with ctx.wrap_socket(raw,server_side=True) as c:
                        assert packet(c)==(0x10,b"\x00\x04MQTT\x04\xc2\x00\x0f"+field(b"test-client")+field(b"fixture-user")+field(b"fixture-password"))
                        c.sendall(b"\x20\x02\x00"+(b"\x00" if accepted else b"\x04"))
                        if accepted: assert packet(c)==(0xe0,b"")
                out,err=p.communicate(timeout=10)
                assert (p.returncode==0)==accepted,(out,err)
                print("PASS auth-only preflight",accepted)
            finally:
                if p.poll() is None: p.kill(); p.communicate()
