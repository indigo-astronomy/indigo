"""Replay the INDIGO library proof suite with the installed Lean toolchain."""

import os
from pathlib import Path
import subprocess
import tempfile


# Require a public contract in every module in addition to the full audit.
MODULES = {
	"Median": "Median.correct",
	"Queue": "Queue.dequeue_peek",
	"Fits": "Fits.bijection",
	"Cells": "Cells.histogram",
	"Bayer": "Bayer.debayer",
	"Buffer": "GPBuffer.older",
	"Geometry": "Geometry.local_count",
	"Resist": "Resist.direction",
	"FFT": "FFT.dft",
	"Timer": "Timer.lifecycle",
	"Polar": "Polar.second",
	"Kepler": "Kepler.initial",
	"PolynomialMin": "PolynomialMin.correct",
}

# Require the repaired bracket obligations and both historical counterexamples.
KEPLER_WITNESSES = ("historical_overshoot", "tiny_exit", "midpoint", "proposed", "retry_safe", "retry_failed", "computed_run", "bounded")
POLYNOMIAL_WITNESSES = ("wrong_well", "repaired_well", "half_bound", "carry_bound", "span_bound")

BOUNDARY_WITNESSES = {
	"Fits": ("Fits.escaped", "Fits.extension"),
	"Cells": ("Cells.saturated", "Cells.fallback"),
	"Bayer": ("Bayer.geometry", "Bayer.payload", "Bayer.partition"),
	"Buffer": ("GPBuffer.reset", "GPBuffer.update"),
	"Geometry": ("Geometry.lookup",),
	"Resist": ("Resist.trend_signs", "Resist.immediate"),
	"Timer": ("Timer.deferred", "Timer.wait_acyclic"),
}

# Ask Lean about all compiled declarations, including private helpers. Inspect
# dependencies directly instead of parsing #print output or scanning comments.
AUDIT = """
open Lean

run_cmd do
  let env ← getEnv
  let allowed := [`propext, `Classical.choice, `Quot.sound]
  let required : List (Name × Name) := [REQUIRED]
  let mut checked := #[]
  for (mod, witness) in required do
    let some idx := env.getModuleIdx? mod | throwError "missing module {mod}"
    let decls := env.header.moduleData[idx.toNat]!.constants
    unless decls.any (fun d => d.name == witness && d.isTheorem) do
      throwError "missing theorem {witness} in {mod}"
    if checked.contains mod then continue
    checked := checked.push mod
    for d in decls do
      for ax in (← collectAxioms d.name) do
        unless allowed.contains ax do
          throwError "{mod}: {d.name} depends on unsupported axiom {ax}"
"""


def main():
	root = Path(__file__).resolve().parent
	files = {path.stem for path in root.glob("*.lean")}
	mismatch = files.symmetric_difference(MODULES)
	if mismatch:
		raise SystemExit(f"Proof inventory differs from verify.py: {sorted(mismatch)}")
	lean = os.environ.get("LEAN", "lean")
	with tempfile.TemporaryDirectory(prefix="indigo-libs-lean-") as directory:
		out = Path(directory)
		env = dict(os.environ, LEAN_PATH=str(out))

		def check(*args):
			subprocess.run([lean, "-DwarningAsError=true", *args], cwd=root, env=env, check=True)

		for module in MODULES:
			print(f"Checking {module}", flush=True)
			check("-o", out / f"{module}.olean", f"{module}.lean")
		imports = "".join(f"import {name}\n" for name in MODULES)
		witnesses = list(MODULES.items())
		witnesses.extend(("Kepler", f"Kepler.{name}") for name in KEPLER_WITNESSES)
		witnesses.extend(("PolynomialMin", f"PolynomialMin.{name}") for name in POLYNOMIAL_WITNESSES)
		witnesses.extend((mod, name) for mod, names in BOUNDARY_WITNESSES.items() for name in names)
		required = ", ".join(f"(`{mod}, `{name})" for mod, name in witnesses)
		audit = out / "Audit.lean"
		audit.write_text("import Lean\n" + imports + AUDIT.replace("REQUIRED", required), encoding="utf-8")
		check(audit)
	print(f"Verified {len(MODULES)} modules and their axiom dependencies.")


if __name__ == "__main__":
	main()
