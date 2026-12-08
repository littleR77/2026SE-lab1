cd "$(dirname "$0")"
for f in leak_probe.cc; do
  echo "== $f"
  /opt/esbmc/release/bin/esbmc "$f" --memory-leak-check 2>&1 | grep -E "VERIFICATION|FAILED|leak|forgotten"
done
