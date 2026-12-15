#!/usr/bin/env python3
"""Known-frame direct-edge analysis of actual ARM executable disassembly.

No assertion of a complete stack bound. Library frames, indirect calls,
reentry, recursion, dynamic frames and alias ambiguity are explicitly unknown.
Tail branches counted conservatively as an additional frame.
"""
import collections
import json
import pathlib
import re
import sys

frames=collections.defaultdict(list)
for line in pathlib.Path(sys.argv[1]).read_text().splitlines():
    fields=line.split("\t")
    if len(fields)!=3:
        raise ValueError(("unrecognized stack usage",line))
    loc,amount,kind=fields
    name=loc.rsplit(":",1)[-1]
    frames[name].append((int(amount),kind,loc))
assert frames
edges=collections.defaultdict(set)
indirect=collections.defaultdict(int)
current=None
for line in pathlib.Path(sys.argv[2]).read_text().splitlines():
    label=re.match(r"^\s*[0-9a-f]+ <([^>]+)>:$",line)
    if label:
        current=label[1]
        edges[current]
        continue
    if current is None:
        continue
    ins=re.match(r"^\s*[0-9a-f]+:\s+[0-9a-f]{8}\s+(\S+)\s*(.*)$",line)
    if not ins:
        continue
    op,arg=ins.groups()
    if op in ("blr","br","blraa","blrab","braa","brab"):
        indirect[current]+=1
    if op not in ("bl","b"):
        continue
    target=re.search(r"<([^>]+)>",arg)
    if target:
        dest=target[1]
        if "+0x" in dest or "-0x" in dest:
            # Branch within function, not a frame edge; ambiguous offsets
            # are outside the model rather than counted as calls.
            continue
        if dest!=current or op=="bl":
            edges[current].add(dest)
assert "main" in edges
assert sum(map(len,edges.values()))>0
known={name:max(x[0] for x in rows) for name,rows in frames.items()}
# Strongly connected components to avoid pretending one recursion depth
# gives a bound. Each component contributes one occurrence of each known
# frame, reported as a structural chain only, not feasible runtime path.
nodes=set(edges)
for dst in list(edges.values()):
    nodes.update(dst)
index={}; low={}; stack=[]; active=set(); comps=[]
def visit(v):
    index[v]=low[v]=len(index)
    stack.append(v);active.add(v)
    for w in sorted(edges.get(v,())):
        if w not in index:
            visit(w);low[v]=min(low[v],low[w])
        elif w in active:
            low[v]=min(low[v],index[w])
    if low[v]==index[v]:
        group=[]
        while True:
            w=stack.pop();active.remove(w);group.append(w)
            if w==v: break
        comps.append(sorted(group))
for v in sorted(nodes):
    if v not in index: visit(v)
where={v:i for i,group in enumerate(comps) for v in group}
dag={i:set() for i in range(len(comps))}
for v,dests in edges.items():
    dag[where[v]].update(where[w] for w in dests if where[w]!=where[v])
weights=[sum(known.get(v,0) for v in group) for group in comps]
memo={}
def longest(i):
    if i not in memo:
        candidates=[longest(j) for j in sorted(dag[i])]
        tail=max(candidates,default=(0,[]),key=lambda x:x[0])
        memo[i]=(weights[i]+tail[0],[i]+tail[1])
    return memo[i]
def reachable(root):
    seen=set(); pending=[root]
    while pending:
        v=pending.pop()
        if v in seen: continue
        seen.add(v);pending.extend(edges.get(v,()))
    return seen
roots=["main","usteer_local_node_list_cb","usteer_local_node_req_cb",
       "usteer_handle_event","usteer_local_node_update","usteer_local_node_state_next",
       "usteer_local_node_process_bss_tm_queries","usteer_event_handler",
       "obs_runtime_owner_start","obs_runtime_owner_boundary",
       "obs_lease_coord_ingest","obs_lease_coord_evaluate","obs_lease_coord_read",
       "obs_lease_coord_tick","obs_core_evaluate","obs_compare_candidates"]
print("STATIC FRAME RECORDS",sum(map(len,frames.values())),"symbols",len(edges),
      "direct_edges",sum(map(len,edges.values())))
print("STATIC TOP FRAMES",json.dumps(sorted(known.items(),key=lambda x:-x[1])[:20]))
print("STATIC DUPLICATE FRAME NAMES",json.dumps({k:v for k,v in frames.items() if len(v)>1},sort_keys=True))
print("STATIC NONSTATIC FRAME RECORDS",json.dumps({k:v for k,v in frames.items() if any(x[1]!="static" for x in v)},sort_keys=True))
for root in roots:
    if root not in edges:
        print("STACK ROOT NOT PRESENT (possibly inlined or absent)",root)
        continue
    seen=reachable(root)
    amount,path=longest(where[root])
    cyc=[g for g in comps if (len(g)>1 or g[0] in edges.get(g[0],())) and any(v in seen for v in g)]
    print("STACK CHAIN",json.dumps({"root":root,"known_frame_sum_bytes":amount,
        "path":[[{"symbol":v,"frame":known.get(v)} for v in comps[i]] for i in path],
        "reachable_unmapped":sorted(v for v in seen if v not in known),
        "reachable_indirect":{v:indirect[v] for v in sorted(seen) if indirect[v]},
        "reachable_cycles":cyc},sort_keys=True))
# Reentry must be analyzed at external invocation boundaries separately.
# A potential nested callback is not a proven direct edge or depth bound.
for v in sorted(edges):
    invokes=sorted(w for w in edges[v] if "ubus_invoke" in w or "ubus_complete_request" in w)
    if invokes:
        print("REENTRY BOUNDARY",json.dumps({"caller":v,"caller_frame":known.get(v),"external":invokes}))
print("NOTICE direct-edge known-frame sums only; indirect dispatch, library stack, recursion, callback reentry, aliases and dynamic frame usage remain unbounded by this model")
