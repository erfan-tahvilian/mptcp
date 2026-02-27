# MPTCP Module for ns-3.46.1

An **ns-3.46.1** extension that adds a custom **Multipath TCP (MPTCP)** implementation and an end-to-end
evaluation scenario (`scratch/paper_topology_mptcp.cc`) for **coupled congestion control** research.

This code follows a **meta-socket** architecture: applications use **one** MPTCP socket; internally, the
module creates and coordinates multiple TCP subflows via a coupled manager.

> Supported coupled CC algorithms: **LIA**, **OLIA**, **BALIA**

---

## Reference

Biswal, S. P., Chatterjee, A., Alanam, K., & Patel, S. (2025, March). *Performance Analysis of Multipath TCP Congestion Control Algorithms.*  
In **2025 IEEE 14th International Conference on Communication Systems and Network Technologies (CSNT)**, pp. 1205–1209. IEEE.

---

## Repository

Source code (GitHub):
```text
https://github.com/erfan-tahvilian/mptcp
```

---

## Contents

```text
src/mptcp/model/              Core MPTCP implementation (meta-socket, subflows, coupled manager, CC)
src/mptcp/helper/             Helpers to install/register the MPTCP socket factory
scratch/paper_topology_mptcp.cc  Main scenario + metrics + CSV tracing (cwnd/ssthresh)
```

---

## Highlights

- **4-path topology** `S → A → B → D` with configurable bottleneck behavior
- Coupled congestion control: **LIA / OLIA / BALIA**
- Optional **AQM / QueueDisc** on the `A → B` bottleneck (install on A side):
  - `CoDel`, `PIE`, `RED`, `PfifoFast`
- Optional random loss (ns-3 `RateErrorModel`) on bottlenecks
- Optional **competing TCP** flows (select paths + offered rate)
- Optional **background UDP** load (select paths + load fraction)
- CSV export for `cwnd` / `ssthresh` (bytes and segments) for plotting

---

## Requirements

### Build / Run
- Linux recommended
- **ns-3.46.1** toolchain (CMake, Ninja, C++ compiler)
- Standard ns-3 dependencies

### Plotting (optional)
- Python 3
- `pandas`, `matplotlib`

---

## Installation (Integrate into ns-3.46.1)

1) Copy the module and the scenario into your ns-3 tree:

```bash
cp -r src/mptcp ~/ns-3.46.1/src/
cp scratch/paper_topology_mptcp.cc ~/ns-3.46.1/scratch/
```

2) Build ns-3:

```bash
cd ~/ns-3.46.1
./ns3 configure
./ns3 build
```

---

## Quick Start

From the **ns-3 root** directory:

```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA"
```

Run all coupled CC variants:

```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA"
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=OLIA"
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=BALIA"
```

---

## Command-Line Options

> Options below reflect the current scenario interface.

