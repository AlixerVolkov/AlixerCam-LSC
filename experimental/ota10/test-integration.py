"""Host TLS integration tests: no physical hardware or production credentials."""
import base64,http.client,os,pathlib,socket,ssl,subprocess,sys,time,signal
exe=pathlib.Path(sys.argv[1]).resolve(); d=pathlib.Path(sys.argv[2]).resolve()
d.mkdir(exist_ok=True); (d/"state").mkdir(exist_ok=True)
cert=d/"cert.pem"; key=d/"key.pem"; pw=d/"pw"; profile=d/"ipcd.conf"; calls=d/"calls"; dispatch=d/"dispatch.sh"; html=d/"test.html"
pw.write_bytes(b"fixture")
html.write_text("<html>fixture hardware panel</html>")
dispatch.write_text('#!/bin/sh\nprintf "%s %s\\n" "$1" "$2" >> "'+str(calls)+'"\n');dispatch.chmod(0o700)
subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def port():
    with socket.socket() as s:s.bind(("127.0.0.1",0));return s.getsockname()[1]
p=port();origin=f"https://127.0.0.1:{p}"
srv=subprocess.Popen([str(exe),"--hardware-https","127.0.0.1",str(p),str(cert),str(key),str(html)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
auth="Basic "+base64.b64encode(b"fixture:fixture-password-123").decode()
def req(method,path,body=None,headers=None):
    c=http.client.HTTPSConnection("127.0.0.1",p,context=ssl._create_unverified_context(),timeout=8)
    try:
        c.request(method,path,body=body,headers=headers or {})
        r=c.getresponse();return r.status,r.read()
    finally:c.close()
try:
    for _ in range(50):
        try:
            with socket.create_connection(("127.0.0.1",p),.2):break
        except OSError:time.sleep(.1)
    else:raise AssertionError("HTTPS did not start")
    profile.unlink(missing_ok=True)
    assert req("GET","/")[0]==503
    profile.write_text("http_user=fixture\nhttp_pass=fixture-password-123\n");profile.chmod(0o600)
    assert req("GET","/")[0]==401
    assert req("GET","/",headers={"Authorization":"Basic Zm9vOmJhcg=="})[0]==401
    assert req("GET","/",headers={"Authorization":auth})==(200,html.read_bytes())
    assert req("GET","/api/status",headers={"Authorization":auth})[0]==200
    h={"Authorization":auth,"Origin":origin,"X-Alixer-Action":"hardware","Content-Type":"text/plain"}
    assert req("POST","/api/control",b"vision day",dict(h,Origin="https://other.invalid"))[0]==403
    assert req("POST","/api/control",b"vision day;id",h)[0]==400
    assert req("POST","/api/control",b"white_light/brightness 101",h)[0]==400
    assert req("POST","/api/control",b"ptz left",h)[0]==409
    assert req("POST","/api/control",b"vision day",h)[0]==202
    for _ in range(50):
        if calls.exists():break
        time.sleep(.05)
    assert calls.read_text()=="vision day\n"
    print("PASS HTTPS authentication, origin, exact commands, PTZ gate, dispatch")
finally:
    srv.terminate()
    try:srv.communicate(timeout=10)
    except subprocess.TimeoutExpired:srv.kill();srv.communicate()
calls.unlink(missing_ok=True)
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
def send(c,t,b):
    n=len(b);out=bytearray([t])
    while True:
        q=n%128;n//=128;out.append(q|(128 if n else 0))
        if not n:break
    c.sendall(bytes(out)+b)
ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key)
with socket.socket() as sock:
    sock.bind(("127.0.0.1",0));sock.listen(1);sock.settimeout(10)
    env=dict(os.environ,LSC_CONTROL_ENABLE="1",LSC_LIGHTS_ONLY="0",LSC_TEST_DISPATCH=str(dispatch))
    proc=subprocess.Popen([str(exe),"localhost",str(sock.getsockname()[1]),str(cert),"test-client","fixture",str(pw),"test/status/online","test/cmd/ptz"],env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    try:
        raw,_=sock.accept();raw.settimeout(12)
        with ctx.wrap_socket(raw,server_side=True) as c:
            assert packet(c)[0]==0x10;send(c,0x20,b"\0\0")
            names=[b"ptz",b"home",b"status_led",b"white_light",b"white_light/brightness",b"vision",b"preset"]
            assert packet(c)==(0x82,b"\0\1"+b"".join(field(b"test/cmd/"+n)+b"\1" for n in names))
            send(c,0x90,b"\0\1"+b"\1"*len(names))
            assert packet(c)==(0x31,field(b"test/status/online")+b"ON")
            cases=[(0x33,b"vision",b"ir"),(0x3a,b"vision",b"day"),(0x32,b"vision",b"day;id"),(0x32,b"white_light/brightness",b"101"),(0x32,b"preset",b"go9"),(0x32,b"vision",b"auto"),(0x32,b"white_light/brightness",b"42"),(0x32,b"preset",b"save1")]
            for i,(typ,name,val) in enumerate(cases,2):
                ident=i.to_bytes(2,"big");send(c,typ,field(b"test/cmd/"+name)+ident+val)
                while True:
                    t,b=packet(c)
                    if t==0xc0:send(c,0xd0,b"");continue
                    assert (t,b)==(0x40,ident);break
                time.sleep(.25)
            for _ in range(50):
                if calls.exists() and calls.read_text().count("\n")>=3:break
                time.sleep(.05)
            assert calls.read_text()=="vision auto\nwhite_light/brightness 42\npreset save1\n",calls.read_text()
        print("PASS MQTT TLS subscriptions, retained/DUP rejection, allowlisted commands")
    finally:
        proc.terminate()
        try:proc.communicate(timeout=12)
        except subprocess.TimeoutExpired:proc.kill();proc.communicate()
