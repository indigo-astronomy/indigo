import Std

/-! nightly_occurrence in indigo_agent_scheduler_sky.c. Times are integer
seconds, opening and closing are minutes of the day. The C comparisons of
fractional minutes are written as the same comparisons of seconds. -/
namespace Scheduler.Nightly

abbrev day : Int := 86400

/-- The C function: the end of the window containing t, none outside of it. -/
def occurrence (opening closing t : Int) : Option Int :=
  let second := t % day
  let midnight := t - second
  if opening < closing then
    if opening * 60 ≤ second ∧ second < closing * 60 then some (midnight + closing * 60) else none
  else if opening * 60 ≤ second then some (midnight + day + closing * 60)
  else if second < closing * 60 then some (midnight + closing * 60)
  else none

/-- The window of day d, it ends on the next day when it crosses midnight. -/
def Window (opening closing d t stop : Int) : Prop :=
  stop = d * day + closing * 60 + (if opening < closing then 0 else day) ∧
  d * day + opening * 60 ≤ t ∧ t < stop

/-- The function finds exactly the window that contains t, for every t.
Equal opening and closing times give a window of a whole day. -/
theorem correct (opening closing t stop : Int)
    (ho : 0 ≤ opening ∧ opening < 1440) (hc : 0 ≤ closing ∧ closing ≤ 1440) :
    occurrence opening closing t = some stop ↔ ∃ d, Window opening closing d t stop := by
  unfold occurrence Window day
  constructor
  · intro h
    by_cases early : t % 86400 < opening * 60
    · refine ⟨t / 86400 - 1, ?_⟩
      dsimp only at h
      repeat' split at h
      all_goals simp at h
      all_goals split <;> omega
    · refine ⟨t / 86400, ?_⟩
      dsimp only at h
      repeat' split at h
      all_goals simp at h
      all_goals split <;> omega
  · rintro ⟨d, h⟩
    dsimp only
    repeat' split
    all_goals simp
    all_goals split at h <;> omega

end Scheduler.Nightly
