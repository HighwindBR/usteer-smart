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
    # Require agreement between the original diagnostic and the exception
    # object. A matching header alone cannot identify a multiline message.
    import json
    prefix="P2517_EXCEPTION "
    reports=[line[len(prefix):] for line in stdout.splitlines() if line.startswith(prefix)]
    if len(reports)!=1:
        return False
    try:
        report=json.loads(reports[0])
    except ValueError:
        return False
    errors=[(m.group(1),m.group(2)) for line in stdout.splitlines()
            if (m:=re.fullmatch(r"([A-Za-z]*Error(?: \[[A-Z0-9_]+\])?): (.*)",line))]
    return (returncode==1 and len(errors)==1
            and report==list(errors[0]) and errors[0] in [("AssertionError [ERR_ASSERTION]",marker),("Error",marker)]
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
        cmd=["node","--require",str(w/"pragmatic-p2"/"mutation-report.cjs"),str(w/test)]
        if test.endswith("observer-evidence.test.mjs"):
            cmd.append(str(data))
        result=subprocess.run(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=30)
        if marker is None:
            assert result.returncode==0, result.stdout[-4000:]
        else:
            assert exact_kill(result.returncode,result.stdout,marker), result.stdout[-4000:]
    evidence="pragmatic-p2/observer-evidence.test.mjs"
    tests=[evidence,"pragmatic-p2/sensitivity.test.mjs","pragmatic-p2/trend.test.mjs","pragmatic-rf/audit-identity.test.mjs","pragmatic-p2/observer-output.test.mjs","pragmatic-p2/observer-output-v3.test.mjs"]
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
    node=["node","--require",str(p/"mutation-report.cjs")]
    result=subprocess.run(node+[str(w/evidence),str(data)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=30)
    expected="P2.3 exact forecast totals"
    assert "Z PASS "+expected in result.stdout.splitlines()
    assert exact_kill(result.returncode,result.stdout,"P2.3 exact policy totals and supplemental control")
    assert not exact_kill(result.returncode,result.stdout,expected)
    write_rows(records)
    # Real processes for negative controls, including an exact-looking PASS.
    for js in ["let =", "console.log('Z PASS '+process.argv[1]); throw Error('unrelated')",
               "throw new TypeError(process.argv[1])", "console.log(process.argv[1])"]:
        z=subprocess.run(node+["-e",js,expected],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=10)
        assert not exact_kill(z.returncode,z.stdout,expected),z.stdout
    for js in ["throw Error(process.argv[1])", "require('node:assert/strict').ok(false,process.argv[1])"]:
        z=subprocess.run(node+["-e",js,expected],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=10)
        assert exact_kill(z.returncode,z.stdout,expected),z.stdout
    for js in [r"throw Error(process.argv[1]+'\nadditional detail')",
               r"throw Error(process.argv[1]+'\n    at example.js:1:1')",
               r"throw Error(process.argv[1]+'\r')",
               r"require('node:assert/strict').ok(false,process.argv[1]+'\nmore')",
               r"require('node:assert/strict').equal(1,2,process.argv[1]+'\nmore')"]:
        z=subprocess.run(node+["-e",js,expected],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=10)
        assert z.returncode==1 and "P2517_EXCEPTION " in z.stdout and not exact_kill(z.returncode,z.stdout,expected),z.stdout
    print("Z PASS P2517 reject exception continuations including stack-shaped text")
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
    study="pragmatic-p2/trend-study.mjs"
    ret="return {forecasts,policies};"
    for tag,edit,marker in [
        ("Y6-censored","forecasts[0].records[47].baseline={};","P2517 typed forecast details before censoring"),
        ("Y7-untyped","delete policies[0].rows[4].decision.authority;","P2517 explicit passive decision flags"),
        ("Y9-typed","forecasts[0].records[1].baseline.current=String(forecasts[0].records[1].baseline.current);","P2517 typed forecast details before censoring"),
        ("Y16-nonfinite","forecasts[0].records[47].baseline={current:-61,target:Infinity};","P2517 typed forecast details before censoring"),
        ("V19-censored-value","forecasts[0].records[47].trend.current=-88;","P2522 independent exact issued and censored forecast details"),
        ("V19-forecast-reason",'forecasts[0].records[47].reason="invalid_envelope";',"P2522 independent exact issued and censored forecast details"),
        ("V19-policy-reason",'policies[0].rows[4].decision.reason="synthetic_condition_met";',"P2522 compatible policy decision reasons"),
        ("Y17-missing-action","delete forecasts[0].records[47].action;","P2517 typed forecast details before censoring"),
    ]:
        mutate(tag,study,ret,edit+ret,tests[2],marker)
    mutate("Y11-same-freq-collapse","pragmatic-p2/observer-output.mjs","link:p.link,metadata:p.metadata",
           "link:p.link,metadata:{...p.metadata,channels:p.metadata.channels.map(c=>p.metadata.channels.find(z=>z.frequencyMHz===c.frequencyMHz))}",
           tests[4],"P2517 distinct metrics at repeated frequency in either order")
    mutate("V19-witness","pragmatic-p2/observer-output-v2-schema.mjs","if(internal)return true;","if(internal||n===2&&k===1)return true;",tests[5],"P2520 witness representability")
    mutate("V19-metadata","pragmatic-rf/report.mjs",'candidates.length===1&&candidates[0]!==null&&typeof candidates[0]==="object"&&!Array.isArray(candidates[0])','candidates.length===1',tests[5],"P2521 malformed client record")
    mutate("V19-RF-age","pragmatic-rf/adapter.mjs","d.received_ms-d.compatible_request_sent_ms<15000","d.received_ms-d.compatible_request_sent_ms<=15000",tests[5],"P2521 optional RF consistency")
    mutate("V19-RF-width","pragmatic-rf/adapter.mjs","uint(d.report_metadata[k])&&d.report_metadata[k]<=max","uint(d.report_metadata[k])&&d.report_metadata[k]<=max+1",tests[5],"P2521 optional RF consistency")
    mutate("V19-movement","pragmatic-p2/synthetic-input.mjs",'&&(!Object.hasOwn(o,"externalChange")||typeof o.externalChange==="boolean")','',tests[2],"P2522 optional dated move flag shared by forecast and policy")
    mutate("V19-fraction","pragmatic-p2/trend.test.mjs","trend[k]>=base[k]-12&&trend[k]<=base[k]+12","Math.abs(trend[k]-base[k])<=12",tests[2],"P2522 fractional model bounds inclusive without tolerance")
    for t in tests:
        run(t)
    print("Z PASS P25 mutation restoration positive controls")
