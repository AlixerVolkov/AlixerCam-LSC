"""Configuration preflight: fixtures only; no real NTP or MQTT changes."""
import os,pathlib,subprocess,tempfile
script=pathlib.Path(__file__).with_name("config-runtime.sh")
with tempfile.TemporaryDirectory() as t:
    d=pathlib.Path(t)
    def write(name,body):
        p=d/name; p.write_text("#!/bin/sh\n"+body+"\n"); p.chmod(0o700); return p
    sync=write("sync",'[ "$1" = ntp.local ] && [ "$NTP_RC" = 0 ]')
    svc=write("service",'[ "$1" = mqtt.local ] && [ "$2" = 8883 ] && [ "$(cat "$3")" = fixture-ca ] && [ "$(cat "$6")" = "value=with spaces" ] && [ "$9" = --check ] && [ "$MQTT_RC" = 0 ]')
    sup=write("supervisor",'[ "$2" = mqtt.local ] && [ "$10" = test-device ]')
    # POSIX positional 10 needs braces.
    sup.write_text(sup.read_text().replace("$10",chr(36)+"{10}"))
    cfg=d/"lsc_tls_candidate.conf"; active=d/"lsc_tls_active.conf"
    good="host=mqtt.local\nport=8883\nuser=test-user\npassword=value=with spaces\nclient=test-device\nbase=test/lsc\nntp=ntp.local\nenabled=1\ndiscovery=1\nca_pem_begin\nfixture-ca\n"
    cfg.write_text(good);active.write_text("original")
    env=dict(os.environ,NTP_RC="0",MQTT_RC="0")
    def run(mode,**extra):return subprocess.run(["sh",str(script),mode,str(d),str(svc),str(sync),str(sup)],env=dict(env,**extra),capture_output=True,text=True)
    assert run("check").returncode==0
    assert active.read_text()=="original"
    for overrides in ({"NTP_RC":"1"},{"MQTT_RC":"1"}):
        assert run("apply",**overrides).returncode!=0 and active.read_text()=="original"
    cfg.write_text(good.replace("port=8883","port=1883"));assert run("apply").returncode!=0 and active.read_text()=="original"
    cfg.write_text(good+"private") # certificate validation belongs to CGI/TLS; fixture restore
    cfg.write_text(good);assert run("apply").returncode==0
    assert active.read_text()==good and active.stat().st_mode&0o777==0o600
    assert run("run").returncode==0
    print("PASS NTP/auth rejection preserves active config; promotion and startup")
