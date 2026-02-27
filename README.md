\# MPTCP for ns-3.46.1 — Coupled Congestion Control (LIA, OLIA, BALIA)



This repository contains an ns-3.46.1 extension that adds a custom Multipath TCP (MPTCP) module and a paper-aligned scenario to reproduce and analyze coupled congestion control algorithms.



The implementation is designed to be \*\*self-contained\*\*: an application uses a single \*\*meta-socket\*\*, while internally the system creates and manages multiple TCP \*\*subflows\*\* that are coordinated by a \*\*coupled manager\*\*.



---



\## Reference Paper



Biswal, S. P., Chatterjee, A., Alanam, K., \& Patel, S. (2025, March). \*Performance Analysis of Multipath TCP Congestion Control Algorithms.\* In \*\*2025 IEEE 14th International Conference on Communication Systems and Network Technologies (CSNT)\*\* (pp. 1205–1209). IEEE.



---



\## Repository Structure



\- `src/mptcp/model/`  

&nbsp; Core MPTCP implementation: meta-socket, subflow management, coupled manager, and coupled CC algorithms (LIA, OLIA, BALIA).



\- `src/mptcp/helper/`  

&nbsp; Helper utilities to install and register the MPTCP socket factory on ns-3 nodes.



\- `scratch/paper\_topology\_mptcp.cc`  

&nbsp; Main experiment scenario: builds the 4-path topology, runs experiments, collects metrics, prints result tables, and exports CSV traces for `cwnd` and `ssthresh`.



---



\## Features



\- \*\*4 parallel paths\*\* topology `S → A → B → D` with configurable bottlenecks.

\- Coupled congestion control: `LIA`, `OLIA`, `BALIA`.

\- Optional bottleneck queue management (AQM / qdisc):

&nbsp; `CoDel`, `PIE`, `RED`, `PfifoFast`.

\- Optional \*\*random loss\*\* via `RateErrorModel` (packet error rate `per`).

\- Optional \*\*competing TCP flows\*\* on selected path(s).

\- Optional \*\*background UDP load\*\* on selected path(s).

\- CSV trace export for:

&nbsp; - `cwnd` in bytes and segments

&nbsp; - `ssthresh` in bytes and segments

&nbsp; (with filtering of invalid values)



---



\## Requirements



\- Linux environment (recommended)

\- `ns-3.46.1`

\- Build toolchain required by ns-3 (`gcc/g++`, `cmake`, `ninja`)



For plotting (optional):

\- Python 3

\- `pandas`, `matplotlib`



---



\## Build \& Run



\### 1) Integrate into ns-3.46.1



Copy the `src/mptcp/` folder into your ns-3.46.1 tree:



```bash

cp -r src/mptcp ~/ns-3.46.1/src/

cp scratch/paper\_topology\_mptcp.cc ~/ns-3.46.1/scratch/

