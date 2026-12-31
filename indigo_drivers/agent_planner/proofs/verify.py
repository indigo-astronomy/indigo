"""Replay the Planner Agent proof suite with the installed Lean toolchain."""

import os
from pathlib import Path
import subprocess
import tempfile


# Build order and one required public theorem per module, relative to Planner.
MODULES = {
	"EarliestStart": "earliestStart_correct",
	"UrgentReservationMerge": "mergeUrgent_earliestStart",
	"CompactPlacement": "Compact.placement_sequence",
	"UrgentForecast": "Forecast.compressed",
	"AltitudePreservation": "Altitude.no_loss",
	"AltitudeFeasibility": "Altitude.exchange",
	"AltitudeTermination": "Budget.shared",
	"PlanStability": "Altitude.retained",
	"ResumePreservation": "Resume.no_loss",
	"FeasibleSpans": "Sky.refined_spans_iff",
	"NightWindow": "Night.cyclic",
	"MeridianFlip": "Flip.flips",
	"ExecutionCounts": "Counts.consistent",
	"SpacingAndRetry": "Delay.least",
	"RetryBudget": "Retry.settlement",
	"ExecutionTransitions": "Lifecycle.absorbing",
	"WindowExpiry": "Expiry.restored",
	"RecordAssignment": "Assignment.one_to_one",
	"AbortRollback": "Rollback.rollback",
	"UrgentDispatch": "Dispatch.protected_start",
	"SafetyHold": "Safety.release",
	"HookOrdering": "Hooks.unique",
	"ExecutionOutcome": "Outcome.once",
	"RestartReconciliation": "Restart.resolved",
}

# Ask Lean about all compiled declarations, including private helpers. Inspect
# dependencies directly instead of parsing #print output or scanning comments.
AUDIT = """
open Lean

run_cmd do
  let env ← getEnv
  let allowed := [`propext, `Classical.choice, `Quot.sound]
  let required : List (Name × Name) := [REQUIRED]
  for (mod, witness) in required do
    let some idx := env.getModuleIdx? mod | throwError "missing module {mod}"
    let decls := env.header.moduleData[idx.toNat]!.constants
    unless decls.any (fun d => d.name == witness && d.isTheorem) do
      throwError "missing theorem {witness} in {mod}"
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
	with tempfile.TemporaryDirectory(prefix="planner-lean-") as directory:
		out = Path(directory)
		env = dict(os.environ, LEAN_PATH=str(out))

		def check(*args):
			subprocess.run([lean, "-DwarningAsError=true", *args], cwd=root, env=env, check=True)

		for module in MODULES:
			print(f"Checking {module}", flush=True)
			check("-o", out / f"{module}.olean", f"{module}.lean")
		imports = "".join(f"import {name}\n" for name in MODULES)
		required = ", ".join(f"(`{mod}, `Planner.{name})" for mod, name in MODULES.items())
		audit = out / "Audit.lean"
		audit.write_text("import Lean\n" + imports + AUDIT.replace("REQUIRED", required), encoding="utf-8")
		check(audit)
	print(f"Verified {len(MODULES)} modules and their axiom dependencies.")


if __name__ == "__main__":
	main()
