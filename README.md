# AquaCore-Multi-Core-QNX-Isolation-for-Fail-Safe-Water-Control
*Elevator Pitch:* Every drop matters. Built on QNX RTOS to SIL-3 principles, AquaCore uses 2oo3 voting, core isolation, and micro-solenoid valves to divert unsafe water in microseconds—so safe water never fails.

## 1. Inspiration

Water treatment and distribution systems rely on continuous sensor readings to separate safe drinking water from contaminated or over pressurized flow. However, conventional single-sensor or monolithic-OS controllers (such as standard Linux or bare-metal microcontrollers) suffer from single points of failure, analog sensor drift, non-deterministic scheduling jitter, and kernel stalls.

If a single probe drifts or a background task saturates the CPU, contaminated water can reach distribution lines—or hydraulic pressure can spike and burst pipes before valves react. **AquaCore** was built to solve this with hard real-time determinism and fault-tolerant isolation.

---

## 2. What It Does

**AquaCore** runs natively on **QNX Neutrino RTOS 8.0** on a Raspberry Pi 4B, turning commercial embedded hardware into a deterministic, fault-tolerant water safety controller designed around **IEC 61508 SIL-3 principles**:

* **2oo3 Triple Modular Redundancy (TMR) Voting Engine (`voting_engine.c`):**  
  Every 50 ms, the controller computes pairwise 1D Euclidean distances across 3 independent TDS probes against a $\pm 60\text{ ppm}$ tolerance envelope. If any single probe drifts or fails, it is isolated as an outlier without interrupting clean water output.
* **4-Stage Graceful Degradation & Continuous Micro-Solenoid Routing (`state_machine.c`):**  
  Automatically steps across `NORMAL` (3oo3) $\rightarrow$ `DEGRADED-1` (2oo3) $\rightarrow$ `DEGRADED-2` (1oo1) $\rightarrow$ `SAFE-STATE`, driving Normally-Closed 5V DC micro-solenoid valves (**Clean Solenoid** on GPIO 17 / Pin 11, **Filtration Solenoid** on GPIO 27 / Pin 13) in real time.
* **6-Cycle Self-Healing Probation Filter (`probation_mgr.c`):**  
  Reconnected or recalibrated probes must sustain 6 consecutive consensus cycles (300 ms) before being re-admitted to active voting, eliminating relay/valve chatter.
* **Overpressure & Deadman Watchdog Failsafe (`watchdog_worker.c`):**  
  Overpressure spikes ($> 180\text{ kPa}$) immediately close the Clean Solenoid, open the Filtration Solenoid to vent pressure, and trigger a 2-second acoustic alarm. Independently, a Core 2 watchdog monitors 100 ms supervisor heartbeat pulses using a 500 ms `TimerTimeout` trap, directly commanding the Core 0 actuator to safe state if the supervisor ever locks up.
* **Hard Core Isolation & Live Disturbance CLI (`fault_injector_worker.c`):**  
  Safety-critical actuation, voting, and watchdog threads are pinned to Cores 0–2, while the interactive telemetry HUD and fault-injection console (`[b]` bias, `[s]` freeze, `[k]` kill, `[p]` pressure spike, `[m]` dirty water, `[c]` 100% Core 3 CPU stress) run isolated on Core 3.

---

## 3. How We Built It

### Platform & Hardware
* **RTOS:** QNX Neutrino RTOS 8.0 (`aarch64le`, `procnto-smp-instr`) via QNX Momentics IDE
* **Compute:** Raspberry Pi 4B (Quad-Core ARM Cortex-A72, BCM2711)
* **Sensors:** 3x Analog TDS Probes via ADS1115 (I2C1), HX710B Pressure Sensor, YF-S401 Flow Sensor
* **Actuators & Indicators:** 2x 5V DC Normally-Closed Micro-Solenoid Valves, Status LEDs (Green/Orange/Red), Active Buzzer

### Multi-Core Real-Time Architecture
All subsystems run as `SCHED_FIFO` threads (priorities capped at 1–60 to preserve QNX kernel/driver interrupts at 64–255) with hardware core pinning (`ThreadCtl(_NTO_TCTL_RUNMASK)`):

| Core | Runmask | Thread / Subsystem | Priority | Responsibility |
| :---: | :---: | :--- | :---: | :--- |
| **Core 0** | `0x01` | `valve_actuator_worker` | **60** | Direct BCM2711 GPIO actuation for Clean/Filtration Solenoids, LEDs & Buzzer |
| **Core 1** | `0x02` | `supervisor_worker` | **55** | 2oo3 TMR voting engine, 6-cycle probation manager & safety state machine |
| **Core 2** | `0x04` | `watchdog_worker` | **45** | 500 ms `TimerTimeout` deadman monitor with direct Core 0 failsafe override |
| **Core 2** | `0x04` | `sensor_adapter_worker` | **35** | 20 Hz (50 ms) ADS1115 I2C sampling & hydraulic acquisition |
| **Core 3** | `0x08` | `fault_injector_worker` | **5** | Live 1 Hz `select()` telemetry HUD & interactive fault-injection console |
| **Core 3** | `0x08` | `cpu_stress_worker` | **1** | 100% CPU saturation hog to prove safety-core immunity |

