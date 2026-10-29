Normal Auto format comparison (one shared USB session; no reset between runs)

Validation: both profiles report complete=1, expected format, direction=1, 30 reported rows and 30 parsed rows. The first one-second interval is excluded from row aggregates because it includes preroll/start transition. End distribution values are whole-window and retain the device's own full-window sampling window.

## QOI

- epoch=7, elapsed analyzed=29.120s, frames=422 (14.49/s), reads=424 (14.56/s), payload=46923109 bytes (1.611 MB/s).
- END whole window: p95/p99/max gap=106.0/109.0/108.958 ms; over80=171 / 432 samples; overflow=0.
- Excluding first interval: max 1s-row gap=108.958 ms; over80 row sum=164; starved-positive rows=28/29; rows with depth_min=0=29/29; depth_max ranged 3 max (depth_min floor 0).
- Worker / display totals: prepared=423, consumed=423, skipped=0, starved=368, plan_skipped=304, input_reused=0, input_discarded=0; full=0 partial=423 (full fraction 0.00%).
- Time averages: read 53.26 ms/read; decode accumulator amortized across completed display frames 20.48 ms/display frame (approximate, not per-decode); storage I/O 39.46 ms/read; CRC 9.85 ms/read.

## JPEG

- epoch=10, elapsed analyzed=29.165s, frames=437 (14.98/s), reads=437 (14.98/s), payload=28628639 bytes (0.982 MB/s).
- END whole window: p95/p99/max gap=111.0/113.0/117.443 ms; over80=132 / 449 samples; overflow=0.
- Excluding first interval: max 1s-row gap=117.443 ms; over80 row sum=129; starved-positive rows=29/29; rows with depth_min=0=29/29; depth_max ranged 1 max (depth_min floor 0).
- Worker / display totals: prepared=437, consumed=437, skipped=0, starved=438, plan_skipped=292, input_reused=131, input_discarded=0; full=0 partial=437 (full fraction 0.00%).
- Time averages: read 35.50 ms/read; decode accumulator amortized across completed display frames 45.67 ms/display frame (approximate, not per-decode); storage I/O 26.64 ms/read; CRC 6.29 ms/read.

## Notes

- Compare time rows using `qoi-seconds-excluding-first.csv` and `jpeg-seconds-excluding-first.csv`; each row reports frames/s, gap_max, over80, reads, read/decode/storage timings, payload, depth min/max, starvation, skips, input reuse/discard and full/partial refresh counts.
- This is a serially controlled normal-Auto profile. It establishes measured profile differences only; it does not establish screen appearance, subjective smoothness, or which format is preferable.
- The session ended with DEFAULT accepted, AUTOSTATUS reached 2, and its normal 34-second window elapsed; serial was closed after that.
## Interpreting the per-second pattern

Across both formats, better one-second bursts recur around elapsed seconds 4, 10–11, 17–18, and 24–25, with slower intervals between them. The recovery appears as a two-second burst roughly every six seconds in these logs; it does not match a steady “one good, three bad” cadence exactly. Since the timing recurs in both formats under the same start index and direction, it is a shared Auto playback pattern in this run rather than a clear format-only effect. Every analyzed row still has `depth_min=0`; QOI reached `depth_max=3` in three rows, while JPEG remained at `depth_max=1` throughout. `starved` was positive in 28/29 QOI rows and 29/29 JPEG rows.

In QOI, average read time is 53.26 ms/read, exceeding decode at 20.48 ms/frame; average storage I/O is 39.46 ms/read and CRC is 9.85 ms/read. In JPEG, decode averages 45.67 ms/frame and exceeds 35.50 ms/read; storage I/O is 26.64 ms/read and CRC is 6.29 ms/read. These timings overlap across worker/UI activity and should not be summed as serial wall time.

The per-second logs associate the recovery bursts with lower `plan_skipped` and lower `gap_max`; outside them, both formats usually report roughly 5–16 plan skips per second, depth minimum zero and 5–10 over80 events. JPEG has 131 `input_reused` and zero discarded inputs across the 29 analyzed intervals; QOI has zero reused and zero discarded. Neither format had a full refresh in the 29 analyzed rows (both had one full refresh in the excluded first interval), so the visible full/partial ratio does not explain the recurring bursts in these analyzed rows.

