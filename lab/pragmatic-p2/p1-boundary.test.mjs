// SPDX-License-Identifier: GPL-2.0-only
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {report} from '../pragmatic-rf/report.mjs';
import {assessP1} from './p1-boundary.mjs';
const load=name=>JSON.parse(readFileSync(new URL('../pragmatic-rf/'+name,import.meta.url),'utf8'));
const n=load('r24-native-report-fixtures.json'),s=load('r24-serializer-fixtures.json');
const native=n.frames.map((_,i)=>report(n.frames.slice(0,i+1),'02:00:00:00:00:01'));
const serializer=s.pages.map((page,i)=>report([{segment:'historical',page,query:{scope:i===8||i===9?'filtered':'unfiltered'}}],'00:00:00:00:00:00'));
let count=0;function check(name,x){assert.ok(x,name);count++;console.log('Z PASS '+name)}
const none=x=>x.kind==='abstain'&&x.target===null&&!x.action&&!x.authority;
check('native 12 reports abstain',native.length===12&&native.map(assessP1).every(none));
check('serializer 13 reports abstain',serializer.length===13&&serializer.map(assessP1).every(none));
const derived={contract:'pragmatic_p1_report_v1',scope:'offline_lab',pageView:'visible_single_page',current:{bandGHz:2,signal:{status:'observed',value:-81,direction:'client_to_ap'},alternative:{status:'recent_unverified_report',rcpiDbm:-55,direction:'ap_to_client'}}};
check('synthetic tempting pair remains uncalibrated',none(assessP1(derived))&&assessP1(derived).reason==='uncalibrated_cross_direction_evidence');
check('historical band oscillation is not opportunity',native.some(x=>x.current.stability.observedChanges===2)&&native.map(assessP1).every(none));
check('missing report abstains',none(assessP1(null))&&assessP1(null).reason==='invalid_p1_report');
check('partial view abstains',assessP1({...derived,pageView:'partial_or_filtered'}).reason==='association_or_view_unknown');
check('missing alternative abstains',assessP1({...derived,current:{...derived.current,alternative:null}}).reason==='missing_comparable_pair');
if(count!==7)throw Error('count');
console.log('P2 HISTORICAL NEGATIVE '+JSON.stringify({native:native.length,serializer:serializer.length,abstained:[...native,...serializer].map(assessP1).filter(none).length,scope:'historical synthetic producer outputs; no RF or performance counterfactual'}));
