# Offline review following P2.5.13

The reviewed input was `bb1260cf59de43cd02ff0f4458df6382833996c3` with tree `d842aa20fa61a9ed218bd248f8ad1037e27458bd`. The targeted matrix had 11 passes and two partial results, V2-02 and V2-03. The earlier examples were corrected. Additional edited projections exposed gaps in the shared reader. The dispositions below describe the next candidate. Independent acceptance remains on hold.

## P2.5.14 · Window and coverage

The reader enforces necessary constraints on parsed lab projections. A consistency check cannot verify an unobserved history or the caller’s provenance.

- V13-A. Count discarded frames, the retained final group, distinct useful readings and any earlier break against 256 input frames. An observable final tie costs an extra frame. A prior association conflict takes at least two pages. With no useful reading the final group accounts for the break. The bounded suffix already excludes a reversed clock or another segment.
- The useful span is bounded by successive gaps of at most 5,000 ms and by 60,000 ms including any earlier retained break. A capture gap consumes at least 5,001 ms, leaving at most 54,999 ms. An ordinary preceding break consumes at least one millisecond. Discarded frames need no time within that suffix.
- V13-B. An entirely filtered query has three partial collections. Wholly partial uplink cannot yield a signal conflict. Reports can still disagree on a partial downlink. A disagreement limited to request coverage is valid.
- V13-C. V3 can flag contradictory usable measurements across a reset of stability. A single useful reading since the start of the window has no earlier witness. Distinct readings can witness a conflict without consuming an extra input slot. A beacon witness must also fit inside the strict 5,000 ms reception limit.
- V13-E. Observed age is below the maximum safe integer because age is strictly below a positive, safe integer TTL. The actual TTL is unavailable in the projection.

## P2.5.15 · External movement

P2-13-A. In the direct synthetic policy API, an optional boolean `externalChange` set to true declares a movement at the current tick before sampling. It clears persistence and raises the generation floor to the current tick, including after a gap. With no dated event, an unused lag-one sample after the last known boundary remains eligible. The global consumed-sample index and the smart policy cooldown remain separate. The integrated simulator retains the actual sample labels.

## P2.5.16 · Beacon consistency

RF-05 and RF-06. Duration is an integer from 0 through 65,535. For a compatible report, redundant fields, when present, require exactly one candidate and a nonnegative safe request timestamp no later than reception. These are local consistency checks. The source and request remain unverified. Unusable reports cannot contribute contradictory usable measurements on reread.

PRJ-01. Tie keys use unsigned scalar context, epoch and frequency values. Invalid values reduce to null before serialization. Property order in an object where a scalar was expected cannot remove another valid report. Valid changes in binding or reception remain distinguishable.

Four synthetic test builders copied the request time 880000 while assigning reception 9999. Each now supplies 9998, also allowing the existing earlier reception control. The workflow compares the adapter test to its original bytes with only this specific substitution. No captured fixture was edited.

## P2.5.17 · Test quality

- Q13-A. The mutation runner compares the actual uncaught exception class and complete message with the original diagnostic. Equality diffs are accepted only when reproduced by the same Node assertion and operands. Extra message lines, another error, the same prior PASS or a timeout give no credit.
- Q13-B. Validate detail records before censoring, including finite numeric pairs or explicit null and strictly false action and authority flags. Count every ordered tick.
- Q13-C. Compare the full multiset for two radios on the same frequency, with distinct loads and noise, in both orders.
- The 19 prior effective cases remain. Six additional cases cover Y6, Y7, Y9, Y11, a nonfinite censored detail and a missing action flag. The original redundant M9 and process controls are outside that count.

## P2.5.18 · Consumer and experiment boundaries

V13-D. `not_provided` means the entire metadata block was absent or null. It requires null capabilities, unknown roster and no channels. A supplied block lacking a unique usable capability entry uses `absent_invalid_or_ambiguous` and may contain channels. No device identity or temporal join is inferred.

V13-F. The versioned reader checks the shape and numeric domain of synthetic projections. A projection alone cannot establish the model or verify the input trajectory. The pinned model suite separately checks a maximum change of 12 proxy dB over three ticks, including censored predictions. A reference of −64 and a forecast of −1 fail that model check. Preserve the independent trajectory replay for numerical verification.

The original 1,266-line evidence digest is unchanged. The additional workflow check includes the historical negative control and compares 1,267 ordered records including final LF to SHA-256 `530d27360650a1f4d028234ba967737dfa380682d6b2c50349822890a55ee248`. A control changes the abstention count to demonstrate detection. The frozen manifest, all experimental parameters and the unfavorable forecast and veto results remain unchanged.

## Limits

V3 remains suitable for planning with curated offline examples only. Device integration and operational use remain blocked. The trend and veto remain experimental. Strict authority remains WAIT_AUTHORITY. B-TOPO-01 and B-WIRE-02 remain BLOCKED, B-RF remains OPEN and G6 remains HOLD. P2.5.19 requires an independent targeted review of the frozen successor. This document grants no operational authority.

## P2.5.20 · Measurement witness feasibility

Persistent conflict needs an earlier retained reading at which the final measurement identity could have been visible. With n distinct useful clocks, exact k transitions and span s, the latest potentially matching earlier band index j is n−2 when k<n−1, and n−3 otherwise. For a saturated count use the minimum actual transition count 32, not the displayed 31. A negative index excludes an internal witness. The earliest possible age at j is max(n−1−j, s−5000j), with a strictly less than 5,000 ms requirement for beacon reception.

If no internal witness fits, a prior retained break must admit a witness within the frame and time budget. Invalid groups or association conflicts may contain a valid page; unknown association needs a separate earlier clock; a capture gap imposes at least 5,001 ms; a same-band context change can admit a matching prior group only when a return to the final identity is possible. A witness may serve both measurement dimensions. Final same-clock disagreement cannot substitute for a persistent witness in the same dimension. Discarded frames cannot supply evidence. These are necessary bounds on representability, not reconstruction, origin attestation or a claim of complete reachability.

## P2.5.21 · Optional metadata consistency

A unique client capability key must contain a non-null, non-array object. An empty record may carry entirely unknown capabilities; duplicate matching keys remain ambiguous even if one value is malformed. Missing metadata retains its distinct status. For the frozen r24 reference subset, an optional compatible request time is strictly less than 15,000 ms before reception; a present identifier is a positive safe integer and requested mode is 0–2. Pending request fields are incompatible with a compatible summary. Optional report-info and antenna-id are unsigned 8-bit and parent-tsf unsigned 16-bit. No new mandatory fields, origin claim or change to frozen captures. Unusable reports cannot suppress a subsequent coherent reading by contributing a false conflict.

## P2.5.22–23 · Synthetic input and evidence

The optional dated-movement flag must be boolean in the common synthetic envelope. Mathematical bounds use the inclusive endpoints on the baseline scale, avoiding subtractive roundoff at decimal boundaries. An independent fixed-association trajectory oracle checks issued and censored forecast details and reasons before drawing conclusions from error totals. A separate oracle reconstructs Smart policy eligibility, timers, persistence and veto reasons for the preregistered scenarios. Mutations of an unscored value, an inconsistent reason, witness feasibility, malformed capability, optional RF age and widths, movement flag and fractional predicate must fail the specified assertion. Model parameters, historical records, frozen fixtures and experimental adverse outcomes are unchanged.

The independent re-review of this successor remains outstanding. No operational authority is granted.
