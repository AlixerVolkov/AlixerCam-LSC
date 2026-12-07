import os,socket,ssl,subprocess,tempfile,pathlib
exe=str(pathlib.Path("hardware-host").resolve())
def exact(c,n):
 b=b""
 while len(b)<n:
  q=c.recv(n-len(b))
  if not q:raise EOFError()
  b+=q
 return b
def packet(c):
 t=exact(c,1)[0];n=0;m=1
 while True:
  v=exact(c,1)[0];n+=(v&127)*m
  if not v&128:break
  m*=128
 return t,exact(c,n)
def send(c,t,b):
 n=len(b);h=bytearray([t])
 while True:
  x=n%128;n//=128;h.append(x|(128 if n else 0))
  if not n:break
 c.sendall(h+b)
def test(transport,auth,cert,key,pw):
 with socket.socket() as l:
  l.bind(("127.0.0.1",0));l.listen(1);l.settimeout(4)
  pw.write_text("testpassword" if auth else "")
  p=subprocess.Popen([exe,"localhost",str(l.getsockname()[1]),str(cert),"fixture","fixture" if auth else "",str(pw),"fixture/status/online","fixture/cmd/ptz","--check"],env=dict(os.environ,LSC_MQTT_TRANSPORT=transport),stdout=subprocess.PIPE,stderr=subprocess.PIPE)
  try:
   c,_=l.accept();c.settimeout(4)
   if transport=="tls":
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key);c=ctx.wrap_socket(c,server_side=True)
   with c:
    t,b=packet(c);assert t==16 and b[7]==(0xc2 if auth else 2),(t,b[7])
    send(c,32,b"\0\0");assert packet(c)==(224,b"")
   o,e=p.communicate(timeout=5);assert p.returncode==0,(o,e)
  finally:
   if p.poll() is None:p.kill();p.wait()
  print("PASS",transport,"authenticated" if auth else "anonymous")
with tempfile.TemporaryDirectory() as d:
 d=pathlib.Path(d);cert=d/"cert.pem";key=d/"key.pem";pw=d/"pw"
 subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-keyout",str(key),"-out",str(cert)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,check=True)
 for t in ("tcp","tls"):
  for a in (True,False):test(t,a,cert,key,pw)
 assert subprocess.run([exe,"--check-ca",str(cert)]).returncode==0
 assert subprocess.run([exe,"--check-ca",str(key)]).returncode!=0
 print("PASS CA cert accepted and private key rejected")
