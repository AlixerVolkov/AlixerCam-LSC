"""Test NTP bootstrap with mocked tools; does not change host clock."""
import os,pathlib,subprocess,tempfile
script=pathlib.Path(__file__).with_name("sync-clock.sh")
with tempfile.TemporaryDirectory() as t:
    d=pathlib.Path(t)
    def write(name,body):
        p=d/name; p.write_text("#!/bin/sh\n"+body+"\n"); p.chmod(0o700)
    write("timeout",'[ "$1" = 30 ] || exit 90; shift; exec "$@"')
    write("ntpd",'[ "$*" = "-n -q -p ntp.local" ] || exit 91; exit "$NTP_RC"')
    write("date",'echo "$CLOCK_EPOCH"')
    env=dict(os.environ,PATH=str(d)+":"+os.environ["PATH"],NTP_RC="0",CLOCK_EPOCH="1796500000")
    for args,overrides,expected in [
        (["ntp.local"],{},0),
        (["ntp.local"],{"NTP_RC":"1"},1),
        (["ntp.local"],{"CLOCK_EPOCH":"946684800"},1),
        (["-bad"],{},2),
        (["bad peer"],{},2),
    ]:
        p=subprocess.run(["sh",str(script),*args],env=dict(env,**overrides),capture_output=True,text=True)
        assert p.returncode==expected,(args,p.returncode,p.stderr)
    print("PASS NTP bootstrap: success, failure, stale clock, invalid peer")
