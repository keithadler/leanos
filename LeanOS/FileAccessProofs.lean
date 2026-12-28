/- The file policy's specification, independent of its two bounded searches. -/
import LeanOS.FileAccess
import LeanOS.Proofs

namespace LeanOS.FileAccess

private theorem next {i j : UInt32} (h : i < 201) : i+1 ≤ j ↔ i < j := by
  simp only [UInt32.le_iff_toNat_le, UInt32.lt_iff_toNat_lt, UInt32.toNat_add,
    UInt32.reduceToNat] at *
  rw [Nat.mod_eq_of_lt (by omega)]
  omega

/-- The grant ends at n. All preceding bytes agree, and n is at the root, the
    end of the requested path, or a slash. A bare string prefix is insufficient. -/
def PrefixFrom (t p : ByteArray) (base i : UInt32) : Prop :=
  ∃ n : UInt32, i ≤ n ∧ n < 201 ∧ byte t (base+n) = 0 ∧
    (n = 0 ∨ byte p n = 0 ∨ byte p n = 47) ∧
    ∀ j : UInt32, i ≤ j → j < n → byte t (base+j) ≠ 0 ∧ byte t (base+j) = byte p j

theorem covers_iff (t p : ByteArray) (base i : UInt32) :
    coversAt t p base i = true ↔ PrefixFrom t p base i := by
  induction i using coversAt.induct t p base with
  | case1 i hi c hz =>
    unfold c at hz
    simp only [beq_iff_eq] at hz
    rw [coversAt]
    simp [hi, hz, boundary]
    constructor
    · exact fun h => ⟨i, (UInt32.le_refl _), hi, hz, h, fun j h₁ h₂ => False.elim (Nat.not_lt_of_ge h₁ h₂)⟩
    · rintro ⟨n, h, _, _, stop, all⟩
      rcases UInt32.lt_or_eq_of_le h with lt | eq
      · exact False.elim ((all i (UInt32.le_refl _) lt).1 hz)
      · exact eq.symm ▸ stop
  | case2 i hi c hz he ih =>
    unfold c at hz he
    simp only [beq_iff_eq] at hz he
    rw [coversAt]
    simp only [hi, ↓reduceIte, beq_iff_eq, hz]
    rw [ite_eq_left he, ih]
    constructor
    · rintro ⟨n, h, hn, endAt, stop, all⟩
      refine ⟨n, UInt32.le_of_lt ((next hi).mp h), hn, endAt, stop, ?_⟩
      intro j hj lt
      rcases UInt32.lt_or_eq_of_le hj with gt | rfl
      · exact all j ((next hi).mpr gt) lt
      · exact ⟨hz, he⟩
    · rintro ⟨n, h, hn, endAt, stop, all⟩
      have lt := UInt32.lt_of_le_of_ne h (by intro e; subst n; exact hz endAt)
      exact ⟨n, (next hi).mpr lt, hn, endAt, stop, fun j hj => all j (UInt32.le_of_lt ((next hi).mp hj))⟩
  | case3 i hi c hz he =>
    unfold c at hz he
    simp only [beq_iff_eq] at hz he
    rw [coversAt]
    simp only [hi, ↓reduceIte, beq_iff_eq, hz, he, Bool.false_eq_true, false_iff]
    rintro ⟨n, h, _, endAt, _, all⟩
    rcases UInt32.lt_or_eq_of_le h with lt | rfl
    · exact he (all i (UInt32.le_refl _) lt).2
    · exact hz endAt
  | case4 i hi =>
    rw [coversAt, ite_eq_right hi]
    exact iff_of_false (by decide) (fun ⟨_, h, hn, _⟩ => hi (UInt32.lt_of_le_of_lt h hn))

theorem scan_iff (t p : ByteArray) (who need : Word) (root : Bool) (i : UInt32) :
    scan t p who need root i = true ↔
      ∃ j, i ≤ j ∧ j < 48 ∧ matchesRow t p who need root j = true := by
  induction i using scan.induct t p who need root with
  | case1 i hi h =>
    rw [scan, ite_eq_left hi, ite_eq_left h]
    exact iff_of_true rfl ⟨i, (UInt32.le_refl _), hi, h⟩
  | case2 i hi h ih =>
    rw [scan, ite_eq_left hi, ite_eq_right h, ih]
    have small : i < 201 := UInt32.lt_trans hi (by decide)
    constructor
    · exact fun ⟨j, ge, rest⟩ => ⟨j, UInt32.le_of_lt ((next small).mp ge), rest⟩
    · rintro ⟨j, ge, lt, m⟩
      exact ⟨j, (next small).mpr (UInt32.lt_of_le_of_ne ge (by intro e; subst j; contradiction)), lt, m⟩
  | case3 i hi =>
    rw [scan, ite_eq_right hi]
    exact iff_of_false (by decide) (fun ⟨_, h, hn, _⟩ => hi (UInt32.lt_of_le_of_lt h hn))


