// 段4・段5: Node 版と C++ 版へ同じ要求を送って比べる。
//
//   npx tsx scripts/native/parity/main.ts <ostiarius-native の実行ファイル> [名前の一部]
//
// 施設 LAN の端末役のアドレスを OSTIARIUS_PARITY_LAN_ADDRESSES (`,` 区切り) に渡す。Linux なら
// `ip addr add 10.77.0.1/32 dev lo` のように loopback へ足したものでよい。会場のインタフェース役は OSTIARIUS_PARITY_VENUE (harness.ts)。

import { checkinScenarios } from './scenarios-checkin.ts';
import { externalScenarios } from './scenarios-external.ts';
import { identityScenarios } from './scenarios-identity.ts';
import { lanApiScenarios } from './scenarios-lan-api.ts';
import { switchScenarios } from './scenarios-switch.ts';
import { lanAddresses, runScenario, venue } from './harness.ts';

const PARALLEL = 3;
const [binary, filter = ''] = process.argv.slice(2);
if (!binary) {
  console.error('usage: main.ts <ostiarius-native> [filter]');
  process.exit(2);
}
const scenarios = [...externalScenarios(), ...checkinScenarios(), ...identityScenarios(), ...lanApiScenarios(), ...switchScenarios()].filter((scenario) => scenario.name.includes(filter));
const queue = scenarios.filter((scenario) => (!scenario.needsLan || lanAddresses.length > 0) && (!scenario.needsVenue || venue !== null));
for (const scenario of scenarios) if (!queue.includes(scenario)) console.log(`skip - ${scenario.name} (LAN の役が無い)`);
if (queue.length === 0) throw new Error('当てはまる手順が無い');
const differences: string[] = [];
await Promise.all(Array.from({ length: PARALLEL }, async () => {
  for (let next = queue.shift(); next; next = queue.shift()) {
    differences.push(...await runScenario(next, binary).catch((error: unknown) => [String(error)]));
  }
}));
for (const difference of differences) console.log(difference);
console.log(differences.length === 0 ? 'Node 版と C++ 版の記録は同じ' : `違い ${differences.length} 件`);
process.exitCode = differences.length === 0 ? 0 : 1;
