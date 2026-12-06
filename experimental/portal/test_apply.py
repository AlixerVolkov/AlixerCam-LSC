"""TLS portal end-to-end loopback test; no credentials or certs from real devices."""
import pathlib,sys,ssl,socket,subprocess,tempfile,time,http.client,urllib.parse,json,os
exe=pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp); key=d/"key.pem";cert=d/"cert.pem";html=d/"index.html";html.write_text("<h1>AlixerCam test</h1>")
    token="0123456789abcdef"*2;(d/"lsc_web_token").write_text(token)
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-addext","basicConstraints=critical,CA:TRUE","-out",str(cert),"-keyout",str(key)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    with socket.socket() as sock:sock.bind(("127.0.0.1",0));port=sock.getsockname()[1]
    helper=d/"apply";helper.write_text('#!/bin/sh\n[ -e "$1/allow" ] || exit 1\ncp "$1/lsc_tls_candidate.conf" "$1/lsc_tls_active.conf"\n');helper.chmod(0o700)
    (d/"lsc_tls_active.conf").write_text("original")
    ctx=ssl.create_default_context(cafile=str(cert))
    p=subprocess.Popen([str(exe),"--https","127.0.0.1",str(port),str(cert),str(key),str(html),str(d),str(helper)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    try:
        assert "ready" in p.stdout.readline()
        def req(method,path,body=None,headers=None):
            c=http.client.HTTPSConnection("localhost",port,context=ctx,timeout=10)
            try:
                c.request(method,path,body,headers or {});r=c.getresponse();return r.status,r.read()
            finally:c.close()
        assert req("GET","/")== (200,b"<h1>AlixerCam test</h1>")
        assert req("GET","/../key.pem")[0]==404
        assert req("GET","/api/tls_settings_service")[0]==404
        form=dict(token=token,host="broker.local",port="8883",user="fixture",password="test=with spaces",client="lsc_fixture",base="test/lsc",ntp="ntp.local",enabled="1",discovery="1",ca_pem=cert.read_text())
        headers={"Content-Type":"application/x-www-form-urlencoded"}
        assert req("POST","/api/tls_settings_service",urllib.parse.urlencode(dict(form,token="0"*32)),headers)[0]==403
        assert not (d/"lsc_tls_candidate.conf").exists()
        assert req("POST","/api/tls_settings_service",urllib.parse.urlencode(form),headers)[0]==409
        assert (d/"lsc_tls_active.conf").read_text()=="original"
        (d/"allow").touch()
        status,body=req("POST","/api/tls_settings_service",urllib.parse.urlencode(form),headers)
        assert status==200,(status,body)
        assert "reload requested" in json.loads(body)["message"]
        assert (d/"lsc_tls_active.conf").read_text()==(d/"lsc_tls_candidate.conf").read_text()
        cfg=d/"lsc_tls_candidate.conf";assert "password=test=with spaces\n" in cfg.read_text() and cfg.stat().st_mode&0o777==0o600
        assert req("POST","/api/tls_settings_service",urllib.parse.urlencode(dict(form,ca_pem="invalid")),headers)[0]==400
        assert req("GET","/")[0]==200
        print("PASS HTTPS Apply failure preserves original; success promotes validated candidate")
    finally:
        p.terminate();p.communicate(timeout=10)
