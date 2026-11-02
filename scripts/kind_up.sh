#!/usr/bin/env bash
# Create a local kind cluster, load the image and deploy cluster-scheduler. Usage: scripts/kind_up.sh
# Uses a repo-local kubeconfig (.tools/kubeconfig) so ~/.kube/config is never touched.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export KUBECONFIG="$ROOT/.tools/kubeconfig"
export PATH="$ROOT/.tools/bin:$PATH"
bash "$ROOT/scripts/tools.sh" kind >/dev/null
if ! kind get clusters 2>/dev/null | grep -qx cluster-scheduler; then
  kind create cluster --config "$ROOT/deploy/kind/kind-config.yaml" --kubeconfig "$KUBECONFIG" --wait 120s
fi
kind load docker-image cluster-scheduler:dev --name cluster-scheduler
kubectl apply -k "$ROOT/deploy/k8s/overlays/kind"
kubectl -n cluster-scheduler rollout status statefulset/cluster-scheduler-control --timeout=180s
for d in small medium large; do kubectl -n cluster-scheduler rollout status deployment/cluster-scheduler-worker-$d --timeout=180s; done
kubectl -n cluster-scheduler get pods -o wide
