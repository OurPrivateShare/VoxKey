"""Ensure WinHTTP rejects an untrusted test server; never edits a system trust store."""
import argparse, pathlib, socket, ssl, subprocess, tempfile, threading, shutil

def main():
 p=argparse.ArgumentParser();p.add_argument("test_executable",type=pathlib.Path);p.add_argument("--openssl",default="openssl")
 a=p.parse_args();exe=a.test_executable.resolve(strict=True)
 base=pathlib.Path(__file__).resolve().parents[3]/".build-tools"
 with tempfile.TemporaryDirectory(dir=base,prefix="untrusted-cert-") as d:
  d=pathlib.Path(d);key=d/"ephemeral.key";cert=d/"self-signed.pem"
  subprocess.run([a.openssl,"req","-x509","-nodes","-newkey","rsa:2048","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=localhost","-addext","subjectAltName=IP:127.0.0.1"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
  ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key)
  with socket.socket() as server:
   server.bind(("127.0.0.1",0));server.listen(1);server.settimeout(20)
   def serve():
    try:
     conn,_=server.accept()
     with conn:
      with ctx.wrap_socket(conn,server_side=True) as tls:
       tls.recv(1024);tls.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n")
    except (OSError,ssl.SSLError):
     pass
   th=threading.Thread(target=serve,daemon=True);th.start()
   subprocess.run([str(exe),"--reject-local-certificate",str(server.getsockname()[1])],check=True,timeout=27)
   th.join(2)
if __name__=="__main__":main()
