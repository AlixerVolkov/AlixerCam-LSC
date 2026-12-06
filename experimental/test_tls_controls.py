"""Exact topic routing, opt-in and command rejection using a simulated adapter."""
import pathlib,socket,ssl,subprocess,sys,tempfile,os,time,signal
exe=pathlib.Path(sys.argv[1]).resolve()
def exact(c,n):
    b=b""
    while len(b)<n:
        x=c.recv(n-len(b))
        if not x:raise EOFError
        b+=x
    return b
def packet(c):
    t=exact(c,1)[0];n=0;m=1
    for _ in range(4):
        b=exact(c,1)[0];n+=(b&127)*m
        if not b&128:return t,exact(c,n)
        m*=128
    raise ValueError
def field(s):return len(s).to_bytes(2,"big")+s
def send(c,t,b):c.sendall(bytes((t,len(b)))+b)
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp);key=d/"key";cert=d/"cert";pw=d/"pw";log=d/"calls";adapter=d/"adapter"
    pw.write_bytes(b"fixture")
    adapter.write_text('#!/bin/sh\nprintf "%s %s\\n" "$1" "$2" >> "$CALL_LOG"\n')
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0));sock.listen(1);sock.settimeout(10)
        p=subprocess.Popen([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture",str(pw),"test/status/online","test/cmd/ptz"],env=dict(os.environ,LSC_CONTROL_ENABLE="1",LSC_TEST_DISPATCH=str(adapter),CALL_LOG=str(log)),stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            raw,_=sock.accept()
            with raw:
                raw.settimeout(12)
                with ctx.wrap_socket(raw,server_side=True) as c:
                    assert packet(c)[0]==0x10;send(c,0x20,b"\0\0")
                    names=[b"ptz",b"home",b"status_led",b"white_light",b"white_light/brightness"]
                    assert packet(c)==(0x82,b"\0\1"+b"".join(field(b"test/cmd/"+n)+b"\1" for n in names))
                    send(c,0x90,b"\0\1"+b"\1"*5)
                    assert packet(c)==(0x31,field(b"test/status/online")+b"ON")
                    cases=[(0x32,b"ptz",b"left"),(0x33,b"ptz",b"right"),(0x3a,b"ptz",b"up"),(0x32,b"white_light/brightness",b"101"),(0x32,b"ptz",b"left; reboot"),(0x32,b"status_led",b"ON")]
                    for i,(typ,name,value) in enumerate(cases,2):
                        ident=i.to_bytes(2,"big");send(c,typ,field(b"test/cmd/"+name)+ident+value);assert packet(c)==(0x40,ident)
                        time.sleep(.15)
                    assert log.read_text().splitlines()==["ptz left","status_led ON"]
                    p.send_signal(signal.SIGTERM)
                    assert packet(c)==(0x31,field(b"test/status/online")+b"OFF")
                    assert packet(c)==(0xe0,b"")
            out,err=p.communicate(timeout=10);assert p.returncode==0,(out,err)
            print("PASS exact control topics, retained/DUP rejection, invalid payloads, simulated dispatch")
        finally:
            if p.poll() is None:p.kill();p.communicate()
