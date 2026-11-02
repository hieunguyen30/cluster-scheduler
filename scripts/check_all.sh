#!/usr/bin/env bash
# Static checks that need no cloud access: script syntax, Terraform validate (offline), and that
# the Kubernetes overlays render.
cd "$(dirname "$0")/.."
status=0
for f in scripts/*.sh; do bash -n "$f" || status=1; done
for f in scripts/*.py; do python3 -m py_compile "$f" || status=1; done
rm -rf scripts/__pycache__
python3 scripts/find_truncated.py | tail -1
bash scripts/tf_validate.sh 2>&1 | tail -2 || status=1
for o in kind gke; do
  n=$(kubectl kustomize "deploy/k8s/overlays/$o" | grep -c '^kind:') || status=1
  echo "overlay $o renders $n objects"
done
echo "static checks status: $status"
