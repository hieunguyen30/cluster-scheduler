#!/usr/bin/env bash
# Scale cluster-scheduler up for a benchmark session or down to zero when idle (Autopilot bills per pod
# request while pods exist). NOT RUN by the assistant. Usage: scripts/gke_scale.sh up [workers_per_size] | down
set -euo pipefail
case "${1:?up|down}" in
  up)
    N="${2:-3}"
    kubectl -n cluster-scheduler scale statefulset/cluster-scheduler-control --replicas=1
    kubectl -n cluster-scheduler rollout status statefulset/cluster-scheduler-control --timeout=300s
    for s in small medium large; do kubectl -n cluster-scheduler scale deployment/cluster-scheduler-worker-$s --replicas="$N"; done ;;
  down)
    for s in small medium large; do kubectl -n cluster-scheduler scale deployment/cluster-scheduler-worker-$s --replicas=0; done
    kubectl -n cluster-scheduler scale statefulset/cluster-scheduler-control --replicas=0 ;;   # the PVC (WAL) is kept
  *) exit 2 ;;
esac
kubectl -n cluster-scheduler get pods
