// SPDX-License-Identifier: GPL-2.0-only
// Preserve the original ordered bytes, including the separate abstention control.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';

const records=readFileSync(process.argv[2],'utf8').split('\n')
 .filter(line=>/^(P2 RESULT|P2 HISTORICAL NEGATIVE|P22 ROW|P22 SUMMARY|P23 FORECAST|P23 POLICY|P23 VETO CONTROL) \{/.test(line));
const historical=line=>line.startsWith('P2 HISTORICAL NEGATIVE ');
const matches=rows=>rows.length===1267&&createHash('sha256').update(rows.join('\n')+'\n').digest('hex')===
 '530d27360650a1f4d028234ba967737dfa380682d6b2c50349822890a55ee248';
assert.equal(records.filter(historical).length,1);
assert.ok(matches(records),'P2518 ordered records including abstentions');
const changed=records.map(line=>historical(line)?line.replace('"abstained":25','"abstained":0'):line);
assert.notDeepEqual(changed,records);
assert.ok(!matches(changed));
console.log('Z PASS P2518 full historical record digest and changed abstention control');
