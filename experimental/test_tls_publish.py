"""Local TLS MQTT QoS 1 tests. Uses synthetic credentials and broker."""
import pathlib, socket, ssl, subprocess, sys, tempfile, threading
exe=pathlib.Path(sys.argv[1]).resolve()

def exact(conn,n):
    out=b""
    while len(out)<n:
        v=conn.recv(n-len(out))
        if not v: raise EOFError
        out+=v
    return out

def packet(conn):
    typ=exact(conn,1)[0]; n=0; m=1
    for _ in range(4):
        b=exact(conn,1)[0]; n+=(b&127)*m
        if not b&128: return typ,exact(conn,n)
        m*=128
    raise ValueError("Invalid packet")

def field(s):
    return len(s).to_bytes(2,"big")+s

with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp)
    cert,key=d/"cert.pem",d/"key.pem"
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    pw=d/"pass"; pw.write_bytes(b"fixture-password")
    payload=d/"payload"; payload.write_bytes(b'{"online":true}')
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert,key)
    for case in ("success","auth_rejected","wrong_puback","retained"):
        obs=[]; errors=[]
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0)); sock.listen(1); sock.settimeout(8)
            def server():
                try:
                    raw,_=sock.accept()
                    with raw:
                        raw.settimeout(8)
                        with ctx.wrap_socket(raw,server_side=True) as conn:
                            assert packet(conn)==(0x10,b"\x00\x04MQTT\x04\xc2\x00\x1e"+field(b"test-client")+field(b"fixture-user")+field(b"fixture-password"))
                            obs.append("CONNECT")
                            conn.sendall(b"\x20\x02\x00"+(b"\x04" if case=="auth_rejected" else b"\x00"))
                            if case=="auth_rejected": return
                            assert packet(conn)==(0x33 if case=="retained" else 0x32,field(b"test/status")+b"\x00\x01"+payload.read_bytes())
                            obs.append("PUBLISH")
                            conn.sendall(b"\x40\x02\x00"+(b"\x02" if case=="wrong_puback" else b"\x01"))
                            if case=="wrong_puback": return
                            assert packet(conn)==(0xe0,b""); obs.append("DISCONNECT")
                except Exception as e: errors.append(repr(e))
            t=threading.Thread(target=server); t.start()
            p=subprocess.run([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture-user",str(pw),"test/status",str(payload),"1" if case=="retained" else "0"],capture_output=True,text=True,timeout=25)
            t.join(timeout=10)
            assert not t.is_alive() and not errors,errors
            assert (p.returncode==0)==(case in ("success","retained")),(case,p.returncode,p.stdout,p.stderr)
            expected=["CONNECT"] if case=="auth_rejected" else ["CONNECT","PUBLISH"] if case=="wrong_puback" else ["CONNECT","PUBLISH","DISCONNECT"]
            assert obs==expected,(case,obs)
            print("PASS",case)
