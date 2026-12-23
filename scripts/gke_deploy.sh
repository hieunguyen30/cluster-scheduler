#!/usr/bin/env bash
# Deploy cluster-scheduler to an EXISTING GKE Autopilot cluster. NOT RUN by the assistant: it needs
# credentials and spends money. Usage: scripts/gke_deploy.sh PROJECT REGION IMAGE_TAG
set -euo pipefail
PROJECT="${1:?project}"; REGION="${2:?region}"; TAG="${3:?image tag}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="$REGION-docker.pkg.dev/$PROJECT/cluster-scheduler/cluster-scheduler:$TAG"
gcloud container clusters get-credentials cluster-scheduler --region "$REGION" --project "$PROJECT"
# Render the overlay with the real image reference (no files are modified in the repo).
# The base kustomization tags the image `:dev` (for kind), so match with or without a tag.
kubectl kustomize "$ROOT/deploy/k8s/overlays/gke" | sed -E "s|image: cluster-scheduler(:dev)?$|image: $IMAGE|" | kubectl apply -f -
kubectl -n cluster-scheduler rollout status statefulset/cluster-scheduler-control --timeout=300s
# The loadgen Job is not part of the overlay; write a copy with the real image for experiments.
sed -E "s|image: cluster-scheduler(:dev)?$|image: $IMAGE|" "$ROOT/deploy/k8s/jobs/loadgen.yaml" > "$ROOT/deploy/k8s/jobs/loadgen.gke.yaml"
echo "Load generator manifest with the GKE image: deploy/k8s/jobs/loadgen.gke.yaml"
echo "Workers are at 0 replicas. Start the session with:  scripts/gke_scale.sh up"