There is no single winner from these measures: JPEG averages 14.98 frames/s vs QOI 14.49 and records fewer over80 events (132 vs 171 in END), while QOI has the lower END p95/p99/max gap values (106/109/108.958 ms vs JPEG 111/113/117.443 ms) and a higher data rate (1.61 vs 0.98 MB/s). This is a measured-log comparison only, not a visual or subjective smoothness acceptance.
## Repeated index-phase check

Recomputed from saved second-by-second CSVs. Better bursts recur in similar source-index zones about 7.0 seconds apart, roughly half the 13.5-second revolution. One-second bins make exact frame boundaries vary. This angle-phase repetition supports considering content/index-dependent cost and argues against attributing the bursts to a fixed timer cadence alone. It is observational evidence, not proof of cause.

- QOI: 4020 to 11070 ms; indices 569 to 516 and 189 to 136 (start-index separation 380 frames), elapsed 7.050s; frames/s 23.000/25.871; gap max 70.112/49.129 ms; over80 0/0; plan_skipped 2/0; starved 21/0.
- QOI: 17100 to 24115 ms; indices 596 to 536 and 216 to 160 (start-index separation 380 frames), elapsed 7.015s; frames/s 19.704/27.000; gap max 81.841/77.698 ms; over80 1/0; plan_skipped 4/0; starved 19/12.
- JPEG: 4015 to 11040 ms; indices 569 to 516 and 194 to 142 (start-index separation 375 frames), elapsed 7.025s; frames/s 19.000/23.000; gap max 78.097/56.672 ms; over80 0/0; plan_skipped 6/4; starved 19/23.
- JPEG: 17070 to 24110 ms; indices 596 to 538 and 218 to 165 (start-index separation 378 frames), elapsed 7.040s; frames/s 17.910/21.891; gap max 82.202/60.403 ms; over80 2/0; plan_skipped 6/2; starved 18/22.

QOI row examples recalculated from CSV fields:
- t=2015ms, view 680 to 624: 11 reads, 1644968 bytes = 149.5 KB/read (decimal), read_us 760009/11 = 69.092 ms/read; decode_us/displayed frames 241214/10 = 24.121 ms/display frame (approximate amortized cost, not a per-decode measurement).
- t=24115ms, view 216 to 160: 28 reads, 1508320 bytes = 53.9 KB/read (decimal), read_us 859253/28 = 30.688 ms/read; decode_us/displayed frames 427586/27 = 15.837 ms/display frame (approximate amortized cost, not a per-decode measurement).

Interpretation caveat: decode_us is a time accumulator, while exported rows do not include a decode-operation count. Dividing by completed display frames gives only an approximate cost per displayed frame, not an exact time per decode.


## Two-second recovery bursts

The strongest paired recovery spans are similar between formats and repeat at a similar half-revolution phase about 7 seconds later. The pairs below merge adjacent one-second rows; exact endpoints remain quantized to profile boundaries.

- QOI: 17100+2015ms, indices 596 to 485 (about 111 source indices); 19.85 frames/s, max row gap 85.913ms, over80=2, starved=39, plan_skipped=8, input_reused=0, input_discarded=0, depth 0..1.
- QOI: 24115+2000ms, indices 216 to 111 (about 105 source indices); 24.00 frames/s, max row gap 82.096ms, over80=1, starved=22, plan_skipped=2, input_reused=0, input_discarded=0, depth 0..3.
- JPEG: 17070+2010ms, indices 596 to 487 (about 109 source indices); 18.41 frames/s, max row gap 85.742ms, over80=4, starved=37, plan_skipped=12, input_reused=6, input_discarded=0, depth 0..1.
- JPEG: 24110+2020ms, indices 218 to 111 (about 107 source indices); 20.30 frames/s, max row gap 90.991ms, over80=1, starved=41, plan_skipped=8, input_reused=5, input_discarded=0, depth 0..1.
