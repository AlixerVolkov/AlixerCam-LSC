"""CGI regression tests: no production configuration or credentials."""
import os,pathlib,subprocess,tempfile,urllib.parse,sys
exe=pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as t:
    d=pathlib.Path(t); token="ab"*16
    (d/"lsc_web_token").write_text(token+"\n")
    key=d/"root.key"; cert=d/"root.pem"; leafkey=d/"leaf.key"; leaf=d/"leaf.pem"
    def issue(key,cert,ca):
        subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=fixture","-addext","basicConstraints=critical,CA:"+("TRUE" if ca else "FALSE"),"-addext","keyUsage=critical,"+("keyCertSign,cRLSign" if ca else "digitalSignature"),"-keyout",str(key),"-out",str(cert)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    issue(key,cert,True); issue(leafkey,leaf,False)
    pem=cert.read_text()
    base=dict(ca_pem=pem,token=token,host="broker.local",port="8883",user="fixture",password="test=pass & value",client="test-lsc",base="test/lsc",ntp="ntp.local",enabled="1",discovery="1")
    def call(fields=None,body=None,**overrides):
        if body is None: body=urllib.parse.urlencode(fields).encode()
        env=dict(os.environ,REQUEST_METHOD="POST",HTTPS="on",CONTENT_TYPE="application/x-www-form-urlencoded",CONTENT_LENGTH=str(len(body)))
        env.update(overrides)
        p=subprocess.run([str(exe),str(d)],input=body,capture_output=True,env=env,check=True)
        return p.stdout.decode()
    assert "200 OK" in call(base)
    dest=d/"lsc_tls_candidate.conf"; original=dest.read_bytes()
    assert b"password=test=pass & value\n" in original and token.encode() not in original
    assert original.endswith(b"ca_pem_begin\n"+pem.encode()+b"\n")
    assert dest.stat().st_mode & 0o777==0o600
    for changes in (dict(token="wrong"),dict(port="1883"),dict(host="bad\nhost"),dict(base="a/#"),dict(password=""),dict(ntp="-bad"),dict(ca_pem="not PEM"),dict(ca_pem=leaf.read_text()),dict(ca_pem=key.read_text()),dict(ca_pem=pem+key.read_text()),dict(ca_pem=pem*5),dict(ca_pem="A"*12289)):
        response=call(dict(base,**changes)); assert "200 OK" not in response and dest.read_bytes()==original
    assert "403 Forbidden" in call(base,HTTPS="off")
    assert "405 Method" in call(base,REQUEST_METHOD="GET")
    assert "400 Bad" in call(body=urllib.parse.urlencode(base).encode()+b"&host=duplicate")
    assert "400 Bad" in call(body=urllib.parse.urlencode(base).encode()+b"&extra=%00")
    assert dest.read_bytes()==original
    assert "200 OK" in call(dict(base,host="new.local",ca_pem=pem.replace("\n","\r\n")))
    assert b"host=new.local\n" in dest.read_bytes()
    print("PASS HTTPS, authentication, validation, atomic candidate, private permissions, CA PEM import and rejection")
