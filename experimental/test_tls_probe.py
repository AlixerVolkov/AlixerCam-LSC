"""Loopback-only TLS/MQTT integration test using ephemeral certificates."""
import pathlib
import socket
import ssl
import subprocess
import sys
import tempfile
import threading

exe = pathlib.Path(sys.argv[1]).resolve()

def issue(directory, name, san):
    key, cert = directory / (name + ".key"), directory / (name + ".pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-days", "1", "-subj", "/CN=" + san,
                    "-addext", "subjectAltName=DNS:" + san,
                    "-keyout", str(key), "-out", str(cert)],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return key, cert

def run_case(key, cert, ca, ok):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(cert, key)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(8)
        port = listener.getsockname()[1]
        observed = []
        def server():
            try:
                raw, _ = listener.accept()
                with raw:
                    raw.settimeout(8)
                    with ctx.wrap_socket(raw, server_side=True) as conn:
                        header = conn.recv(2)
                        if header == b"\x10\x15":
                            data = b""
                            while len(data) < 21:
                                chunk = conn.recv(21 - len(data))
                                if not chunk: break
                                data += chunk
                            if data == b"\x00\x04MQTT\x04\x02\x00\x1e\x00\x09lsc-probe":
                                observed.append("CONNECT")
                                conn.sendall(b"\x20\x02\x00\x00")
                                if conn.recv(2) == b"\xe0\x00":
                                    observed.append("DISCONNECT")
            except (OSError, ssl.SSLError):
                pass
        t = threading.Thread(target=server)
        t.start()
        p = subprocess.run([str(exe), "localhost", str(port), str(ca)],
                           capture_output=True, text=True, timeout=25)
        t.join(timeout=10)
        assert not t.is_alive(), "server did not stop"
        assert (p.returncode == 0) == ok, (p.returncode, p.stdout, p.stderr)
        assert observed == (["CONNECT", "DISCONNECT"] if ok else []), observed
        print("PASS", "trusted host" if ok else "rejected certificate")
with tempfile.TemporaryDirectory() as tmp:
    d = pathlib.Path(tmp)
    key, cert = issue(d, "good", "localhost")
    other_key, other_cert = issue(d, "wrong", "wrong.invalid")
    run_case(key, cert, cert, True)
    run_case(key, cert, other_cert, False)
    run_case(other_key, other_cert, other_cert, False)
