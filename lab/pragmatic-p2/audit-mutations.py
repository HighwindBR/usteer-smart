# SPDX-License-Identifier: GPL-2.0-only
"""Bounded, isolated mutation replay; a crash or timeout is not a valid kill."""
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

if not __debug__:
    raise RuntimeError("mutation verification requires assertions enabled")

def exact_kill(returncode, stdout, marker):
    # Node prints the thrown exception on its own unindented line. A previous
    # PASS, source snippet, other assertion, syntax error or timeout is not it.
    errors=[(m.group(1),m.group(2)) for line in stdout.splitlines()
            if (m:=re.fullmatch(r"([A-Za-z]*Error(?: \[[A-Z0-9_]+\])?): (.*)",line))]
    return (returncode==1 and len(errors)==1
            and errors[0] in [("AssertionError [ERR_ASSERTION]",marker),("Error",marker)]
            and "Z PASS "+marker not in stdout.splitlines())

root=Path(__file__).resolve().parent.parent
records=[x for x in Path(sys.argv[1]).read_text().splitlines() if x.startswith(("P2 RESULT {","P22 ROW {","P22 SUMMARY {","P23 FORECAST {","P23 POLICY {","P23 VETO CONTROL {"))]
with tempfile.TemporaryDirectory(prefix="observer-mutations-") as tmp:
    w=Path(tmp)
    for name in ("pragmatic-p2","pragmatic-rf"):
        shutil.copytree(root/name,w/name)
    p=w/"pragmatic-p2"
    data=w/"data"
    def write_rows(rows):
        data.write_text("\n".join(rows)+"\n")
    write_rows(records)
    def run(test,marker=None):
        cmd=["node",str(w/test)]
        if test.endswith("observer-evidence.test.mjs"):
            cmd.append(str(data))
        result=subprocess.run(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=30)
        if marker is None:
            assert result.returncode==0, result.stdout[-4000:]
        else:
            assert exact_kill(result.returncode,result.stdout,marker), result.stdout[-4000:]
    evidence="pragmatic-p2/observer-evidence.test.mjs"
    tests=[evidence,"pragmatic-p2/sensitivity.test.mjs","pragmatic-p2/trend.test.mjs","pragmatic-rf/audit-identity.test.mjs","pragmatic-p2/observer-output.test.mjs"]
    for t in tests:
        run(t)
    print("Z PASS P25 mutation positive controls")
    def row_mut(tag,prefix,change,marker="P25 exact historical experiment record stream"):
        rows=records.copy()
        i=next(i for i,x in enumerate(rows) if x.startswith(prefix+" {"))
        obj=json.loads(rows[i][len(prefix)+1:])
        change(obj)
        rows[i]=prefix+" "+json.dumps(obj,separators=(",",":"))
        write_rows(rows)
        run(evidence,marker)
        write_rows(records)
        print("Z PASS P25 mutation "+tag+" killed")
    row_mut("M1","P2 RESULT",lambda x:x["metrics"].update(accepted=900))
    row_mut("M2","P22 SUMMARY",lambda x:x["front"][0].update(id="not-a-point"))
    row_mut("M3","P22 ROW",lambda x:x["metrics"].update(regretUtilitySeconds=99999))
    row_mut("M4","P23 FORECAST",lambda x:x.update(scenario="missing-family"))
    row_mut("M5","P23 FORECAST",lambda x:x["trend"].update(scored=999),"P2.3 exact forecast totals")
    # Actual X15: forecast check passes, unrelated policy assertion fails.
    rows=records.copy()
    i=next(i for i,x in enumerate(rows) if x.startswith("P23 POLICY {"))
    obj=json.loads(rows[i][len("P23 POLICY "):])
    obj["metrics"]["accepted"]=777
    rows[i]="P23 POLICY "+json.dumps(obj,separators=(",",":"))
    write_rows(rows)
    result=subprocess.run(["node",str(w/evidence),str(data)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=30)
    expected="P2.3 exact forecast totals"
    assert "Z PASS "+expected in result.stdout.splitlines()
    assert exact_kill(result.returncode,result.stdout,"P2.3 exact policy totals and supplemental control")
    assert not exact_kill(result.returncode,result.stdout,expected)
    write_rows(records)
    # Real processes for negative controls, including an exact-looking PASS.
    for js in ["let =", "console.log('Z PASS '+process.argv[1]); throw Error('unrelated')",
               "throw new TypeError(process.argv[1])", "console.log(process.argv[1])"]:
        z=subprocess.run(["node","-e",js,expected],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=10)
        assert not exact_kill(z.returncode,z.stdout,expected),z.stdout
    for js in ["throw Error(process.argv[1])", "require('node:assert/strict').ok(false,process.argv[1])"]:
        z=subprocess.run(["node","-e",js,expected],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=10)
        assert exact_kill(z.returncode,z.stdout,expected),z.stdout
    assert not exact_kill(-9,"Error: "+expected,expected)
    print("Z PASS P2511 mutation attribution exact X15 and process controls")
    manifest=p/"observer-evidence.json"
    original=manifest.read_bytes()
    for tag,change in [("M6a",lambda x:x["source"].update(commit="0"*40)),("M6b",lambda x:x.pop("authority")),("M6c",lambda x:x.update(contract="other"))]:
        doc=json.loads(original)
        change(doc)
        manifest.write_text(json.dumps(doc))
        run(evidence,"P25 immutable original evidence manifest")
        manifest.write_bytes(original)
        print("Z PASS P25 mutation "+tag+" killed")
    def mutate(tag,path,old,new,test,marker):
        f=w/path
        original=f.read_text()
        assert original.count(old)==1, tag
        f.write_text(original.replace(old,new))
        run(test,marker)
        f.write_text(original)
        print("Z PASS P25 mutation "+tag+" killed")
    mutate("M7","pragmatic-p2/sensitivity.mjs","return {c,d,min,ids:","return {c,d,min:rows.length===83?-1:min,ids:",tests[1],"all nine cost surfaces report exact minima")
    mutate("M8","pragmatic-p2/trend-study.mjs",'name:family+"_"+seed,family,initialBand','name:family+"_"+seed,family:family==="linear"?"renamed":family,initialBand',tests[2],"P25 exact forecast scenario and family membership")
    # Original M9 now equivalent at projection boundary: report normalizes again.
    # Mutate effective metadata normalization, preserving test of mixed-case semantics.
    f=p/"observer-output.mjs"
    original=f.read_text()
    assert original.count("input.clientId.toLowerCase()")==1
    f.write_text(original.replace("input.clientId.toLowerCase()","input.clientId"))
    run(tests[3])
    run(tests[4])
    f.write_text(original)
    print("Z PASS P25 original M9 equivalent under tested normalization paths")
    mutate("M9-effective","pragmatic-rf/report.mjs","key.toLowerCase()===id","key===id",tests[3],"P25 metadata case normalized with letter-bearing identity")
    mutate("M10","pragmatic-p2/observer-output.mjs","link:p.link,metadata:p.metadata","link:p.link,metadata:{...p.metadata,channels:[]}",tests[4],"metadata separate and zero legacy load not utilization")
    # X11-X13 and additional single-row loss / repeated-index controls.
    mutate("X11-empty-rows","pragmatic-p2/trend-study.mjs","return {forecasts,policies};","return {forecasts,policies:policies.map(x=>({...x,rows:[]}))};",tests[2],"P2511 policy details exact ordered ticks")
    mutate("X11-lost-row","pragmatic-p2/trend-study.mjs","return {forecasts,policies};","return {forecasts,policies:policies.map(x=>({...x,rows:x.rows.slice(1)}))};",tests[2],"P2511 policy details exact ordered ticks")
    mutate("X11-duplicate-tick","pragmatic-p2/trend-study.mjs","return {forecasts,policies};","return {forecasts,policies:policies.map(x=>({...x,rows:[x.rows[0],...x.rows.slice(0,-1)]}))};",tests[2],"P2511 policy details exact ordered ticks")
    mutate("X12-empty-records","pragmatic-p2/trend-study.mjs","records.push({tick,...p});","if(false)records.push({tick,...p});",tests[2],"P2511 forecast details exact ordered ticks")
    mutate("X12-lost-record","pragmatic-p2/trend-study.mjs","records.push({tick,...p});","if(tick!==2)records.push({tick,...p});",tests[2],"P2511 forecast details exact ordered ticks")
    mutate("X12-duplicate-tick","pragmatic-p2/trend-study.mjs","records.push({tick,...p});","records.push({tick:tick===2?1:tick,...p});",tests[2],"P2511 forecast details exact ordered ticks")
    mutate("X13-duplicate-channel","pragmatic-p2/observer-output.mjs","link:p.link,metadata:p.metadata","link:p.link,metadata:{...p.metadata,channels:p.metadata.channels.map(()=>p.metadata.channels[0])}",tests[4],"P2511 historical exact channel multiset")
    for t in tests:
        run(t)
    print("Z PASS P25 mutation restoration positive controls")
