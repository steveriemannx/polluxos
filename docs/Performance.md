# Performance requirements

No project-wide performance baseline or enforced budget is published. Record
the following scenarios when the affected path changes.

| Scenario | Boundaries and measurements |
| --- | --- |
| Boot | Firmware start to interactive greeter; separate kernel, service and graphical startup |
| Login and logout | Submit to first complete interactive desktop; logout request to responsive greeter |
| Idle desktop | Settled CPU time, resident memory per process, wakeups, repaint rate and power source |
| Window movement and effects | Frame intervals, missed refresh deadlines, damage area, input-to-presentation latency |
| Search and large directories | Input to first result and completion, dataset size, peak memory, cancellation latency |
| Application startup | Launch to usable window, cold and warm separately |
| Stability and power | Resource counts across repeated sessions, suspend/resume time and battery discharge under a fixed workload |

## Measurement protocol

1. Define the workload and success condition before changing code. Record commits,
   toolchain, build type, hardware, renderer, output scale and refresh rate,
   power mode, dataset, cache state, warm-up and sample count.
2. Compare equivalent builds on the same setup. Use monotonic timing for
   intervals. Separate instrumented from production builds, VM from hardware
   and software from accelerated rendering.
3. Keep raw samples. Report median, spread and tail percentiles where sample size
   supports them, plus failures and outliers. Distinguish a paint marker from a
   presented frame. Screenshots alone cannot establish frame timing.
4. Reproduce regressions, identify likely causes and record the trade-off or
   fix. Set a budget only after measuring variance. Require review for baseline
   updates; keep the previous result and reason for comparison.
