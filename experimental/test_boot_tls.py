"""Boot wrapper tests; no production services started."""
import os,pathlib,subprocess,tempfile,time
script=pathlib.Path(__file__).with_name("boot-tls.sh")
with tempfile.TemporaryDirectory() as t:
    d=pathlib.Path(t); runner=d/"runtime"; log=d/"calls"; lock=d/"lock"
    runner.write_text('#!/bin/sh\nprintf "%s\\n" "$1" >> "$CALL_LOG"\nexit "$RUN_RC"\n')
    runner.chmod(0o700)
    args=["sh",str(script),str(d),str(runner),"service","sync","supervisor",str(lock)]
    env=dict(os.environ,CALL_LOG=str(log),RUN_RC="0")
    assert subprocess.run(args,env=env,capture_output=True).returncode==0
    assert not log.exists() and not lock.exists()
    (d/"lsc_tls_active.conf").write_text("fixture")
    assert subprocess.run(args,env=env,capture_output=True).returncode==0
    assert log.read_text()=="run\n" and not lock.exists()
    assert subprocess.run(args,env=dict(env,RUN_RC="2"),capture_output=True).returncode==2
    assert not lock.exists()
    p=subprocess.Popen(args,env=dict(env,RUN_RC="1"),stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    try:
        for _ in range(50):
            if lock.exists() and log.read_text().count("run")>=3: break
            time.sleep(.02)
        assert lock.exists()
        assert subprocess.run(args,env=env,capture_output=True).returncode==1
        p.terminate();p.communicate(timeout=5)
        assert p.returncode==0 and not lock.exists()
    finally:
        if p.poll() is None: p.kill();p.communicate()
    print("PASS boot opt-in, no plaintext fallback, invalid configuration, single instance and termination")
