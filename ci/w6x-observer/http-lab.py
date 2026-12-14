#!/usr/bin/env python3
"""Pinned upstream uhttpd + rpcd session API, private broker, loopback only.
Synthetic credentials, no system ACL, no production session or router."""
import contextlib
import json
import os
import pathlib
import pwd
import socket
import subprocess
import sys
import time
import urllib.request

work = pathlib.Path(sys.argv[1]).resolve()
prefix = work / "prefix"
assert os.geteuid() == 0
gateway = pwd.getpwnam("nobody")
denied = pwd.getpwnam("daemon")
assert gateway.pw_uid and denied.pw_uid and gateway.pw_uid != denied.pw_uid
work.chmod(0o711)
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",
           UBSAN_OPTIONS="halt_on_error=1")
objname = "observer.http.fixture"
zero = "0" * 32
password = "disposable-fixture-password"
password_hash = subprocess.check_output(["openssl","passwd","-6","-salt","observerlab",password],text=True).strip()
(work/"config/rpcd").write_text(
    "config login\n option username 'observer-reader'\n option password '"+password_hash+
    "'\n list read 'observer-read'\n list read 'unauthenticated'\n"
    "config login\n option username 'observer-denied'\n option password '"+password_hash+
    "'\n list read 'unauthenticated'\n")
(work/"config/rpcd").chmod(0o600)
(work/"config").chmod(0o700)
acl = work/"broker-acl"
acl.mkdir(mode=0o700)
(acl/"gateway.json").write_text(json.dumps({"user":gateway.pw_name,"access":{
    "session":{"methods":["access","login"]},objname:{"methods":["get_observer","probe"]}}}))
(acl/"gateway.json").chmod(0o600)
(prefix/"share/rpcd/acl.d/observer.json").write_text(json.dumps(
    {"observer-read":{"description":"fixture read","read":{"ubus":{objname:["get_observer"]}}}}))
sock=work/"http.sock"
def credentials(user):
    return dict(user=user.pw_uid,group=user.pw_gid,extra_groups=[])
@contextlib.contextmanager
def process(name,args,user=None,clean=False):
    with (work/(name+".log")).open("w+") as log:
        proc=subprocess.Popen(list(map(str,args)),env=env,stdout=log,stderr=subprocess.STDOUT,
                              **({} if user is None else credentials(user)))
        try:
            yield proc,log
        finally:
            if proc.poll() is None:
                proc.terminate()
            try:
                rc=proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill(); proc.wait(timeout=5); raise
            log.seek(0); txt=log.read()
            # Fixture logs contain only status/counter/ready lines, not SIDs.
            print(name, "exit",rc,txt,flush=True)
            assert "AddressSanitizer" not in txt and "runtime error:" not in txt
            if clean: assert rc==0, (name,rc)
def ready(proc,log,marker):
    for _ in range(100):
        assert proc.poll() is None
        log.seek(0)
        lines=[x for x in log.read().splitlines() if x.startswith(marker)]
        if lines: return lines[0]
        time.sleep(.05)
    raise AssertionError("readiness timeout: "+marker)
with socket.socket() as s:
    s.bind(("127.0.0.1",0)); port=s.getsockname()[1]
base="http://127.0.0.1:"+str(port)
last_body_size=0
def post(path,raw,bearer=None):
    global last_body_size
    headers={"Content-Type":"application/json"}
    if bearer is not None: headers["Authorization"]="Bearer "+bearer
    r=urllib.request.Request(base+path,data=raw.encode(),headers=headers)
    with urllib.request.urlopen(r,timeout=5) as h:
        body=h.read(32769)
        assert len(body)<=32768
        last_body_size=len(body)
        return json.loads(body)
def legacy(sid,obj,method,args="{}"):
    raw='{"jsonrpc":"2.0","id":1,"method":"call","params":['+','.join(
        json.dumps(x) for x in (sid,obj,method))+','+args+']}'
    return post("/ubus",raw)
