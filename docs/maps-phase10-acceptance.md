# Maps Phase 10 — physical-watch acceptance checklist

Run only after the final dev CI build is green. Use known local test graphs and backup the SD before recovery or USB tests. Record build SHA, free internal RAM, free PSRAM, largest free block (if available), storage errors and unexpected resets. A green simulator build does not establish hardware performance.

For the subsequent PERF, TOUCH, MEM and VAL refinement, also follow [the final Maps refinement and acceptance checklist](maps-perf-touch-mem-validation.md).

| Test | Expected outcome |
| --- | --- |
| Native route with GPS Auto | Route calculation uses existing GPS policy, offline graph and no network fallback |
| GPS OFF | No new GPS lease overrides OFF |
| Known walking route | Correct turn direction and decreasing distance; arrival clears maneuver |
| GPS interruption during guidance | No stale turn or auto-recalc; route retained while Maps remains active, resume on fresh GPS |
| 35 m deviation | Off-route warning after confirmation, no Recalc until 50 m for 10 seconds |
| Manual Recalc | Existing destination/profile, old route retained on cancel/failure, valid replacement resumes guidance |
| Auto Recalc default | OFF on new preference; ON persists after reboot |
| Automatic native route | One attempt after sustained deviation, at least 60 seconds between attempts, no network |
| Delegated route | Explicit manual recalc only, verified TLS and current Internet/Vault policy |
| Save and replace | Named route preserved; explicit overwrite confirmation |
| Rename/delete | Collision rejected; delete confirms and removes recovery copies |
| Browse 7+ routes | Six per page, alphabetical, no empty page after refresh |
| Load/preview/start | Route details correct; failed load keeps existing geometry |
| Backup recovery | Corrupt main recovers valid backup; never test on irreplaceable files |
| Repeated sessions | 10 cycles of open/calculate/save/load/close; no monotonic free-memory loss after workers drain |
| Cancel queued work | No queued mutation after cancellation; in-flight write may complete |
| SD USB export | No local route write while USB owns SD; manager invalidates stale listing on media generation change |
| Lock/exit/shutdown | Cancel and drain outstanding work, release session geometry, no stale route results in reopened Maps |
| Full route | 4096 points and 256 maneuvers remain bounded; no unexpected restart |

## Known limits
Geometry-only native turn estimates; no junction/lane semantics, live traffic, street names or voice guidance. Native routes limited to discovered regional graphs and configured resource caps. Named routes use plaintext RTE1 with canonical IDs; saved route options not persisted. Automatic recalc is native-only. Simulator tests do not measure PSRAM peak, screen layout or real GPS accuracy.

## Release gate
Final firmware, SDK and simulator CI green, then physical-watch tests above. Record failures separately instead of marking acceptance complete based on source review.

## Local PMTiles and multi-touch

- Use a single world archive covering zooms 0 through 5 with online layers disabled.
  Start at level 5, pinch inward to 4, then spread back to 5. Verify the midpoint
  stays over the same landmark and that another spread reports the maximum.
- Lift one finger early. Check for unintended jumps, navigation or destination
  picks. Verify single-finger pan, double tap, slider, menus and GPS recenter.
- With Maps diagnostics at Debug, time the first visible tile and full viewport
  on a cold open. Pan across a tile boundary, reverse, then cross the date line.
  Compare cold and cached results with the same archive, style and GPS state.
  Record tile durations separately from end-to-end display latency.