| Option | Type | Default | Description |
|---|---:|---:|---|
| `--time` | float | `100` | Simulation time (seconds) |
| `--algo` | string | `LIA` | Coupled CC: `LIA` \| `OLIA` \| `BALIA` |
| `--enableCwndTrace` | int | `0` | Enable cwnd/ssthresh CSV tracing (0/1) |
| `--cwndTraceFile` | string | `cwnd.csv` | Output CSV file for cwnd trace |
| `--randomLoss` | bool/int | `false` | Enable `RateErrorModel` on bottlenecks (0/1) |
| `--per` | float | `0.0002` | Packet error rate for `RateErrorModel` |
| `--withCompete` | int | `0` | Add competing TCP flow(s) (0/1) |
| `--competePaths` | string | `1` | Competing TCP paths: `1`, `1,2`, `1,2,3,4`, or `all` |
| `--competeRate` | string | `30Mbps` | Competing TCP offered rate (e.g., `10Mbps`, `500Mbps`) |
| `--competeStart` | float | `1.0` | Competing flow start time (seconds) |
| `--enableQdisc` | int | `0` | Install QueueDisc on `A→B` (A side) (0/1) |
| `--coreQ` | string | `100p` | QueueDisc MaxSize (e.g., `100p`, `20p`) |
| `--coreDevQ` | string | `100p` | DeviceQueue MaxSize on `A→B` (e.g., `100p`, `20p`) |
| `--aqm` | string | `CoDel` | QueueDisc type: `CoDel` \| `PIE` \| `RED` \| `PfifoFast` |
| `--rttMode` | string | `raw` | RTT reporting mode: `fixed` \| `min` \| `raw` |
| `--baseRtt` | float | `0.012` | Base RTT (seconds) for `fixed/min` |
| `--rttUpdatePeriod` | float | `0.2` | RTT update period for `min` mode |
| `--rttClampFactor` | float | `1.0` | Clamp factor for `min` mode |
| `--bgUdpLoadPct` | float | `0` | Background UDP load fraction on `A→B` (0..0.95) |
| `--withBgUdp` | int | `0` | Enable background UDP load (0/1) |
| `--bgUdpPaths` | string | `all` | Background UDP paths: `1`, `1,2`, `1,2,3,4`, or `all` |
| `--bgUdpStart` | float | `1.2` | Background UDP start time (seconds) |

---

## Example Runs

### 1) Baseline (no AQM / no background / no competition)
```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA"
```

### 2) Enable CSV tracing (recommended for plots)
```bash
mkdir -p results/cwnd results/log
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --enableCwndTrace=1 --cwndTraceFile=results/cwnd/lia_base.csv" | tee results/log/lia_base.txt
```

### 3) Random-loss sensitivity
```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --randomLoss=1 --per=0.001"
```

### 4) Enable QueueDisc (AQM) on the bottleneck
```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --enableQdisc=1 --aqm=CoDel --coreQ=20p --coreDevQ=20p"
```

### 5) Competing TCP on selected paths
```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --withCompete=1 --competePaths=1 --competeRate=30Mbps --competeStart=1.0"
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --withCompete=1 --competePaths=1,2 --competeRate=30Mbps --competeStart=1.0"
```

### 6) Background UDP load on selected paths
```bash
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --withBgUdp=1 --bgUdpLoadPct=0.30 --bgUdpPaths=all --bgUdpStart=1.2"
./ns3 run "scratch/paper_topology_mptcp --time=100 --algo=LIA --withBgUdp=1 --bgUdpLoadPct=0.30 --bgUdpPaths=1,3 --bgUdpStart=1.2"
```

---

## Outputs

Depending on enabled features, the scenario may produce:

- **Console summary** (recommended to capture via `tee`)
- **FlowMonitor metrics** (through scenario reporting)
- **CSV traces** (when `--enableCwndTrace=1`):
  - `cwnd` and `ssthresh` values in bytes and segments

A typical results layout:

```text
results/
  cwnd/            CSV files for cwnd/ssthresh traces
  log/             stdout logs captured with tee
  plots/           generated plots
```

---

## Plotting from CSV (Optional)

Create a Python virtual environment and install dependencies:

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install -U pip
pip install pandas matplotlib
```

Run plotting script:

```bash
./run_and_plot.sh
```

---

## Troubleshooting

- **No visible queue/AQM impact**: ensure `--enableQdisc=1` when testing `--coreQ/--aqm` behavior.
- **Unexpectedly no loss**: if you expect loss-based effects, enable `--randomLoss=1` (and adjust `--per`)
  and/or create sufficient congestion via `--withCompete` or `--withBgUdp`.

---

## Reference Paper

Biswal, S. P., Chatterjee, A., Alanam, K., & Patel, S. (2025, March). *Performance Analysis of Multipath TCP Congestion Control Algorithms.* In **2025 IEEE 14th International Conference on Communication Systems and Network Technologies (CSNT)** (pp. 1205–1209). IEEE.