def modern(sid,method,args="{}"):
    return post("/ubus/call/"+objname,'{"jsonrpc":"2.0","id":1,"method":'+
                json.dumps(method)+',"params":'+args+'}',sid)
def login(name,passwd=password):
    return legacy(zero,"session","login",json.dumps({"username":name,"password":passwd,"timeout":120}))
def status(response,code):
    r=response.get("result")
    assert isinstance(r,list) and r[0]==code
    if code: assert len(r)==1, "error response contains payload"
    return r[1] if len(r)>1 else None
def access_denied(response):
    assert response.get("error",{}).get("code")==-32002 and "result" not in response
def acl_check(sid,method):
    return status(legacy(sid,"session","access",json.dumps({"object":objname,"function":method})),0)["access"]
def count(log):
    log.seek(0); lines=log.read().splitlines()
    return lines.count("HTTP_GET"),lines.count("HTTP_PROBE")
with process("broker",[prefix/"sbin/ubusd","-A",acl,"-s",sock]) as (broker,_):
    for _ in range(100):
        assert broker.poll() is None
        if sock.is_socket(): break
        time.sleep(.05)
    else: raise AssertionError("broker socket")
    sock.chmod(0o666)
    with process("session",[work/"observer-rpcd-session",sock]) as (rpcd,rlog):
        ready(rpcd,rlog,"SESSION_READY")
        (work/"empty-uhttpd.conf").touch()
        with process("http",[prefix/"bin/uhttpd","-f","-h",work/"docroot","-c",work/"empty-uhttpd.conf",
                            "-p","127.0.0.1:"+str(port),"-u","/ubus","-U",sock],gateway) as (http,hlog):
            for _ in range(100):
                assert http.poll() is None
                try:
                    with socket.create_connection(("127.0.0.1",port),timeout=.2): break
                except OSError: time.sleep(.05)
            else: raise AssertionError("HTTP readiness")
            assert status(login("observer-reader","wrong"),6) is None
            reader=status(login("observer-reader"),0)["ubus_rpc_session"]
            other=status(login("observer-denied"),0)["ubus_rpc_session"]
            assert reader!=other and len(reader)==len(other)==32
            assert acl_check(reader,"get_observer") is True
            assert acl_check(reader,"probe") is False and acl_check(other,"get_observer") is False
            print("PASS http actual rpcd login and exact read-group ACL; wrong password denied",flush=True)
            with process("strict",[work/"observer-http_fixture",sock,"strict"],clean=True) as (server,log):
                ready(server,log,"HTTP_READY ")
                status(legacy(reader,objname,"get_observer"),2)
                assert count(log)==(1,0)
                access_denied(legacy(other,objname,"get_observer"))
                assert count(log)==(1,0)
                print("PASS http stock gateway adds ubus_rpc_session; unchanged wire schema refuses authorized call",flush=True)
            with process("synthetic",[work/"observer-http_fixture",sock,"synthetic"],clean=True) as (server,log):
                obj=ready(server,log,"HTTP_READY ").split()[1]
                for sid in (zero,other,"f"*32):
                    access_denied(legacy(sid,objname,"get_observer"))
                access_denied(legacy(reader,objname,"probe"))
                access_denied(modern(other,"get_observer"))
                assert count(log)==(0,0)
                subprocess.run([str(work/"observer-wire_acl"),"client",str(sock),obj,
                                "get_observer","empty","denied"],env=env,check=True,timeout=8,
                                **credentials(denied))
                assert count(log)==(0,0)
                print("PASS http denied/anonymous/unknown sessions and ungranted method blocked before handler; direct UID denied",flush=True)
                valid=status(legacy(reader,objname,"get_observer"),0)
                assert valid["count"]==2 and valid["instance"]=="18446744073709551615"
                # Modern path uses a JSON-RPC result object, not legacy array.
                v=modern(reader,"get_observer")
                assert v["result"]["count"]==2 and v["result"]==valid
                assert count(log)==(2,0)
                status(legacy(reader,objname,"get_observer",'{"authorized":true}'),2)
                status(legacy(reader,objname,"get_observer",'{"limit":"1"}'),2)
                before=count(log)
                forged=legacy(reader,objname,"get_observer",json.dumps({"ubus_rpc_session":other}))
                assert forged.get("error",{}).get("code")==-32602 and count(log)==before
                print("PASS http authenticated read and actual gateway refuses supplied session; other malformed fields rejected",flush=True)
                # Deliberate negative proof of strict raw JSON semantics.
                # Same handler succeeds because json-c collapsed duplicates.
                a=status(legacy(reader,objname,"get_observer",'{"limit":1,"limit":2}'),0)
                b=status(legacy(reader,objname,"get_observer",'{"limit":2}'),0)
                assert a==b and a["count"]==2
                c=status(legacy(reader,objname,"get_observer",'{"limit":2,"l\\u0069mit":1}'),0)
                assert c["count"]==1
                print("PASS http negative control: duplicate JSON and escaped-equivalent key collapse before strict blob parser (BLOCKER)",flush=True)
                # JSON-C retains the decoded NUL in the string, but pinned
                # blobmsg_add_json_element passes a C string to strlen().
                normal='{"instance":"18446744073709551615","generation":"1","offset":1}'
                nulled='{"instance":"18446744073709551615\\u0000suffix","generation":"1","offset":1}'
                plain=status(legacy(reader,objname,"get_observer",normal),0)
                truncated=status(legacy(reader,objname,"get_observer",nulled),0)
                assert plain==truncated and plain["count"]==1 and plain["rows"][0]["row_id"]==2
                print("PASS http negative control: decoded NUL in token truncated before strict blob parser (BLOCKER)",flush=True)
                # Root admin destroys the disposable session through private broker.
                subprocess.run([str(prefix/"bin/ubus"),"-s",str(sock),"call","session","destroy",
                                json.dumps({"ubus_rpc_session":reader})],env=env,check=True,
                               stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=5)
                before=count(log)
                access_denied(legacy(reader,objname,"get_observer"))
                assert count(log)==before
                print("PASS http revoked session cannot reach handler",flush=True)
            reader=status(login("observer-reader"),0)["ubus_rpc_session"]
            with process("unavailable",[work/"observer-http_fixture",sock,"unavailable"],clean=True) as (server,log):
                ready(server,log,"HTTP_READY ")
                status(legacy(reader,objname,"get_observer"),5)
                access_denied(legacy(other,objname,"get_observer"))
                assert count(log)==(1,0)
                print("PASS http authorized unavailable has status only; denied session never reaches handler",flush=True)
            with process("full",[work/"observer-http_fixture",sock,"full"],clean=True) as (server,log):
                ready(server,log,"HTTP_READY ")
                page=status(legacy(reader,objname,"get_observer",'{"limit":32}'),0)
                legacy_size=last_body_size
                modern_page=modern(reader,"get_observer",'{"limit":32}')["result"]
                modern_size=last_body_size
                assert modern_page==page and page["count"]==page["total"]==32
                assert page["instance"]=="18446744073709551615"
                assert page["generation"]=="18446744073709551614"
                assert page["published_ms"]=="18446744073709545615"
                for i,row in enumerate(page["rows"]):
                    assert row["row_id"]==i+1 and row["evaluation_ms"]=="18446744073709545615"
                    assert row["validity_ms"]=="18446744073709551615"
                    assert row["sustained_ms"]=="18446744073709544615"
                    assert row["status"]=="would_consider" and row["pairs"]==3
                assert not page["more"] and page["next_offset"]==0 and count(log)==(2,0)
                print("PASS http 32-row synthetic extreme uint64 full JSON envelopes: legacy bytes="+
                      str(legacy_size)+" modern bytes="+str(modern_size),flush=True)
