#!/usr/bin/env bash
# Rebuild the image, load it into kind and restart all cluster-scheduler pods. Usage: scripts/kind_reload.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export KUBECONFIG="$ROOT/.tools/kubeconfig"
export PATH="$ROOT/.tools/bin:$PATH"
docker build --target runtime -t cluster-scheduler:dev "$ROOT" | tail -1
kind load docker-image cluster-scheduler:dev --name cluster-scheduler
kubectl -n cluster-scheduler rollout restart statefulset/cluster-scheduler-control deployment/cluster-scheduler-worker-small \
    deployment/cluster-scheduler-worker-medium deployment/cluster-scheduler-worker-large
kubectl -n cluster-scheduler rollout status statefulset/cluster-scheduler-control --timeout=180s
for s in small medium large; do kubectl -n cluster-scheduler rollout status deployment/cluster-scheduler-worker-$s --timeout=180s; done
