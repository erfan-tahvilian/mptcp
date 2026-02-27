#!/usr/bin/env bash
set -euo pipefail

cd ~/ns-3.46.1
mkdir -p results/log results/csv results/plots

cat > plot_mptcp_csv.py << 'PY'
import argparse
from pathlib import Path
import pandas as pd
import matplotlib.pyplot as plt

def pick_col(df, candidates):
    low = {c.lower(): c for c in df.columns}
    for name in candidates:
        if name in low:
            return low[name]
    return None

def plot_grouped(df, time_col, group_col, y_col, title, ylab, out_path):
    plt.figure()
    for gid, g in df.groupby(group_col):
        g = g.sort_values(time_col)
        plt.plot(g[time_col], g[y_col], label=f"subflow {gid}")
    plt.xlabel("time (s)")
    plt.ylabel(ylab)
    plt.title(title)
    plt.legend()
    plt.tight_layout()
    plt.savefig(out_path, dpi=200)
    plt.close()

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--csv", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--also-bytes", action="store_true")
    args = ap.parse_args()

    csv_path = Path(args.csv)
    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)

    df = pd.read_csv(csv_path)

    # Try common header variants
    time_col = pick_col(df, ["time_s", "time", "t"])
    group_col = pick_col(df, ["subflow", "subflow_id", "sf", "path", "id"])

    cwnd_seg = pick_col(df, ["cwnd_seg", "cwnd"])
    ssthresh_seg = pick_col(df, ["ssthresh_seg", "ssthresh"])

    cwnd_bytes = pick_col(df, ["cwnd_bytes"])
    ssthresh_bytes = pick_col(df, ["ssthresh_bytes"])

    if time_col is None or group_col is None:
        raise SystemExit(
            f"Missing required columns in {csv_path.name}. "
            f"Found columns: {list(df.columns)}"
        )

    # Segment-based plots
    if cwnd_seg is not None:
        plot_grouped(
            df, time_col, group_col, cwnd_seg,
            f"{args.tag} | cwnd_seg vs time_s",
            "cwnd_seg",
            outdir / f"{args.tag}__cwnd_seg.png",
        )
    if ssthresh_seg is not None:
        plot_grouped(
            df, time_col, group_col, ssthresh_seg,
            f"{args.tag} | ssthresh_seg vs time_s",
            "ssthresh_seg",
            outdir / f"{args.tag}__ssthresh_seg.png",
        )

    # Optional byte-based plots
    if args.also_bytes:
        if cwnd_bytes is not None:
            plot_grouped(
                df, time_col, group_col, cwnd_bytes,
                f"{args.tag} | cwnd_bytes vs time_s",
                "cwnd_bytes",
                outdir / f"{args.tag}__cwnd_bytes.png",
            )
        if ssthresh_bytes is not None:
            plot_grouped(
                df, time_col, group_col, ssthresh_bytes,
                f"{args.tag} | ssthresh_bytes vs time_s",
                "ssthresh_bytes",
                outdir / f"{args.tag}__ssthresh_bytes.png",
            )

if __name__ == "__main__":
    main()
PY

run_case () {
  local tag="$1"
  local args="$2"
  echo "=== Running: ${tag} ==="
  ./ns3 run "scratch/paper_topology_mptcp ${args}" | tee "results/log/${tag}.txt"
}

plot_case () {
  local tag="$1"
  python3 plot_mptcp_csv.py --csv "results/csv/${tag}.csv" --outdir "results/plots" --tag "${tag}"
}

# ------------------------------------------------------------
# Detect which background UDP options are supported by the binary.
# New style:  --withBgUdp --bgUdpPaths
# Old style:  --bgUdpOnlyPath
# ------------------------------------------------------------
detect_bgudp_mode () {
  set +e
  ./ns3 run "scratch/paper_topology_mptcp --time=1 --withBgUdp=0 --bgUdpPaths=all" >/dev/null 2>&1
  local ok_new=$?
  set -e
  if [ "$ok_new" -eq 0 ]; then
    echo "new"
  else
    echo "old"
  fi
}

BGUDP_MODE="$(detect_bgudp_mode)"
echo "BGUDP_MODE=${BGUDP_MODE}"

# Helpers to build UDP args for each mode
udp_all_paths_args () {
  local load="$1"
  local start="$2"
  if [ "${BGUDP_MODE}" = "new" ]; then
    echo "--withBgUdp=1 --bgUdpLoadPct=${load} --bgUdpPaths=all --bgUdpStart=${start}"
  else
    echo "--bgUdpLoadPct=${load} --bgUdpOnlyPath=0 --bgUdpStart=${start}"
  fi
}

udp_path1_only_args () {
  local load="$1"
  local start="$2"
  if [ "${BGUDP_MODE}" = "new" ]; then
    echo "--withBgUdp=1 --bgUdpLoadPct=${load} --bgUdpPaths=1 --bgUdpStart=${start}"
  else
    echo "--bgUdpLoadPct=${load} --bgUdpOnlyPath=1 --bgUdpStart=${start}"
  fi
}

# ------------------------------------------------------------
# The report-friendly set of executions (with plots):
#   1) Baseline (CSV + plots) for LIA/OLIA/BALIA
#   2) Loss PER=0.001 (CSV + plots) for LIA/OLIA/BALIA
#   3) Stress (UDP=0.80 on all paths + CoDel + 10p) (CSV + plots) for LIA/OLIA/BALIA
# ------------------------------------------------------------

# 1) Baseline + CSV + plots
for algo in LIA OLIA BALIA; do
  tag="${algo}_base"
  run_case "${tag}" "--algo=${algo} --time=100 --enableCwndTrace=1 --cwndTraceFile=results/csv/${tag}.csv"
  plot_case "${tag}"
done

# 2) Loss PER=0.001 + CSV + plots
for algo in LIA OLIA BALIA; do
  tag="${algo}_loss_per0p001"
  run_case "${tag}" "--algo=${algo} --time=100 --randomLoss=1 --per=0.001 --enableCwndTrace=1 --cwndTraceFile=results/csv/${tag}.csv"
  plot_case "${tag}"
done

# 3) Stress: UDP 0.80 on all paths + CoDel 10p + CSV + plots
for algo in LIA OLIA BALIA; do
  tag="${algo}_stress_udp0p80_all_codel10p"
  UDP_ARGS="$(udp_all_paths_args 0.80 1.2)"
  run_case "${tag}" "--algo=${algo} --time=100 --enableQdisc=1 --aqm=CoDel --coreQ=10p --coreDevQ=10p ${UDP_ARGS} --enableCwndTrace=1 --cwndTraceFile=results/csv/${tag}.csv"
  plot_case "${tag}"
done

echo
echo "Done."
echo "Logs:  results/log/"
echo "CSVs:  results/csv/"
echo "Plots: results/plots/"
