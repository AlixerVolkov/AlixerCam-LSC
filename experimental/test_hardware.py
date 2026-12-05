import os,pathlib,subprocess,tempfile
base=pathlib.Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as t:
    d=pathlib.Path(t); log=d/"calls"
    for name in ("ptz_move","hardware_control.sh"):
        p=d/name; p.write_text('#!/bin/sh\nprintf "%s\\n" "$*" >> "$CALL_LOG"\n'); p.chmod(0o700)
    env=dict(os.environ,LSC_TEST_SCRIPT_ROOT=str(d),CALL_LOG=str(log),LSC_CONTROL_ENABLE="1")
    for args,expected in [
        (["ptz","left"],0),(["ptz","stop"],0),(["home","1"],0),
        (["status_led","ON"],0),(["white_light","OFF"],0),
        (["white_light/brightness","100"],0),(["white_light/brightness","101"],2),
        (["white_light/brightness","-1"],2),(["ptz","left; reboot"],2),
        (["siren","ON"],2),(["home","0"],2)]:
        p=subprocess.run(["sh",str(base/"hardware-dispatch.sh"),*args],env=env)
        assert p.returncode==expected,(args,p.returncode)
    assert log.read_text().splitlines()==["-m left -s 0.10","-m stop","-h","status_led on","white_light off","white_light brightness 100"]
    p=subprocess.run(["sh",str(base/"hardware-dispatch.sh"),"ptz","right"],env=dict(env,LSC_CONTROL_ENABLE="0"))
    assert p.returncode==3
    root=d/"sys"; led=root/"class/leds/state_led"; pwm=root/"class/pwm/pwmchip0/pwm0"
    led.mkdir(parents=True); pwm.mkdir(parents=True)
    (led/"brightness").write_text("1")
    for k,v in {"enable":"1","period":"1000000","duty_cycle":"990000"}.items(): (pwm/k).write_text(v)
    before={p:p.read_bytes() for p in root.rglob("*") if p.is_file()}
    env=dict(env,LSC_TEST_SYSFS_ROOT=str(root))
    for arg,expected in [("status_led","ON"),("white_light","ON 100")]:
        p=subprocess.run(["sh",str(base/"hardware-read.sh"),arg],env=env,capture_output=True,text=True)
        assert p.returncode==0 and p.stdout.strip()==expected
    assert all(p.read_bytes()==v for p,v in before.items())
    (pwm/"period").write_text("2000000")
    assert subprocess.run(["sh",str(base/"hardware-read.sh"),"white_light"],env=env).returncode==1
    print("PASS command allowlist, opt-in, brightness bounds and read-only sysfs")