### Communication & Verification
* **Zero-Copy Native IPC:** Strict QNX message passing (`MsgSend`/`MsgReceive`/`MsgReply`) with automatic priority inheritance and non-blocking asynchronous pulses (`MsgSendPulse`), with zero dynamic heap allocation (`malloc`/`free`) in control loops.
* **Testing & Profiling:** Verified with an automated C unit test suite (`tests/test_core_engine.c` — **11/11 tests passing**) and 35-second **QNX System Profiler** (`tracelogger`) kernel traces confirming **0 deadline misses**, **0 dropped buffers**, and **4–12 µs** nominal control loop latency under 100% Core 3 CPU load.

---

## 4. Challenges We Ran Into

* **Analog Noise & False Outlier Trips:**  
  Breadboard voltage ripple across the ADS1115 initially triggered spurious sensor isolations. We solved this by pairing a $\pm 60\text{ ppm}$ $\varepsilon$-tolerance envelope with a 6-cycle (300 ms) probation hysteresis filter.
* **Direct Hardware Control in QNX User Space:**  
  Unlike Linux, QNX restricts direct register access to preserve microkernel safety. We built a low-level hardware driver (`rpi_hardware.c`) using `ThreadCtl(_NTO_TCTL_IO)` and `mmap_device_memory()` targeting BCM2711 GPIO registers—achieving microsecond switching while retaining MMU memory protection.
* **Preventing Periodic Sensor Overwrites During Faults:**  
  High-frequency 50 ms hydraulic packets initially overwrote simulated overpressure spikes before mitigation completed. Adding an atomic `pressure_spike_active` guard in `supervisor_worker.c` locked the emergency state deterministically until explicit operator recovery (`[r]`).

---

## 5. Accomplishments That We're Proud Of

* **Zero Deadline Misses Under 100% CPU Stress:** Empirically proved via QNX System Profiler that saturating Core 3 to 100% CPU load leaves Cores 0–2 completely untouched, maintaining **96% idle safety headroom** and a **3.9 ms max WCET** inside a 50 ms safety envelope.
* **True Microkernel Fault Containment:** Eliminated shared-memory mutexes and runtime heap allocation, preventing priority inversion and memory fragmentation.
* **Seamless Hardware Evolution:** Cleanly upgraded from motor-driven pumps to 5V DC micro-solenoid valves with direct, continuous failsafe routing.

---

## 6. What's Next for AquaCore

* Multi-node distributed QNX `qnet` networking for plant-wide valve coordination.
* Persistent black-box SD/flash audit logging for regulatory compliance reviews.
* Industrial DIN-rail PCB enclosure with opto-isolated 24V industrial solenoid drivers.

---

## 7. 3-Minute Demo Video Script (Screen + Hardware Recording)

* **0:00 – 0:25 | The Problem & Architecture:**  
  Show the Raspberry Pi 4B, 3x TDS probes, and 5V DC micro-solenoid valves alongside the Momentics console. Explain why single-sensor or monolithic OS water controllers fail under drift, overpressure, or CPU load—and how AquaCore pins each safety layer to dedicated QNX cores.
* **0:25 – 1:05 | Live Normal & Dirty Solenoid Routing:**  
  Show the live HUD in `STATE_NORMAL` with all 3 probes agreeing (~70 ppm) and the Clean Solenoid Valve `OPEN (3.3V)`. Press `[m]` to toggle Dirty Water Mode (850 ppm) and show the Clean Solenoid immediately close (`0.0V`) while the Filtration Solenoid opens (`3.3V`) and the Orange LED illuminates. Press `[m]` again to return to Clean mode.
* **1:05 – 1:35 | Fault Tolerance & Self-Healing:**  
  Press `[b]` (Bias Probe 1 +150 ppm) and `[k]` (Kill Probe 0) to demonstrate 2oo3 outlier isolation and graceful degradation (`STATE_DEGRADED_1`) with zero clean-water interruption. Press `[r]` to watch the 6-cycle (300 ms) probation counter self-heal back to `STATE_NORMAL`.
* **1:35 – 2:00 | Overpressure, Core 3 CPU Stress & Closing:**  
  Press `[p]` to trigger a 240 kPa overpressure spike—showing the Filtration Solenoid immediately open to vent pressure with the 2s alarm buzzer—then press `[r]` to restore. Finally, press `[c]` to saturate Core 3 at 100% CPU load and highlight the System Profiler metrics: **0 deadline misses, 12 µs avg latency, and 0 dropped buffers**.

---

## 8. Project Summary & Submission Details

### Try It Out (Build & Run on Raspberry Pi 4B)
Cross-compile via QNX Momentics IDE or `qcc -Vgcc_ntoaarch64le` and deploy `finalday` to your QNX Neutrino 8.0 target.

### Core Modules
* `voting_engine.c` — 2oo3 TMR pairwise Euclidean consensus with instant outlier isolation.
* `state_machine.c` — Continuous Normally-Closed 5V DC solenoid routing with 4-stage degradation.
* `probation_mgr.c` — 6-cycle (300 ms) hysteresis recovery filter to prevent valve chatter.
* `watchdog_worker.c` — Independent Core 2 deadman monitor (`TimerTimeout` 500 ms) with direct Core 0 failsafe override.

### Built With
`c99` · `qnx-neutrino-rtos` · `qnx-momentics` · `raspberry-pi-4b` · `posix-threads` · `ipc-message-passing` · `ads1115` · `i2c` · `gpio`

### Links
* [GitHub Repository](#) *(Add your repository URL)*
