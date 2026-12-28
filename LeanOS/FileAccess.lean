/-
File authorization, compiled into the user-space file server. The inputs are borrowed,
immutable byte arrays for the duration of a decision. C supplies normalized, NUL-terminated
paths (201 bytes) and 48 records of [slot, rights, path]. No allocation or kernel calls.
Protocol values are checked against user/fs.h by the C adapter.
-/
import Init

namespace LeanOS.FileAccess

abbrev Word := UInt64

@[export fs_open_slot]
def slot (b : Word) : Bool := 10 <= b && b <= 15

def manager (b : Word) : Bool := b == 9 || b == 16

@[export fs_visible]
def visible (b : Word) (owner : UInt8) : Bool := slot b && owner.toUInt64 == b

@[export fs_acting]
def actingSlot (arg : Word) : Word := if slot arg then arg else 0

@[noinline] def byte (a : @& ByteArray) (i : UInt32) : UInt8 :=
  if h : i.toNat < a.size then a.get i.toNat h else 0

def boundary (c : UInt8) : Bool := c == 0 || c == 47

def inBin (p : @& ByteArray) : Bool :=
  byte p 0 == 98 && byte p 1 == 105 && byte p 2 == 110 && boundary (byte p 3)

/-- Stop at the end of the grant, never in the middle of a requested component. -/
def coversAt (t p : @& ByteArray) (base i : UInt32) : Bool :=
  if i < 201 then
    let c := byte t (base + i)
    if c == 0 then i == 0 || boundary (byte p i)
    else if c == byte p i then coversAt t p base (i+1)
    else false
  else false
termination_by 201 - i.toNat
decreasing_by
  simp only [UInt32.toNat_add, UInt32.reduceToNat, UInt32.lt_iff_toNat_lt] at *
  rw [Nat.mod_eq_of_lt (by omega)]
  omega

def matchesRow (t p : @& ByteArray) (who need : Word) (root : Bool) (i : UInt32) : Bool :=
  let offset := i * 203
  (byte t offset).toUInt64 == who &&
    ((byte t (offset+1)).toUInt64 &&& need) == need &&
    (if root then byte t (offset+2) == 0 else coversAt t p (offset+2) 0)

def scan (t p : @& ByteArray) (who need : Word) (root : Bool) (i : UInt32) : Bool :=
  if i < 48 then
    if matchesRow t p who need root i then true else scan t p who need root (i+1)
  else false
termination_by 48 - i.toNat
decreasing_by
  simp only [UInt32.toNat_add, UInt32.reduceToNat, UInt32.lt_iff_toNat_lt] at *
  rw [Nat.mod_eq_of_lt (by omega)]
  omega

def allows (t p : @& ByteArray) (badge acting need : Word) : Bool :=
  let who := if badge == 0 then acting else badge
  manager badge || ((slot badge || badge == 0) &&
    ((need == 1 && inBin p) || (slot who && scan t p who need false 0)))

@[export fs_whole_card]
def whole (t : ByteArray) (acting : Word) : Bool :=
  slot acting && scan t t acting 3 true 0

@[export fs_need]
def required (op : Word) : Word := if op == 1 || op == 2 || op == 7 then 1 else 2

/-- File operations, including the destination of a rename. -/
@[export fs_authorize]
def authorize (t p dest : ByteArray) (badge acting op : Word) : Bool :=
  allows t p badge acting (required op) &&
    (op != 8 || allows t dest badge acting 2)

/-- Control requests return FS_OK, FS_BAD or FS_DENIED. FS_SPACE is public.
    FS_GRANTS uses visible for each returned row. -/
@[export fs_control]
def control (t p : ByteArray) (badge acting op arg : Word) : Word :=
  let target := arg &&& 255
  let second := (arg >>> 8) &&& 255
  let rights := second &&& 3
  if op == 11 || op == 12 then 0
  else if op == 13 then
    if badge != 0 then 10 else if slot target && slot second && target != second then 0 else 3
  else if op == 14 then if badge == 0 then 0 else 10
  else
    let allowed :=
      if op == 15 then
        badge == 0 && target != acting && allows t p badge acting rights
      else manager badge || (badge == 0 && op == 10 && target != acting && whole t acting)
    if !allowed then 10
    else if slot target && (op == 9 || op == 10 || op == 15) then 0 else 3

end LeanOS.FileAccess