/-- One record must supply every requested bit and the complete path prefix. -/
def Granted (t p : ByteArray) (who need : Word) : Prop :=
  ∃ j : UInt32, j < 48 ∧
    (byte t (j*203)).toUInt64 = who ∧
    ((byte t (j*203+1)).toUInt64 &&& need) = need ∧
    PrefixFrom t p (j*203+2) 0

theorem grant_iff (t p : ByteArray) (who need : Word) :
    scan t p who need false 0 = true ↔ Granted t p who need := by
  simp [scan_iff, matchesRow, Granted, covers_iff, and_assoc]

theorem whole_iff (t : ByteArray) (a : Word) :
    whole t a = true ↔ slot a = true ∧ ∃ j : UInt32, j < 48 ∧
      (byte t (j*203)).toUInt64 = a ∧
      ((byte t (j*203+1)).toUInt64 &&& 3) = 3 ∧ byte t (j*203+2) = 0 := by
  simp [whole, scan_iff, matchesRow, and_assoc]

theorem bin_iff (p : ByteArray) :
    inBin p = true ↔ byte p 0 = 98 ∧ byte p 1 = 105 ∧ byte p 2 = 110 ∧
      (byte p 3 = 0 ∨ byte p 3 = 47) := by
  simp [inBin, boundary, and_assoc]

variable {b : Word}

private theorem ordinary (h : slot b = true) : manager b = false ∧ b ≠ 0 := by
  have ne9 : b ≠ 9 := by intro e; subst b; revert h; decide
  have ne16 : b ≠ 16 := by intro e; subst b; revert h; decide
  exact ⟨by simp [manager, ne9, ne16], by intro e; subst b; revert h; decide⟩

theorem slot_access_iff (h : slot b = true) (t p : ByteArray) (a need : Word) :
    allows t p b a need = true ↔ (need = 1 ∧ inBin p = true) ∨ Granted t p b need := by
  obtain ⟨hm, hn⟩ := ordinary h
  simp [allows, h, hm, hn, grant_iff]

theorem proxy_iff (t p : ByteArray) (a need : Word) :
    allows t p 0 a need = true ↔ (need = 1 ∧ inBin p = true) ∨
      (slot a = true ∧ Granted t p a need) := by
  simp [allows, manager, grant_iff]

theorem unknown_denied (hm : manager b = false) (hs : slot b = false) (hp : b ≠ 0)
    (t p d : ByteArray) (a op : Word) : authorize t p d b a op = false := by
  simp [authorize, allows, hm, hs, hp]

theorem read_iff (h : slot b = true) (t p d : ByteArray) (a : Word) :
    authorize t p d b a 2 = true ↔ inBin p = true ∨ Granted t p b 1 := by
  simp [authorize, required, slot_access_iff h]

theorem write_requires_grant (h : slot b = true) (t p d : ByteArray) (a op : Word)
    (h1 : op ≠ 1) (h2 : op ≠ 2) (h7 : op ≠ 7)
    (ok : authorize t p d b a op = true) : Granted t p b 2 := by
  simp [authorize, required, h1, h2, h7, slot_access_iff h] at ok
  exact ok.1

theorem rename_iff (h : slot b = true) (t p d : ByteArray) (a : Word) :
    authorize t p d b a 8 = true ↔ Granted t p b 2 ∧ Granted t d b 2 := by
  simp [authorize, required, slot_access_iff h]

theorem visible_iff (b : Word) (owner : UInt8) :
    visible b owner = true ↔ slot b = true ∧ owner.toUInt64 = b := by
  simp [visible]

theorem share_iff (t p : ByteArray) (b a arg : Word) :
    control t p b a 9 arg = 0 ↔ (b = 9 ∨ b = 16) ∧ slot (arg &&& 255) = true := by
  simp [control, manager]
  split <;> simp_all <;> grind

theorem inherit_iff (t p : ByteArray) (b a arg : Word) :
    control t p b a 13 arg = 0 ↔ b = 0 ∧ slot (arg &&& 255) = true ∧
      slot ((arg >>> 8) &&& 255) = true ∧ (arg &&& (255 : Word)) ≠ ((arg >>> 8) &&& (255 : Word)) := by
  simp [control, and_assoc]
  split <;> simp_all <;> grind

theorem for_iff (t p : ByteArray) (b a arg : Word) :
    control t p b a 14 arg = 0 ↔ b = 0 := by
  simp [control]

theorem unshare_iff (t p : ByteArray) (b a arg : Word) :
    control t p b a 10 arg = 0 ↔
      (manager b = true ∨ (b = 0 ∧ (arg &&& 255) ≠ a ∧ whole t a = true)) ∧
      slot (arg &&& 255) = true := by
  simp [control]
  split <;> simp_all <;> grind

theorem hand_iff (t p : ByteArray) (b a arg : Word) :
    control t p b a 15 arg = 0 ↔ b = 0 ∧ (arg &&& 255) ≠ a ∧
      allows t p 0 a (((arg >>> 8) &&& 255) &&& 3) = true ∧ slot (arg &&& 255) = true := by
  simp [control]
  split <;> simp_all <;> grind


/-- The exact result at the ordinary request entry point, including LIST,
    READ, STAT, every mutating operation and both operands of RENAME. -/
theorem request_iff (h : slot b = true) (t p d : ByteArray) (a op : Word) :
    authorize t p d b a op = true ↔
      (if op = 1 ∨ op = 2 ∨ op = 7 then inBin p = true ∨ Granted t p b 1
       else Granted t p b 2) ∧ (op = 8 → Granted t d b 2) := by
  simp only [authorize, Bool.and_eq_true, Bool.or_eq_true, bne_iff_ne, slot_access_iff h]
  simp [required]
  split <;> grind

theorem manager_access (h : b = 9 ∨ b = 16) (t p d : ByteArray) (a op : Word) :
    authorize t p d b a op = true := by
  rcases h with rfl | rfl <;> simp [authorize, allows, manager]

theorem hand_no_amplification (t p : ByteArray) (b a arg : Word)
    (ok : control t p b a 15 arg = 0) :
    let rights := ((arg >>> 8) &&& 255) &&& (3 : Word)
    (rights = 1 ∧ inBin p = true) ∨ (slot a = true ∧ Granted t p a rights) :=
  (proxy_iff t p a _).mp ((hand_iff t p b a arg).mp ok).2.2.1

theorem acting_iff (arg : Word) :
    actingSlot arg = if 10 ≤ arg ∧ arg ≤ 15 then arg else 0 := by
  simp [actingSlot, slot]

theorem slot_cannot_change_grants (h : slot b = true) (t p : ByteArray) (a op arg : Word)
    (share : op = 9 ∨ op = 10 ∨ op = 13 ∨ op = 14 ∨ op = 15) :
    control t p b a op arg = 10 := by
  obtain ⟨hm, hn⟩ := ordinary h
  rcases share with rfl | rfl | rfl | rfl | rfl <;> simp [control, hm, hn]

/-- Compose the kernel's sender theorem with the user-space policy. Given the
    delivered badge, a write grant belongs to the actual sender, even when
    another slot is selected for requests from the process server. -/
theorem sender_write_grant {s : KState} (hs : Reachable s) {j : Nat} {task : Task}
    (ht : nth? s.tasks j = some task) (hj : openSlot j = true)
    {c : Cap} (hc : c ∈ task.caps) (he : c.obj = .endpoint 1) (hw : c.rights.w = true)
    (t p d : ByteArray) (a op : Word) (h1 : op ≠ 1) (h2 : op ≠ 2) (h7 : op ≠ 7)
    (ok : authorize t p d c.badge.toUInt64 a op = true) :
    Granted t p j.toUInt64 2 := by
  rw [file_server_knows_the_sender hs ht hc he hw] at ok
  have hslot : slot j.toUInt64 = true := by
    simp [openSlot] at hj
    simp [slot, UInt64.le_iff_toNat_le]
    omega
  exact write_requires_grant hslot t p d a op h1 h2 h7 ok

end LeanOS.FileAccess
